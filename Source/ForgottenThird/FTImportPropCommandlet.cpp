#include "FTImportPropCommandlet.h"

#include "ForgottenThird.h"
#include "FTImportMaterials.h"

#if WITH_EDITOR
#include "AssetImportTask.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "ObjectTools.h"
#include "Engine/CollisionProfile.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "HAL/FileManager.h"
#include "FileHelpers.h"
#include "IAssetTools.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include "Misc/FileHelper.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PhysicsEngine/BodySetup.h"
#include "Misc/PackageName.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"

#include "ftcore/DeleteGuard.h"
#include "ftcore/ImportGate.h"
#include "ftcore/ImportReplace.h"
#include "ftcore/PropGloss.h"

#include <string_view>
#endif

UFTImportPropCommandlet::UFTImportPropCommandlet()
{
	IsClient = false;
	IsEditor = true;
	IsServer = false;
	LogToConsole = true;
}

#if WITH_EDITOR
namespace
{
// The staged import's root: imported there unsaved, guarded, then left unsaved. Never written to disk.
const TCHAR* const kStageRoot = TEXT("/Game/_FTImportStage");
// The package metadata key a saved texture or material carries: the source file's hash (ftcore::importSourceHash, hex).
const TCHAR* const kSourceHashKey = TEXT("FTSourceHash");

IAssetRegistry& PropRegistry()
{
	return FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
}

// The textures and materials an earlier import of this file left on disk in <Folder>/Materials and /Textures.
TArray<UObject*> EarlierAssets(const FString& Folder)
{
	PropRegistry().ScanPathsSynchronous({ Folder }, true);
	TArray<UObject*> Objects;
	for (const TCHAR* Sub : { TEXT("Materials"), TEXT("Textures") })
	{
		TArray<FAssetData> Assets;
		PropRegistry().GetAssetsByPath(FName(*(Folder / Sub)), Assets, true, true);
		for (const FAssetData& Asset : Assets)
		{
			if (UObject* Object = Asset.GetAsset())
			{
				Objects.Add(Object);
			}
		}
	}
	return Objects;
}

// Deletes the earlier textures and materials (-Fresh, or -Replace over another version's), so the import makes them
// anew: the engine's import keeps one that already exists under its name. References to them (the mesh's slots) are
// nulled until the import fills them again. Runs only after every guard has passed on the staged import. False (logged)
// if anything would not delete.
bool DeleteEarlierImport(const FString& Folder, TArray<UObject*> Objects)
{
	if (Objects.Num() == 0)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTImportProp: nothing earlier under %s/Materials or /Textures (a first import)."), *Folder);
		return true;
	}
	const int32 Count = Objects.Num();
	const int32 Deleted = ObjectTools::ForceDeleteObjects(Objects, false);
	UE_LOG(LogForgottenThird, Display, TEXT("FTImportProp: deleted %d of %d earlier materials and textures under %s."), Deleted, Count, *Folder);
	if (Deleted != Count)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: %d earlier assets under %s would not delete; nothing imported or saved."),
			Count - Deleted, *Folder);
		return false;
	}
	return true;
}

// A set of packages' files, copied outside Content (under Saved/FTImportSetAside) before a step that may change them, as
// FTBuildMassingWorld sets its map aside. Each file a package may have (.uasset, .umap, .uexp, .ubulk) is listed, as a
// full path, with whether it was there; on a failed exit (the destructor while armed) each is undone by
// ftcore::importSaveUndo: one that was there is put back from its copy, one that was not but is now is removed. Dropped
// once the step holds. Nothing is deleted unless Begin ran, and every delete goes through ftcore::deletePathAllowed: a
// copy or the set-aside folder only under Saved/FTImportSetAside, a package file only under Content, both as full paths,
// so an empty or relative path (the process's working folder) is never deleted.
class FPackageSetAside
{
public:
	explicit FPackageSetAside(const TCHAR* InWhat) : What(InWhat) {}
	FPackageSetAside(const FPackageSetAside&) = delete;
	FPackageSetAside& operator=(const FPackageSetAside&) = delete;
	~FPackageSetAside()
	{
		if (bArmed)
		{
			Undo();
		}
	}

	// Copies every file there of every package and lists those not there. False (logged, the copies made so far
	// dropped) if one won't copy or a path is not a full path under its root: the step has not run yet.
	bool Begin(const TArray<FString>& PackageNames, const FString& Stem)
	{
		IFileManager& Disk = IFileManager::Get();
		Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("FTImportSetAside"));
		ContentRoot = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir());
		Dir = Root / FString::Printf(TEXT("%s_%s_%s"), *Stem, What, *FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S")));
		bBegun = true;
		if (!Allowed(Dir, Root))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: the set-aside folder %s is not a full path under %s; the %s has not run."), *Dir,
				*Root, What);
			Drop();
			return false;
		}
		int32 There = 0;
		for (const FString& Name : PackageNames)
		{
			const FString Base = FPaths::ConvertRelativePathToFull(FPaths::ChangeExtension(
				FPackageName::LongPackageNameToFilename(Name, FPackageName::GetAssetPackageExtension()), TEXT("")));
			for (const TCHAR* Ext : { TEXT(".uasset"), TEXT(".umap"), TEXT(".uexp"), TEXT(".ubulk") })
			{
				const FString File = Base + Ext;
				if (!Allowed(File, ContentRoot))
				{
					UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: %s (package %s) is not a full path under %s; the %s has not run."), *File,
						*Name, *ContentRoot, What);
					Drop();
					return false;
				}
				if (!Disk.FileExists(*File))
				{
					Files.Add({ File, FString() });
					continue;
				}
				const FString Copy = Dir / FString::Printf(TEXT("%d%s"), Files.Num(), Ext);
				if (Disk.Copy(*Copy, *File) != COPY_OK)
				{
					UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: couldn't set %s aside before the %s; it has not run."), *File, What);
					Drop();
					return false;
				}
				Files.Add({ File, Copy });
				++There;
			}
		}
		bArmed = true;
		UE_LOG(LogForgottenThird, Display, TEXT("FTImportProp: before the %s, %d package files set aside in %s; %d not yet on disk listed."), What,
			There, *Dir, Files.Num() - There);
		return true;
	}

	// The step held: the copies go. Nothing at all when Begin never ran (no folder was made, and Dir is empty).
	void Drop()
	{
		if (!bBegun)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("FTImportProp: the %s set-aside never began; nothing deleted."), What);
			return;
		}
		for (const TPair<FString, FString>& Pair : Files)
		{
			if (!Pair.Value.IsEmpty() && Judged(TEXT("delete"), Pair.Value, Root))
			{
				IFileManager::Get().Delete(*Pair.Value, false, true, true);
			}
		}
		if (Judged(TEXT("tree delete"), Dir, Root))
		{
			IFileManager::Get().DeleteDirectory(*Dir, false, true);
		}
		else
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: the set-aside folder '%s' is not a full path under %s; not deleted."), *Dir, *Root);
		}
		Files.Reset();
		bArmed = false;
		bBegun = false;
	}

private:
	// ftcore::deletePathAllowed on full paths: absolute, strictly under Under, no dot segment.
	static bool Allowed(const FString& Path, const FString& Under)
	{
		return ftcore::deletePathAllowed(std::string_view(TCHAR_TO_UTF8(*Path)), std::string_view(TCHAR_TO_UTF8(*Under)));
	}

	// Allowed, logged with the full target and the verdict immediately before the call it gates.
	static bool Judged(const TCHAR* Act, const FString& Path, const FString& Under)
	{
		const bool bAllowed = Allowed(Path, Under);
		UE_LOG(LogForgottenThird, Display, TEXT("FTImportProp: %s '%s' (root %s): guard %s."), Act, *Path, *Under,
			bAllowed ? TEXT("allowed") : TEXT("refused"));
		return bAllowed;
	}

	void Undo()
	{
		IFileManager& Disk = IFileManager::Get();
		int32 Back = 0, Removed = 0, Failed = 0;
		for (const TPair<FString, FString>& Pair : Files)
		{
			switch (ftcore::importSaveUndo(!Pair.Value.IsEmpty(), Disk.FileExists(*Pair.Key)))
			{
			case ftcore::SaveUndo::PutBack:
				if (Disk.Copy(*Pair.Key, *Pair.Value, true, true) == COPY_OK)
				{
					++Back;
				}
				else
				{
					UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: couldn't put back %s (its copy stays at %s)."), *Pair.Key, *Pair.Value);
					++Failed;
				}
				break;
			case ftcore::SaveUndo::Remove:
				if (Judged(TEXT("delete"), Pair.Key, ContentRoot) && Disk.Delete(*Pair.Key, false, true, true))
				{
					++Removed;
				}
				else
				{
					UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: couldn't remove %s, made by the failed %s."), *Pair.Key, What);
					++Failed;
				}
				break;
			case ftcore::SaveUndo::Leave:
				break;
			}
		}
		UE_LOG(LogForgottenThird, Warning, TEXT("FTImportProp: the run failed after the %s began; %d files put back, %d new files removed, %d "
			"could not be%s."), What, Back, Removed, Failed, Failed == 0 ? TEXT("") : TEXT(" (the copies are kept)"));
		bArmed = false;
		if (Failed == 0)
		{
			Drop();
		}
	}

	const TCHAR* What;
	FString Root;        // Saved/FTImportSetAside, full path
	FString ContentRoot; // Content, full path
	FString Dir;         // this set-aside's folder under Root, full path
	TArray<TPair<FString, FString>> Files; // the file in Content, its copy (empty: the file was not there)
	bool bBegun = false; // Begin ran: Dir, Root and ContentRoot are set
	bool bArmed = false;
};

// Each earlier asset against the source file's hash, as recorded when it was saved (logged one by one).
ftcore::ReplaceTally JudgeEarlier(const TArray<UObject*>& Earlier, std::uint64_t SourceHash)
{
	ftcore::ReplaceTally Tally;
	for (UObject* Object : Earlier)
	{
		ftcore::ReplaceEarlier Was;
		if (const FString* Recorded = Object->GetPackage()->GetMetaData().FindValue(Object, kSourceHashKey))
		{
			Was.hashRecorded = !Recorded->IsEmpty();
			Was.recorded = FCString::Strtoui64(**Recorded, nullptr, 16);
		}
		const ftcore::ReplaceState State = ftcore::replaceStateOf(Was, SourceHash);
		Tally.add(State);
		UE_LOG(LogForgottenThird, Display, TEXT("FTImportProp: earlier %s %s: %s."), *Object->GetClass()->GetName(), *Object->GetPathName(),
			UTF8_TO_TCHAR(ftcore::replaceStateText(State)));
	}
	return Tally;
}

bool UnderPackagePath(const FString& PackageName, const FString& Root)
{
	return PackageName == Root || PackageName.StartsWith(Root + TEXT("/"));
}

// Every package in memory under Root (what an unsaved import made there, whatever its task reports).
void PackagesUnder(const FString& Root, TArray<UPackage*>& Out)
{
	TArray<UObject*> Packages;
	GetObjectsOfClass(UPackage::StaticClass(), Packages, false);
	for (UObject* Object : Packages)
	{
		UPackage* Package = static_cast<UPackage*>(Object);
		if (UnderPackagePath(Package->GetName(), Root))
		{
			Out.AddUnique(Package);
		}
	}
}

struct FPassOptions
{
	bool bKit = false;
	bool bNoCollision = false;
	bool bNoNanite = false;
	bool bForceNanite = false;
	bool bHeld = false;
	float Grime = 0.f;
	bool bGlbOk = false;
};

struct FPass
{
	ftcore::ImportGuards Guards;
	TArray<UPackage*> Packages; // every package the pass made or changed, unsaved
};

// One import of Source into Into, nothing saved: the meshes' switches, the masters, Nanite usage and the gloss guard,
// with what each guard found. The changed packages are collected for one save after the verdict.
FPass ImportPass(const FString& Source, const FString& Into, const FPassOptions& O)
{
	FPass Pass;
	Pass.Guards.glbOk = O.bGlbOk;
	UAssetImportTask* Task = NewObject<UAssetImportTask>();
	Task->Filename = Source;
	Task->DestinationPath = Into;
	Task->bAutomated = true;
	Task->bReplaceExisting = true;
	Task->bReplaceExistingSettings = true;
	Task->bSave = false; // the save waits for the verdict
	Task->bAsync = false;

	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
	AssetTools.ImportAssetTasks({ Task });

	TArray<UMaterialInterface*> Materials;
	bool bNanite = false;
	for (UObject* Object : Task->GetObjects())
	{
		if (!Object)
		{
			continue;
		}
		Pass.Packages.AddUnique(Object->GetPackage());
		UE_LOG(LogForgottenThird, Display, TEXT("FTImportProp: imported %s (%s)"), *Object->GetPathName(), *Object->GetClass()->GetName());
		if (Cast<USkeletalMesh>(Object))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: %s is skinned; import it with FTImportCharacter."), *Object->GetName());
			++Pass.Guards.skinned;
			continue;
		}
		UStaticMesh* Mesh = Cast<UStaticMesh>(Object);
		if (!Mesh)
		{
			continue;
		}
		++Pass.Guards.meshes;
		const int32 Triangles = Mesh->GetNumLODs() > 0 ? Mesh->GetNumTriangles(0) : 0;
		const UBodySetup* Body = Mesh->GetBodySetup();
		const int32 Shapes = Body ? Body->AggGeom.GetElementCount() : 0;
		UE_LOG(LogForgottenThird, Display, TEXT("FTImportProp: %s: %d triangles, %d material slots, %d collision shapes."),
			*Mesh->GetName(), Triangles, Mesh->GetStaticMaterials().Num(), Shapes);
		if (Shapes == 0)
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("FTImportProp: %s has no simple collision."), *Mesh->GetName());
		}
		if (O.bNoNanite && Mesh->IsNaniteEnabled())
		{
			// -NoNanite: a prop with thin parts (sills, hoods, lanterns) that Nanite's reduced fallback shreds; drawn at full detail.
			FMeshNaniteSettings Nanite = Mesh->GetNaniteSettings();
			Nanite.bEnabled = false;
			Mesh->SetNaniteSettings(Nanite);
			Mesh->Build(true);
			Mesh->PostEditChange();
			UE_LOG(LogForgottenThird, Display, TEXT("FTImportProp: %s: -NoNanite: Nanite off, %d triangles at LOD0."), *Mesh->GetName(),
				Mesh->GetNumLODs() > 0 ? Mesh->GetNumTriangles(0) : 0);
		}
		bool bFullFallback = false;
		if (O.bForceNanite && !Mesh->IsNaniteEnabled())
		{
			// -Nanite: a large prop (a tower) drawn through Nanite whatever the importer's default.
			FMeshNaniteSettings Nanite = Mesh->GetNaniteSettings();
			Nanite.bEnabled = true;
			Mesh->SetNaniteSettings(Nanite);
			Mesh->Build(true);
			Mesh->PostEditChange();
			bFullFallback = true;
			UE_LOG(LogForgottenThird, Display, TEXT("FTImportProp: %s: -Nanite: Nanite on."), *Mesh->GetName());
		}
		if ((O.bKit || O.bForceNanite) && Mesh->IsNaniteEnabled())
		{
			// -Kit: a kit piece keeps its raster fallback and ray-tracing proxy at full detail (a reduced one shreds thin
			// sills and rails), and fails when the fallback keeps under 90% of the source's triangles.
			FMeshNaniteSettings Nanite = Mesh->GetNaniteSettings();
			FMeshRayTracingProxySettings Proxy = Mesh->GetRayTracingProxySettings();
			if (Nanite.FallbackTarget != ENaniteFallbackTarget::PercentTriangles || Nanite.FallbackPercentTriangles < 1.f ||
				Proxy.FallbackTarget != ENaniteFallbackTarget::PercentTriangles || Proxy.FallbackPercentTriangles < 1.f)
			{
				Nanite.FallbackTarget = ENaniteFallbackTarget::PercentTriangles;
				Nanite.FallbackPercentTriangles = 1.f;
				Nanite.FallbackRelativeError = 0.f;
				Mesh->SetNaniteSettings(Nanite);
				Proxy.FallbackTarget = ENaniteFallbackTarget::PercentTriangles;
				Proxy.FallbackPercentTriangles = 1.f;
				Proxy.FallbackRelativeError = 0.f;
				Mesh->SetRayTracingProxySettings(Proxy);
				Mesh->Build(true);
				Mesh->PostEditChange();
				bFullFallback = true;
			}
			const FMeshDescription* Description = Mesh->GetMeshDescription(0);
			const int32 SourceTriangles = Description ? Description->Triangles().Num() : 0;
			const int32 Fallback = Mesh->GetNumLODs() > 0 ? Mesh->GetNumTriangles(0) : 0;
			const double Share = SourceTriangles > 0 ? static_cast<double>(Fallback) / SourceTriangles : 1.0;
			UE_LOG(LogForgottenThird, Display, TEXT("FTImportProp: %s: -Kit: fallback %d of %d source triangles (%.0f%%)%s."), *Mesh->GetName(),
				Fallback, SourceTriangles, 100.0 * Share, bFullFallback ? TEXT(", fallback and ray-tracing proxy set to every triangle") : TEXT(""));
			if (Share < 0.9)
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: %s's fallback keeps under 90%% of its triangles."), *Mesh->GetName());
				++Pass.Guards.fallbackShort;
			}
		}
		if (O.bNoCollision)
		{
			// -NoCollision: a piece that never collides (a clock hand): no simple shapes, no complex either.
			if (UBodySetup* Setup = Mesh->GetBodySetup())
			{
				Setup->RemoveSimpleCollision();
				Setup->CollisionTraceFlag = CTF_UseSimpleAsComplex;
				Setup->DefaultInstance.SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
				Setup->InvalidatePhysicsData();
				Setup->CreatePhysicsMeshes();
			}
			const UBodySetup* After = Mesh->GetBodySetup();
			UE_LOG(LogForgottenThird, Display, TEXT("FTImportProp: %s: -NoCollision: %d collision shapes left."), *Mesh->GetName(),
				After ? After->AggGeom.GetElementCount() : 0);
		}
		if (O.bNoCollision || O.bNoNanite || bFullFallback)
		{
			Mesh->GetPackage()->MarkPackageDirty();
		}
		bNanite |= Mesh->IsNaniteEnabled();
		for (const FStaticMaterial& Slot : Mesh->GetStaticMaterials())
		{
			Materials.AddUnique(Slot.MaterialInterface);
		}
	}
	if (Pass.Guards.meshes == 0)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: no static mesh came out of %s."), *Source);
	}
	UE_LOG(LogForgottenThird, Display, TEXT("FTImportProp: %s, Grime %.2f."),
		O.bHeld ? TEXT("-Held: the character masters") : TEXT("the prop masters"), O.bHeld ? 0.0f : O.Grime);
	// False on master compile errors, and on a sampler that can't match its slot or a prop master with no surface node:
	// all of them counted under the master reason.
	if (!FT::UsePropMasters(TEXT("FTImportProp"), Materials, O.Grime, O.bHeld, &Pass.Packages))
	{
		Pass.Guards.masterCompileErrors = 1;
	}
	if (bNanite)
	{
		FT::AllowNanite(TEXT("FTImportProp"), Materials, &Pass.Packages);
	}
	// The gloss guard, on the values the prop now draws with (no -AllowGloss: a failing material is fixed at its source).
	FT::FGlossCount Gloss;
	FT::CheckPropGloss(TEXT("FTImportProp"), Materials, &Gloss);
	Pass.Guards.glossSlots = Gloss.Slots;
	Pass.Guards.glossChecked = Gloss.Checked;
	Pass.Guards.glossFailed = Gloss.Failed;
	return Pass;
}

// Logs a failed verdict's reasons; true when the import may delete and save.
bool PassVerdict(const FPass& Pass, const TCHAR* Which)
{
	const ftcore::ImportVerdict Verdict = ftcore::importVerdict(Pass.Guards);
	UE_LOG(LogForgottenThird, Display, TEXT("FTImportProp: %s import: %d static meshes, %d skinned, %d short fallbacks, masters %s, gloss %d of %d slots checked, %d failed."),
		Which, Pass.Guards.meshes, Pass.Guards.skinned, Pass.Guards.fallbackShort, Pass.Guards.masterCompileErrors ? TEXT("failed") : TEXT("ok"),
		Pass.Guards.glossChecked, Pass.Guards.glossSlots, Pass.Guards.glossFailed);
	if (ftcore::importMayTouchDisk(Verdict))
	{
		return true;
	}
	for (int32 B = 0; B <= static_cast<int32>(ftcore::ImportBlock::GlossNoneChecked); ++B)
	{
		const ftcore::ImportBlock Block = static_cast<ftcore::ImportBlock>(B);
		if (Verdict.reasons & ftcore::importBlockBit(Block))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: %s import blocked: %s."), Which, UTF8_TO_TCHAR(ftcore::importBlockReason(Block)));
		}
	}
	return false;
}
} // namespace
#endif

int32 UFTImportPropCommandlet::Main(const FString& Params)
{
#if WITH_EDITOR
	UE_LOG(LogForgottenThird, Display, TEXT("%s: process working folder %s; an empty path resolves to %s."), TEXT("FTImportProp"),
		*FPlatformProcess::GetCurrentWorkingDirectory(), *FPaths::ConvertRelativePathToFull(FString()));
	FString Source, Dest = TEXT("/Game/Props"), Pack;
	if (!FParse::Value(*Params, TEXT("Source="), Source))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: pass -Source=<file.glb>."));
		return 1;
	}
	FParse::Value(*Params, TEXT("Dest="), Dest);
	FParse::Value(*Params, TEXT("Pack="), Pack);
	if (FPaths::IsRelative(Source))
	{
		Source = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / Source);
	}
	if (!FPaths::FileExists(Source))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: %s doesn't exist."), *Source);
		return 1;
	}
	if (!FPaths::GetExtension(Source).Equals(TEXT("glb"), ESearchCase::IgnoreCase))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: props come in as .glb (docs/ASSET_INTAKE.md)."));
		return 1;
	}
	if (UnderPackagePath(Dest, kStageRoot))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: -Dest=%s is the staging folder %s."), *Dest, kStageRoot);
		return 1;
	}
	const ftcore::AssetPack PackKind = ftcore::assetPackFromName(TCHAR_TO_UTF8(*Pack));
	FPassOptions Options;
	Options.bNoCollision = FParse::Param(*Params, TEXT("NoCollision"));
	Options.bNoNanite = FParse::Param(*Params, TEXT("NoNanite"));
	Options.bKit = FParse::Param(*Params, TEXT("Kit"));
	Options.bForceNanite = FParse::Param(*Params, TEXT("Nanite")) && !Options.bNoNanite;
	// -Held: a prop carried in a hand keeps the character masters (no grime, no world-fixed noise).
	Options.bHeld = FParse::Param(*Params, TEXT("Held"));
	// -Fresh: the earlier textures and materials always go (after the guards). -Replace: they go only when they came from
	// another version of the file, or carry no hash; without it such an import stops before anything is imported.
	const bool bFresh = FParse::Param(*Params, TEXT("Fresh"));
	const bool bReplace = FParse::Param(*Params, TEXT("Replace"));
	// The world whose grime the prop masters take: -World=, else -Pack=, else Solhaven (propGrimeFor(None)).
	FString WorldName;
	FParse::Value(*Params, TEXT("World="), WorldName);
	ftcore::AssetPack World = PackKind;
	if (!WorldName.IsEmpty())
	{
		World = ftcore::assetPackFromName(TCHAR_TO_UTF8(*WorldName));
		if (World == ftcore::AssetPack::None)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: -World=%s is not a world (Solhaven, Lattice, Unwritten, Restored, InkSolhaven)."),
				*WorldName);
			return 1;
		}
	}
	Options.Grime = ftcore::propGrimeFor(World);
	const ftcore::AssetRules Rules = Options.bKit ? ftcore::kitRules(PackKind) : ftcore::propRules(PackKind);
	Options.bGlbOk = FT::CheckGlbFile(TEXT("FTImportProp"), Source, Rules);
	if (!Options.bGlbOk)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: %s breaks the asset rules (docs/ASSET_INTAKE.md); nothing imported."), *Source);
		return 1;
	}

	// The earlier import's textures and materials against this file (the engine's import would keep them as they are).
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *Source))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: couldn't read %s."), *Source);
		return 1;
	}
	const std::uint64_t SourceHash = ftcore::importSourceHash(Bytes.GetData(), static_cast<std::size_t>(Bytes.Num()));
	const FString HashText = FString::Printf(TEXT("%016llx"), static_cast<unsigned long long>(SourceHash));
	const FString Folder = Dest / FPaths::GetBaseFilename(Source);
	if (Dest.IsEmpty() || !FPackageName::IsValidLongPackageName(Folder))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: -Dest=%s gives %s, not a content folder; nothing imported or deleted."), *Dest, *Folder);
		return 1;
	}
	const TArray<UObject*> Earlier = EarlierAssets(Folder);
	const ftcore::ReplaceTally Tally = JudgeEarlier(Earlier, SourceHash);
	const ftcore::ReplaceAction Action = ftcore::replaceAction(Tally, bReplace, bFresh);
	UE_LOG(LogForgottenThird, Display, TEXT("FTImportProp: source hash %s; earlier under %s: %d from this file, %d from another version, %d with no hash."),
		*HashText, *Folder, Tally.same, Tally.changed, Tally.unrecorded);
	if (Action == ftcore::ReplaceAction::Stop)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: %d earlier textures or materials under %s are not from this file; the import would keep them "
			"in place of the file's. Nothing imported or saved. -Replace deletes them (after the guards) so the import makes them anew."),
			Tally.changed + Tally.unrecorded, *Folder);
		return 1;
	}

	// The staged import: every guard on the file's own assets, in a folder no earlier import used, nothing saved.
	{
		TArray<FAssetData> OnDisk;
		PropRegistry().ScanPathsSynchronous({ FString(kStageRoot) }, true);
		PropRegistry().GetAssetsByPath(FName(kStageRoot), OnDisk, true, true);
		if (OnDisk.Num() > 0)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: %d assets saved under the staging folder %s; it must stay empty on disk."), OnDisk.Num(),
				kStageRoot);
			return 1;
		}
	}
	const FPass Staged = ImportPass(Source, kStageRoot, Options);
	if (!PassVerdict(Staged, TEXT("staged")))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: nothing deleted or saved."));
		return 1;
	}

	// Clean: the earlier assets are set aside and deleted when they must go, and confirmed gone; then the import in place,
	// guarded again, and one save. Every failed exit after the delete puts the set-aside files back (SetAside's
	// destructor; ftcore::importPutsBack).
	FPackageSetAside SetAside(TEXT("delete"));
	if (Action == ftcore::ReplaceAction::DeleteThenImport)
	{
		TArray<FString> EarlierPackages;
		TArray<FString> EarlierPaths;
		for (UObject* Object : Earlier)
		{
			EarlierPackages.AddUnique(Object->GetPackage()->GetName());
			EarlierPaths.Add(Object->GetPathName());
		}
		if (!SetAside.Begin(EarlierPackages, FPaths::GetBaseFilename(Source)))
		{
			return 1;
		}
		if (!DeleteEarlierImport(Folder, Earlier))
		{
			return 1;
		}
		// Confirmed gone: no earlier package file left on disk, no earlier object still alive at its path.
		int32 LeftOnDisk = 0, LeftInMemory = 0;
		for (const FString& Name : EarlierPackages)
		{
			if (FPaths::FileExists(FPackageName::LongPackageNameToFilename(Name, FPackageName::GetAssetPackageExtension())))
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: %s is still on disk after the delete."), *Name);
				++LeftOnDisk;
			}
		}
		for (const FString& Path : EarlierPaths)
		{
			if (IsValid(FindObject<UObject>(nullptr, *Path)))
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: %s is still in memory after the delete."), *Path);
				++LeftInMemory;
			}
		}
		if (!ftcore::replaceDeleteHeld(LeftOnDisk, LeftInMemory))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: %d earlier assets left on disk and %d in memory; the import would keep them. Nothing saved."),
				LeftOnDisk, LeftInMemory);
			return 1;
		}
	}
	// What is alive in the prop's folders before the import in place: anything else under them after it, it made.
	TArray<TWeakObjectPtr<UObject>> Before;
	{
		TArray<UPackage*> Packages;
		PackagesUnder(Folder, Packages);
		for (UPackage* Package : Packages)
		{
			ForEachObjectWithPackage(Package, [&Before](UObject* Object)
			{
				Before.Add(Object);
				return true;
			}, EGetObjectsFlags::None);
		}
	}
	FPass Placed = ImportPass(Source, Dest, Options);
	if (!PassVerdict(Placed, TEXT("placed")))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: the staged import passed but the import in place did not; nothing saved."));
		return 1;
	}
	TArray<UPackage*> Save = Placed.Packages;
	PackagesUnder(Folder, Save);
	for (UPackage* Package : Staged.Packages)
	{
		// Shared packages the staged pass changed first (a prop master made or given a usage) are saved too; the staged
		// assets are not.
		if (Package && Package->GetName().StartsWith(TEXT("/Game/")) && !UnderPackagePath(Package->GetName(), kStageRoot))
		{
			Save.AddUnique(Package);
		}
	}
	// The stamp: each texture and material under the folder the placed import made takes the source hash; one it did not
	// make is skipped when nothing was deleted (this same file's), and stops the run after a delete (a kept asset).
	int32 Stamped = 0, Skipped = 0, Kept = 0;
	for (UPackage* Package : Save)
	{
		if (!UnderPackagePath(Package->GetName(), Folder))
		{
			continue;
		}
		ForEachObjectWithPackage(Package, [&](UObject* Object)
		{
			if (!Object->IsAsset() || !(Object->IsA<UTexture>() || Object->IsA<UMaterialInterface>()))
			{
				return true;
			}
			const bool bMade = !Before.Contains(TWeakObjectPtr<UObject>(Object));
			switch (ftcore::replaceStampOf(bMade, Action))
			{
			case ftcore::ReplaceStamp::Stamp:
				Package->GetMetaData().SetValue(Object, kSourceHashKey, *HashText);
				Package->MarkPackageDirty();
				++Stamped;
				break;
			case ftcore::ReplaceStamp::Skip:
				++Skipped;
				break;
			case ftcore::ReplaceStamp::Stop:
				UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: %s was not made by the import after the delete (an earlier asset kept)."),
					*Object->GetPathName());
				++Kept;
				break;
			}
			return true;
		}, EGetObjectsFlags::None);
	}
	if (Kept > 0)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: %d kept assets under %s; nothing saved."), Kept, *Folder);
		return 1;
	}
	// Every file the save may write is set aside first, and those not yet there listed: a save that fails part-way puts
	// back what it overwrote and removes what it made (SaveSetAside's destructor, which runs before SetAside's).
	FPackageSetAside SaveSetAside(TEXT("save"));
	{
		TArray<FString> SaveNames;
		for (UPackage* Package : Save)
		{
			SaveNames.AddUnique(Package->GetName());
		}
		if (!SaveSetAside.Begin(SaveNames, FPaths::GetBaseFilename(Source)))
		{
			return 1;
		}
	}
	const bool bSaved = UEditorLoadingAndSavingUtils::SavePackages(Save, false);
	UE_LOG(LogForgottenThird, Display, TEXT("FTImportProp: %d packages saved; %d textures and materials stamped with the source hash, %d of this same "
		"file's left as they were."), Save.Num(), Stamped, Skipped);
	if (!bSaved)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp: a package would not save."));
		UE_LOG(LogForgottenThird, Display, TEXT("FTImportProp: %d static meshes, failed."), Placed.Guards.meshes);
		return 1;
	}
	SaveSetAside.Drop();
	SetAside.Drop();
	UE_LOG(LogForgottenThird, Display, TEXT("FTImportProp: %d static meshes, ok."), Placed.Guards.meshes);
	return 0;
#else
	UE_LOG(LogForgottenThird, Error, TEXT("FTImportProp needs an editor build."));
	return 1;
#endif
}
