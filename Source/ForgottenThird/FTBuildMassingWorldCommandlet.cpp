#include "FTBuildMassingWorldCommandlet.h"
#include "FTBuildRoads.h"
#include "FTBuildBackdrop.h"
#include "FTBuildStandIns.h"
#include "FTBuildLawn.h"
#include "FTBuildLots.h"
#include "FTBuildHeroFarBank.h"
#include "FTClockTower.h"
#include "FTMaterialCheck.h"
#include "FTBuildPlinths.h"
#include "FTBuildShopInteriors.h"
#include "FTKitGlass.h"
#include "FTBuildDecals.h"
#include "FTCellInstancer.h"
#include "FTMiniMapSource.h"
#include "FTNightLightData.h"
#include "FTRoofDress.h"

#include "ForgottenThird.h"

#if WITH_EDITOR
#include "Animation/AnimSequence.h"
#include "Animation/SkeletalMeshActor.h"
#include "AssetCompilingManager.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Builders/CubeBuilder.h"
#include "Components/BrushComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "NiagaraActor.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "EditorWorldUtils.h"
#include "Engine/CollisionProfile.h"
#include "Engine/LevelStreamingAlwaysLoaded.h"
#include "Engine/PointLight.h"
#include "Engine/Polys.h"
#include "Engine/RectLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Hash/CityHash.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "Landscape.h"
#include "LandscapeDataAccess.h"
#include "LandscapeEdit.h"
#include "LandscapeInfo.h"
#include "LandscapeProxy.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include "Model.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "PhysicsEngine/BodySetup.h"
#include "StaticMeshAttributes.h"
#include "UObject/Package.h"
#include "UObject/PackageFileSummary.h"
#include "UObject/SavePackage.h"

#include "FTExploreDirector.h"
#include "FTExploreCharacter.h"
#include "FTWaterHolder.h"
#include "FTExploreGameMode.h"
#include "FTNightLook.h"
#include "FTNavIslands.h"
#include "FTPlateNavNull.h"
#include "FTSceneLook.h"
#include "FTWorldClockSubsystem.h"

#include "ftcore/DeleteGuard.h"
#include "ftcore/Greybox.h"
#include "ftcore/GreyGroundCut.h"
#include "ftcore/GreyRoom.h"
#include "ftcore/SwimIn.h"
#include "ftcore/HeroCorner.h"
#include "ftcore/Interior.h"
#include "ftcore/Json.h"
#include "ftcore/MassingDress.h"
#include "ftcore/MassingLayout.h"
#include "ftcore/MassingPlan.h"
#include "ftcore/MassingProps.h"
#include "ftcore/NavDump.h"
#include "ftcore/RoadGraph.h"
#include "ftcore/WorldChecks.h"
#include "ftcore/WorldLayout.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>
#endif

namespace
{
#if WITH_EDITOR
// A Landscape component is 2 x 63 quads.
// The hero corner's sub-level map is the strip's name with this after it (-HeroSubLevel, -HeroCornerOnly).
constexpr const TCHAR* kHeroSubLevelSuffix = TEXT("_HeroCorner");
constexpr int32 kLandSubsections = 2;
constexpr int32 kLandSubsectionQuads = 63;
// The sea's plane reaches this far (m) east of its west edge, and as far each way along the square.
// The water's own plane stays at 20 km: at 60 km the water surface rendered pure white from low eyes (rounds 11 and
// 12). A plain dark plate under the sea bed carries the sea on to the horizon and gives the water a floor past the
// height field's edge.
constexpr double kSeaReach = 20000.0;
constexpr double kSeaFarReach = 60000.0;
constexpr double kSeaFarDrop = 40.0; // m under the datum (the bed lies at -33 m at its deepest)
constexpr double kSeaBedDeepest = 33.0; // m under the datum
// The wall basin the lead may dive in (plan frame, metres): from the sea's edge out to its buoy line, between these
// two lines across the coast. -SeaDive=X0,Y0,X1,Y1 sets another box; -SeaDive=none, no free swim.
constexpr double kSeaDiveSouthY = 620.0;
constexpr double kSeaDiveNorthY = 720.0;
// How far (cm) the entry and a goal may lie from the navmesh and still count as on it.
const FVector kNavProjectExtent(300.0, 300.0, 600.0);
// How far (m) a goal's projection onto the navmesh may lie from the goal and still be the goal: across, and up or down.
// The box above is wide so a goal is found at all. Across: the navmesh stands back the agent's radius (35 cm) and up to
// one cell (19 cm) from every edge, so a goal by a wall meets its own floor up to 0.54 m off. Vertical: a goal's
// height over its floor may be up to about 0.5 m. A projection past either met another floor, a deck or a bed, and
// is its own outcome, "projected", not "reached".
constexpr double kNavGoalSlackAcross = 0.60;
constexpr double kNavGoalSlackVertical = 0.75;
// The frontage's keep-clear in navmesh terms (m): the agent's radius (35 cm) and one cell of the coarsest resolution (38
// cm, Config/DefaultEngine.ini), so the navmesh, cut back by the radius around a blocker, still meets every door, lane
// mouth, goal and district spawn. CheckBlockerNav holds it against the built navmesh's own radius and cells.
constexpr double kNavKeepMargin = 0.73;
// The material slot of a sloped box's mesh.
const FName kMassingSlot(TEXT("Massing"));
// The sun's angle: the world clock's at its start hour, so a built map, a day still and a fresh played day share it.
const FRotator kMassingSun = FTClock::StartSunRotation();
// With -World: a district's spawn stands on the highest deck or landing at most this far (m) over the higher of its
// plaza's floor and the ground there, so a raised landing counts and a roof over the spawn doesn't.
constexpr double kSpawnStepUp = 6.0;
// The lead's height (m), for a spawn that would stand inside a box.
constexpr double kLeadHeight = 1.8;
// The tag on the walls table's hidden blockers: the tour's edge legs tell a hidden wall from a built one by it.
const FName kHiddenWallTag(TEXT("FTHiddenWall"));
// -Coverage logs a line for each of this many of the largest islands it leaves out as roofs and interiors of built boxes.
constexpr size_t kCoverageInBoxLines = 12;
// -Props sets street furniture only on a floor over this (m): lower is the sea or its foreshore. -Kerbs, -Quay and
// -Frontage read the sea's side by it too.
constexpr double kPropDryAbove = 0.5;
// The ground's stuck groups (massingGroundRaises) each log at most this many of their boxes' ids, and the sea is near one
// whose footprint reaches this far (m) west of -Sea's edge.
constexpr int32 kStuckIdsShown = 8;
constexpr double kStuckSeaReach = 30.0;

FVector Cm(const ftcore::MassingVec& V)
{
	return FVector(V.x * 100.0, V.y * 100.0, V.z * 100.0);
}

FString Utf8(const std::string& Text)
{
	return FString(UTF8_TO_TCHAR(Text.c_str()));
}

std::string_view View(const TArray<uint8>& Bytes)
{
	return std::string_view(reinterpret_cast<const char*>(Bytes.GetData()), static_cast<size_t>(Bytes.Num()));
}

bool LoadBytes(const FString& File, TArray<uint8>& Bytes)
{
	if (File.IsEmpty() || !FFileHelper::LoadFileToArray(Bytes, *File))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: couldn't read '%s'."), *File);
		return false;
	}
	return true;
}

bool LoadBoxes(const FString& File, std::vector<ftcore::MassingBox>& Boxes)
{
	TArray<uint8> Bytes;
	if (!LoadBytes(File, Bytes))
	{
		return false;
	}
	std::string Error;
	if (!ftcore::importMassingBoxes(View(Bytes), Boxes, &Error))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: %s"), *File, *Utf8(Error));
		return false;
	}
	return true;
}

// -Props: the prop table (ftcore::importMassingProps).
bool LoadProps(const FString& File, std::vector<ftcore::MassingPropRule>& Rules)
{
	TArray<uint8> Bytes;
	std::string Error;
	if (!LoadBytes(File, Bytes))
	{
		return false;
	}
	if (!ftcore::importMassingProps(View(Bytes), Rules, &Error))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: %s"), *File, *Utf8(Error));
		return false;
	}
	return true;
}

// -Frontage: the frontage table (ftcore::importMassingFront).
bool LoadFront(const FString& File, std::vector<ftcore::MassingFrontRule>& Rules)
{
	TArray<uint8> Bytes;
	std::string Error;
	if (!LoadBytes(File, Bytes))
	{
		return false;
	}
	if (!ftcore::importMassingFront(View(Bytes), Rules, &Error))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: %s"), *File, *Utf8(Error));
		return false;
	}
	return true;
}

// -RoadDoors for the frontage: each door's foot grown by ftcore::kMassingFrontDoorClear (ftcore::importRoadDoors).
bool LoadFrontDoors(const FString& File, std::vector<ftcore::MassingFoot>& Doors)
{
	TArray<uint8> Bytes;
	std::string Error;
	if (!LoadBytes(File, Bytes))
	{
		return false;
	}
	if (!ftcore::importRoadDoors(View(Bytes), ftcore::kMassingFrontDoorClear, Doors, &Error))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: %s"), *File, *Utf8(Error));
		return false;
	}
	return true;
}

// A streets table (ftcore::importMassingStreets), left in the plan frame: the props', the frontage's or the kerbs'.
bool LoadStreets(const FString& File, std::vector<ftcore::MassingStreet>& Streets)
{
	TArray<uint8> Bytes;
	std::string Error;
	if (!LoadBytes(File, Bytes))
	{
		return false;
	}
	if (!ftcore::importMassingStreets(View(Bytes), Streets, &Error))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: %s"), *File, *Utf8(Error));
		return false;
	}
	return true;
}

// -Streets and -PropStreets must agree on which streets are pedestrian ways (the foot column): the kerbs and the road
// mouths read the one, the props and frontage the other. A street in both tables marked in only one fails the build.
bool StreetTablesAgreeOnFoot(const FString& StreetsFile, const FString& PropStreetsFile)
{
	if (StreetsFile.IsEmpty() || PropStreetsFile.IsEmpty() || StreetsFile == PropStreetsFile)
	{
		return true;
	}
	std::vector<ftcore::MassingStreet> Streets, PropStreets;
	if (!LoadStreets(StreetsFile, Streets) || !LoadStreets(PropStreetsFile, PropStreets))
	{
		return false;
	}
	int32 Marked = 0, Disagree = 0;
	for (const ftcore::MassingStreet& S : Streets)
	{
		Marked += S.foot ? 1 : 0;
		for (const ftcore::MassingStreet& P : PropStreets)
		{
			if (P.id == S.id && P.foot != S.foot)
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s is %s in %s but %s in %s: the foot columns must agree."),
					*Utf8(S.id), S.foot ? TEXT("a pedestrian way") : TEXT("open"), *FPaths::GetCleanFilename(StreetsFile),
					P.foot ? TEXT("a pedestrian way") : TEXT("open"), *FPaths::GetCleanFilename(PropStreetsFile));
				++Disagree;
			}
		}
	}
	if (Disagree == 0)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: %s and %s agree on the foot column, %d streets marked pedestrian ways."),
			*FPaths::GetCleanFilename(StreetsFile), *FPaths::GetCleanFilename(PropStreetsFile), Marked);
	}
	return Disagree == 0;
}

// The height field: its grid (south-west sample first, rows running north) and where it lies.
struct FHeightField
{
	int32 SamplesX = 0;
	int32 SamplesY = 0;
	double Spacing = 0.0;
	double OriginX = 0.0;
	double OriginY = 0.0;
	TArray<uint16> Grid;
};

bool LoadHeightField(const FString& JsonFile, FHeightField& Out)
{
	TArray<uint8> Bytes;
	if (!LoadBytes(JsonFile, Bytes))
	{
		return false;
	}
	ftcore::JsonDocument Doc;
	std::string Error;
	if (!Doc.parse(View(Bytes), &Error))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: %s"), *JsonFile, *Utf8(Error));
		return false;
	}
	const ftcore::JsonValue Root = Doc.root();
	Out.SamplesX = static_cast<int32>(Root["samples_x"].integer(0));
	Out.SamplesY = static_cast<int32>(Root["samples_y"].integer(0));
	Out.Spacing = Root["spacing_m"].number(0.0);
	Out.OriginX = Root["origin_of_sample_0_0_m"][0u].number(0.0);
	Out.OriginY = Root["origin_of_sample_0_0_m"][1u].number(0.0);
	const std::string Name(Root["file"].string());
	if (Out.SamplesX < 2 || Out.SamplesY < 2 || Out.Spacing <= 0.0 || Name.empty())
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s needs samples_x, samples_y, spacing_m and file."), *JsonFile);
		return false;
	}
	TArray<uint8> Raw;
	if (!LoadBytes(FPaths::Combine(FPaths::GetPath(JsonFile), Utf8(Name)), Raw))
	{
		return false;
	}
	const int64 Count = static_cast<int64>(Out.SamplesX) * Out.SamplesY;
	if (static_cast<int64>(Raw.Num()) != Count * 2)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: the height field holds %d bytes, not %lld."), Raw.Num(), Count * 2);
		return false;
	}
	Out.Grid.SetNumUninitialized(static_cast<int32>(Count));
	for (int32 I = 0; I < static_cast<int32>(Count); ++I)
	{
		Out.Grid[I] = static_cast<uint16>(Raw[2 * I] | (Raw[2 * I + 1] << 8)); // little-endian
	}
	return true;
}

// -Surfaces: the photographed look. What it needs is loaded, and the road mask worked out, before anything is built, so a
// missing surface or a bad street table fails the run with nothing made. See docs/WORLDS.md.
constexpr const TCHAR* kLookWorldPrefix = TEXT("solhaven_");
// The ground master's three layers, each with the surface it wears here: the pavement for all flat ground off the
// carriageway, the rock the steep faces turn to, and the carriageway, for which the set has no asphalt: bitumen (the
// nearest), else board concrete.
constexpr const TCHAR* kLookGroundId = TEXT("paving_slab");
constexpr const TCHAR* kLookRockId = TEXT("board_concrete");
constexpr const TCHAR* kLookRoadIds[] = {TEXT("bitumen_roof"), TEXT("board_concrete")};
// -LanePave=<m> (R5-LAYOUT): the carriageway and the lanes no wider wear worn asphalt (the shared clean_asphalt, no world
// prefix), each lane widened kLookLanePaveMargin each side in the road mask (ftcore::massingLanePave) so its feathered
// edge falls under the walls on the build-to line; the paving pads on those lanes are dropped (ftcore::massingDropLanePads).
// -HillRock=<m>: the ground turns to worn rock from that height up (the hills behind the town), not paving.
constexpr const TCHAR* kLookLaneRoadIds[] = {TEXT("clean_asphalt"), TEXT("bitumen_roof"), TEXT("board_concrete")};
constexpr const TCHAR* kLookHillRockIds[] = {TEXT("worn_rock_natural_01"), TEXT("board_concrete")};
constexpr double kLookLanePaveMargin = 0.5;
constexpr double kLookLanePadReach = 0.5;
// The road mask's size, in pixels a side. 8192 over the field's ~3.5 km is about 0.43 m a pixel.
constexpr int32 kLookMaskSize = 8192;
// The mask reaches this far (m) past the field's furthest edge, so its outermost ring (always empty) is off the ground.
constexpr double kLookMaskMargin = 8.0;
// The rock starts this far (m) over the field's highest ground: only the steep faces turn to rock.
constexpr double kLookRockClearance = 20.0;

struct FLook
{
	UMaterialInterface* Box[ftcore::kMassingLookSurfaceCount] = {};
	int32 BoxCount[ftcore::kMassingLookSurfaceCount] = {};
	UMaterialInterface* GroundMaster = nullptr;
	UMaterialInterface* Water = nullptr;
	// The ground's layers in FTScene::GroundLayers' order: the surface's id, its tile size and its three maps.
	FString LayerId[UE_ARRAY_COUNT(FTScene::GroundLayers)];
	float LayerTileCm[UE_ARRAY_COUNT(FTScene::GroundLayers)] = {};
	UTexture* LayerMap[UE_ARRAY_COUNT(FTScene::GroundLayers)][UE_ARRAY_COUNT(FTScene::SurfaceMaps)] = {};
	TArray<uint8> Mask;
	double MaskSideM = 0.0;
	float RockAltitudeM = 0.f;
	int32 StreetCount = 0;
	double LanePaveUpTo = 0.0; // -LanePave
	double HillRockM = 0.0;    // -HillRock
};

UMaterialInterface* LoadLookMaterial(const FString& Package)
{
	UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, *(Package + TEXT(".") + FPackageName::GetShortName(Package)), nullptr,
		LOAD_NoWarn | LOAD_Quiet);
	if (!Material)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Surfaces: %s is missing."), *Package);
	}
	return Material;
}

// Loads surface Id's three maps into Maps. False, quietly, when one is missing.
bool LoadLookMaps(const FString& Id, UTexture* (&Maps)[UE_ARRAY_COUNT(FTScene::SurfaceMaps)])
{
	for (int32 M = 0; M < UE_ARRAY_COUNT(FTScene::SurfaceMaps); ++M)
	{
		Maps[M] = FTScene::LoadSurfaceTexture(Id, FTScene::SurfaceMaps[M].Suffix);
		if (!Maps[M])
		{
			return false;
		}
	}
	return true;
}

bool PrepareLook(const FString& StreetsFile, const ftcore::MassingStreetSections& Sections, const FHeightField& Field, double Side, FLook& Look)
{
	// The boxes' surfaces: the 15 photographed instances of the world surface master, Solhaven's.
	for (size_t S = 0; S < ftcore::kMassingLookSurfaceCount; ++S)
	{
		const std::string Id(ftcore::massingLookSurfaceId(static_cast<ftcore::MassingLookSurface>(S)));
		// The lawn wears the project's grass surface (no world prefix), given its own macro variation in the map (LawnLook).
		Look.Box[S] = static_cast<ftcore::MassingLookSurface>(S) == ftcore::MassingLookSurface::Lawn
			? LoadLookMaterial(FTScene::SurfaceInstancePackage(TEXT("leafy_grass")))
			: LoadLookMaterial(FTScene::SurfaceInstancePackage(kLookWorldPrefix + Utf8(Id)));
		if (!Look.Box[S])
		{
			return false;
		}
	}
	Look.Water = LoadLookMaterial(FTScene::LookWaterMaterial);
	Look.GroundMaster = LoadLookMaterial(FTScene::GroundMaterial);
	if (!Look.Water || !Look.GroundMaster)
	{
		return false;
	}

	ftcore::SurfaceTable Table;
	if (!FTScene::LoadSurfaceTable(Table))
	{
		return false;
	}
	const auto Layer = [&](int32 L, const TCHAR* const* Ids, int32 IdCount)
	{
		for (int32 I = 0; I < IdCount * 2; ++I)
		{
			// The world's own surface first, then a shared one of the same id (clean_asphalt has no world prefix).
			const FString Id = (I % 2 == 0 ? FString(kLookWorldPrefix) : FString()) + FString(Ids[I / 2]);
			const int32 At = Table.find(std::string(TCHAR_TO_UTF8(*Id)));
			if (At >= 0 && LoadLookMaps(Id, Look.LayerMap[L]))
			{
				Look.LayerId[L] = Id;
				Look.LayerTileCm[L] = Table.surfaces[static_cast<size_t>(At)].tileCm;
				return true;
			}
		}
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Surfaces: the ground's %s layer has no built surface (tried %s...); run FTBuildSurfaces."),
			FTScene::GroundLayers[L].Name, *(kLookWorldPrefix + FString(Ids[0])));
		return false;
	};
	static_assert(UE_ARRAY_COUNT(FTScene::GroundLayers) == 3, "the ground master's layers are ground, rock and road");
	for (int32 L = 0; L < 3; ++L)
	{
		bool bOk = false;
		switch (FTScene::GroundLayers[L].Role)
		{
		case ftcore::SurfaceRole::Ground:
			bOk = Layer(L, &kLookGroundId, 1);
			break;
		case ftcore::SurfaceRole::Rock:
			bOk = Look.HillRockM > 0.0 ? Layer(L, kLookHillRockIds, UE_ARRAY_COUNT(kLookHillRockIds)) : Layer(L, &kLookRockId, 1);
			break;
		default:
			bOk = Look.LanePaveUpTo > 0.0 ? Layer(L, kLookLaneRoadIds, UE_ARRAY_COUNT(kLookLaneRoadIds))
										  : Layer(L, kLookRoadIds, UE_ARRAY_COUNT(kLookRoadIds));
			break;
		}
		if (!bOk)
		{
			return false;
		}
	}

	// The streets, in the engine frame, and the mask over the whole field. The master reads the mask as
	// world XY / MaskSideCm + 0.5, so the mask is centred on the engine's origin, not on the field: it reaches
	// the field's furthest edge from there, and a little past it.
	TArray<uint8> Bytes;
	if (!LoadBytes(StreetsFile, Bytes))
	{
		return false;
	}
	std::vector<ftcore::MassingStreet> Streets;
	std::string Error;
	if (!ftcore::importMassingStreets(View(Bytes), Streets, &Error))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: %s"), *StreetsFile, *Utf8(Error));
		return false;
	}
	// -SharedUpTo leaves the shared surfaces out of the mask, so the ground's paving runs across them.
	size_t Paved = 0;
	ftcore::MassingStreetSections MaskSections = Sections;
	if (Look.LanePaveUpTo > 0.0)
	{
		// -LanePave: the lanes stay in the mask, widened, so the road layer runs wall to wall across them.
		const size_t Lanes = ftcore::massingLanePave(Streets, Look.LanePaveUpTo, kLookLanePaveMargin);
		MaskSections.sharedUpTo = 0.0;
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -LanePave: %d lanes (%.1f m wide and under) paved wall to wall in the road "
			"mask, %.1f m past each wall line."), static_cast<int32>(Lanes), Look.LanePaveUpTo, kLookLanePaveMargin);
	}
	const size_t Shared = ftcore::massingStreetSections(Streets, MaskSections, &Paved);
	if (Shared > 0 || Paved > 0)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: road mask: %d shared surfaces (%.1f m wide and under) left to the paving, %d streets "
			"given pavements by -KerbBand."), static_cast<int32>(Shared), Sections.sharedUpTo, static_cast<int32>(Paved));
	}
	ftcore::massingStreetsToEngine(Streets, Side);
	Look.StreetCount = static_cast<int32>(Streets.size());

	const size_t LandSide = ftcore::massingLandscapeSide(static_cast<size_t>(Field.SamplesX), static_cast<size_t>(Field.SamplesY),
		static_cast<size_t>(kLandSubsections * kLandSubsectionQuads));
	const ftcore::MassingVec Corner = ftcore::massingLandscapeCorner(Side, Field.OriginX, Field.OriginY, Field.Spacing, LandSide);
	const double Extent = static_cast<double>(LandSide - 1) * Field.Spacing;
	const double Half = FMath::Max(
		FMath::Max(FMath::Abs(Corner.x), FMath::Abs(Corner.x + Extent)), FMath::Max(FMath::Abs(Corner.y), FMath::Abs(Corner.y + Extent)));
	Look.MaskSideM = FMath::CeilToDouble(2.0 * (Half + kLookMaskMargin));
	Look.Mask.SetNumZeroed(kLookMaskSize * kLookMaskSize);
	ftcore::massingRoadMask(Streets, static_cast<size_t>(kLookMaskSize), Look.MaskSideM, ftcore::kMassingRoadFeather, Look.Mask.GetData());

	uint16 Highest = 0;
	for (const uint16 H : Field.Grid)
	{
		Highest = FMath::Max(Highest, H);
	}
	Look.RockAltitudeM = static_cast<float>(ftcore::massingHeightFromValue(Highest) + kLookRockClearance);
	if (Look.HillRockM > 0.0)
	{
		Look.RockAltitudeM = static_cast<float>(Look.HillRockM);
	}
	return true;
}

// The material a built box wears under -Surfaces, counted by class.
UMaterialInterface* WearLook(FLook& Look, const ftcore::MassingBox& Box)
{
	const int32 Class = static_cast<int32>(ftcore::massingLookSurface(Box));
	++Look.BoxCount[Class];
	return Look.Box[Class];
}

// The Landscape's instance of the ground master, MI_Massing_Look_Ground, with the road mask T_Massing_RoadMask in Package.
// ShapeMask and FlowMask stay at the master's defaults (a flat shape and no flow: nothing to say over this field).
UMaterialInterface* LookGround(UPackage* Package, const FLook& Look)
{
	UTexture2D* RoadMask = FTScene::NewGroundMask(Package, TEXT("T_Massing_RoadMask"), kLookMaskSize, Look.Mask.GetData(), RF_Public);
	UMaterialInstanceConstant* Mic = NewObject<UMaterialInstanceConstant>(Package, TEXT("MI_Massing_Look_Ground"), RF_Public);
	Mic->SetParentEditorOnly(Look.GroundMaster);
	for (int32 L = 0; L < UE_ARRAY_COUNT(FTScene::GroundLayers); ++L)
	{
		const FString Name = FTScene::GroundLayers[L].Name;
		for (int32 M = 0; M < UE_ARRAY_COUNT(FTScene::SurfaceMaps); ++M)
		{
			Mic->SetTextureParameterValueEditorOnly(FMaterialParameterInfo(*(Name + FTScene::SurfaceMaps[M].Name)), Look.LayerMap[L][M]);
		}
		Mic->SetVectorParameterValueEditorOnly(FMaterialParameterInfo(*(Name + TEXT("Tint"))), FLinearColor(1.f, 1.f, 1.f));
		Mic->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(*(Name + TEXT("TileCm"))), Look.LayerTileCm[L]);
	}
	Mic->SetTextureParameterValueEditorOnly(FMaterialParameterInfo(TEXT("RoadMask")), RoadMask);
	Mic->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("MaskSideCm")), static_cast<float>(Look.MaskSideM * 100.0));
	Mic->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("RockAltitudeCm")), Look.RockAltitudeM * 100.f);
	Mic->PostEditChange();
	return Mic;
}

// One line for -Surfaces: the boxes by surface class, the streets and the mask, the ground's layers and the sea's material.
void LogLook(const FLook& Look, bool bSea)
{
	FString Boxes;
	for (size_t S = 0; S < ftcore::kMassingLookSurfaceCount; ++S)
	{
		const ftcore::MassingLookSurface Surface = static_cast<ftcore::MassingLookSurface>(S);
		Boxes += FString::Printf(TEXT("%s%s%s %d"), S > 0 ? TEXT(", ") : TEXT(""), ftcore::massingLookIsBuilding(Surface) ? TEXT("wall ") : TEXT(""),
			*Utf8(std::string(ftcore::massingLookSurfaceId(Surface))), Look.BoxCount[S]);
	}
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: look: boxes by surface: %s; %d streets read; road mask %d x %d px over %.0f m "
		"(%.3f m a pixel), centred on the engine origin; ground wears %s, rock %s, road %s, rock from %.1f m up; sea wears %s."),
		*Boxes, Look.StreetCount, kLookMaskSize, kLookMaskSize, Look.MaskSideM, Look.MaskSideM / kLookMaskSize, *Look.LayerId[0], *Look.LayerId[1],
		*Look.LayerId[2], Look.RockAltitudeM, bSea ? *Look.Water->GetPathName() : TEXT("no sea"));
}

struct FGoal
{
	FString Id;
	double X = 0.0;
	double Y = 0.0;
	double Z = 0.0;
	bool bSpawn = false; // the row names a spawn (spawn_x, spawn_y)
	double SpawnX = 0.0;
	double SpawnY = 0.0;
	// The goal's own start (start_x, start_y, start_z, plan m, z the floor): walked from there, not the map's entry.
	bool bStart = false;
	double StartX = 0.0;
	double StartY = 0.0;
	double StartZ = 0.0;
	// Massing ids, each optional: held, a box held for its own piece that the goal stands inside or on (the goal is
	// listed apart, not walked or counted); goal_box and spawn_box, a box the goal or the spawn is a temporary
	// placement just outside of. Their rows in the massing table once it is read, else INDEX_NONE.
	FString Held;
	FString GoalBox;
	FString SpawnBox;
	int32 HeldAt = INDEX_NONE;
	int32 GoalBoxAt = INDEX_NONE;
	int32 SpawnBoxAt = INDEX_NONE;
};

// A CSV with the columns id, x, y, z and optionally spawn_x, spawn_y, held, goal_box, spawn_box, and start_x, start_y,
// start_z as a set of three (in any order, others skipped; a row may leave the optional fields empty; a start is all
// three numbers or all three empty, ftcore::goalStartRead); '#' lines are comments.
bool LoadGoals(const FString& File, TArray<FGoal>& Goals)
{
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *File))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: couldn't read '%s'."), *File);
		return false;
	}
	TArray<FString> Lines;
	Text.ParseIntoArrayLines(Lines);
	int32 Col[4] = {INDEX_NONE, INDEX_NONE, INDEX_NONE, INDEX_NONE};
	const TCHAR* const Names[4] = {TEXT("id"), TEXT("x"), TEXT("y"), TEXT("z")};
	int32 SpawnCol[2] = {INDEX_NONE, INDEX_NONE};
	const TCHAR* const SpawnNames[2] = {TEXT("spawn_x"), TEXT("spawn_y")};
	int32 BoxCol[3] = {INDEX_NONE, INDEX_NONE, INDEX_NONE};
	const TCHAR* const BoxNames[3] = {TEXT("held"), TEXT("goal_box"), TEXT("spawn_box")};
	int32 StartCol[3] = {INDEX_NONE, INDEX_NONE, INDEX_NONE};
	const TCHAR* const StartNames[3] = {TEXT("start_x"), TEXT("start_y"), TEXT("start_z")};
	bool bHeader = false;
	for (int32 L = 0; L < Lines.Num(); ++L)
	{
		const FString Line = Lines[L].TrimStartAndEnd();
		if (Line.IsEmpty() || Line.StartsWith(TEXT("#")) || Line.StartsWith(TEXT("\"#")))
		{
			continue;
		}
		TArray<FString> Fields;
		Line.ParseIntoArray(Fields, TEXT(","), false);
		if (!bHeader)
		{
			for (int32 C = 0; C < 4; ++C)
			{
				Col[C] = Fields.IndexOfByPredicate([&](const FString& F) { return F.TrimStartAndEnd() == Names[C]; });
				if (Col[C] == INDEX_NONE)
				{
					UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s has no column %s."), *File, Names[C]);
					return false;
				}
			}
			for (int32 C = 0; C < 2; ++C)
			{
				SpawnCol[C] = Fields.IndexOfByPredicate([&](const FString& F) { return F.TrimStartAndEnd() == SpawnNames[C]; });
			}
			if ((SpawnCol[0] == INDEX_NONE) != (SpawnCol[1] == INDEX_NONE))
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s has one of spawn_x and spawn_y without the other."), *File);
				return false;
			}
			for (int32 C = 0; C < 3; ++C)
			{
				BoxCol[C] = Fields.IndexOfByPredicate([&](const FString& F) { return F.TrimStartAndEnd() == BoxNames[C]; });
				StartCol[C] = Fields.IndexOfByPredicate([&](const FString& F) { return F.TrimStartAndEnd() == StartNames[C]; });
			}
			if ((StartCol[0] == INDEX_NONE) != (StartCol[1] == INDEX_NONE) || (StartCol[0] == INDEX_NONE) != (StartCol[2] == INDEX_NONE))
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s has some of start_x, start_y and start_z, not all three."), *File);
				return false;
			}
			bHeader = true;
			continue;
		}
		FGoal Goal;
		Goal.Id = Fields.IsValidIndex(Col[0]) ? Fields[Col[0]].TrimStartAndEnd() : FString();
		double* const Values[3] = {&Goal.X, &Goal.Y, &Goal.Z};
		for (int32 C = 1; C < 4; ++C)
		{
			if (Goal.Id.IsEmpty() || !Fields.IsValidIndex(Col[C]) || !LexTryParseString(*Values[C - 1], *Fields[Col[C]].TrimStartAndEnd()))
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: a goal row needs an id and numbers for x, y and z: '%s'."), *File,
					*Line);
				return false;
			}
		}
		if (SpawnCol[0] != INDEX_NONE)
		{
			const FString SX = Fields.IsValidIndex(SpawnCol[0]) ? Fields[SpawnCol[0]].TrimStartAndEnd() : FString();
			const FString SY = Fields.IsValidIndex(SpawnCol[1]) ? Fields[SpawnCol[1]].TrimStartAndEnd() : FString();
			Goal.bSpawn = !SX.IsEmpty() || !SY.IsEmpty();
			if (Goal.bSpawn && (!LexTryParseString(Goal.SpawnX, *SX) || !LexTryParseString(Goal.SpawnY, *SY)))
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: a goal's spawn needs numbers for both spawn_x and spawn_y: '%s'."),
					*File, *Line);
				return false;
			}
		}
		if (StartCol[0] != INDEX_NONE)
		{
			FString S[3];
			for (int32 C = 0; C < 3; ++C)
			{
				S[C] = Fields.IsValidIndex(StartCol[C]) ? Fields[StartCol[C]].TrimStartAndEnd() : FString();
			}
			const FTCHARToUTF8 SX(*S[0]), SY(*S[1]), SZ(*S[2]);
			const auto View = [](const FTCHARToUTF8& U) {
				return std::string_view(reinterpret_cast<const char*>(U.Get()), static_cast<std::size_t>(U.Length()));
			};
			const ftcore::GoalStartRead Read = ftcore::goalStartRead(View(SX), View(SY), View(SZ), Goal.StartX, Goal.StartY, Goal.StartZ);
			if (Read == ftcore::GoalStartRead::Bad)
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: a goal's start needs numbers for all of start_x, start_y and start_z, "
					"or none: '%s'."), *File, *Line);
				return false;
			}
			Goal.bStart = Read == ftcore::GoalStartRead::Start;
		}
		FString* const Refs[3] = {&Goal.Held, &Goal.GoalBox, &Goal.SpawnBox};
		for (int32 C = 0; C < 3; ++C)
		{
			if (Fields.IsValidIndex(BoxCol[C]))
			{
				*Refs[C] = Fields[BoxCol[C]].TrimStartAndEnd();
			}
		}
		if (!Goal.Held.IsEmpty() && !Goal.GoalBox.IsEmpty())
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: a goal is held or a temporary placement, not both: '%s'."), *File, *Line);
			return false;
		}
		if (!Goal.SpawnBox.IsEmpty() && !Goal.bSpawn)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: a spawn_box needs the row's spawn_x and spawn_y: '%s'."), *File, *Line);
			return false;
		}
		Goals.Add(Goal);
	}
	return true;
}

// One row of the -Kit table: a finished mesh that stands in for a box.
struct FKitRow
{
	FString Box;
	FString Asset;
	bool bFit = false;
	bool bHide = false; // asset "none": the box is only hidden, another row's mesh standing in for it
	double Turn = 0.0;
	double Dz = 0.0;
	int32 BoxAt = INDEX_NONE;
	UStaticMesh* Mesh = nullptr;
};

// A CSV with the columns box (a massing id) and asset (a static mesh's object path) and optionally fit ("real", the
// default, or "footprint"), turn and dz (ftcore::massingKitPlacement), in any order, others skipped; a row may leave
// the optional fields empty; '#' lines are comments. The asset "none" places nothing and only hides the box, for a
// box another row's mesh stands in for (masts on a crown's mesh).
bool LoadKit(const FString& File, TArray<FKitRow>& Rows)
{
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *File))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: couldn't read '%s'."), *File);
		return false;
	}
	TArray<FString> Lines;
	Text.ParseIntoArrayLines(Lines);
	int32 BoxCol = INDEX_NONE, AssetCol = INDEX_NONE, FitCol = INDEX_NONE, TurnCol = INDEX_NONE, DzCol = INDEX_NONE;
	bool bHeader = false;
	for (const FString& Raw : Lines)
	{
		const FString Line = Raw.TrimStartAndEnd();
		if (Line.IsEmpty() || Line.StartsWith(TEXT("#")) || Line.StartsWith(TEXT("\"#")))
		{
			continue;
		}
		TArray<FString> Fields;
		Line.ParseIntoArray(Fields, TEXT(","), false);
		for (FString& Field : Fields)
		{
			Field.TrimStartAndEndInline();
		}
		if (!bHeader)
		{
			BoxCol = Fields.IndexOfByKey(TEXT("box"));
			AssetCol = Fields.IndexOfByKey(TEXT("asset"));
			FitCol = Fields.IndexOfByKey(TEXT("fit"));
			TurnCol = Fields.IndexOfByKey(TEXT("turn"));
			DzCol = Fields.IndexOfByKey(TEXT("dz"));
			if (BoxCol == INDEX_NONE || AssetCol == INDEX_NONE)
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s needs the columns box and asset."), *File);
				return false;
			}
			bHeader = true;
			continue;
		}
		FKitRow Row;
		Row.Box = Fields.IsValidIndex(BoxCol) ? Fields[BoxCol] : FString();
		Row.Asset = Fields.IsValidIndex(AssetCol) ? Fields[AssetCol] : FString();
		const FString Fit = Fields.IsValidIndex(FitCol) ? Fields[FitCol] : FString();
		const FString Turn = Fields.IsValidIndex(TurnCol) ? Fields[TurnCol] : FString();
		const FString Dz = Fields.IsValidIndex(DzCol) ? Fields[DzCol] : FString();
		Row.bFit = Fit == TEXT("footprint");
		Row.bHide = Row.Asset == TEXT("none");
		if (Row.Box.IsEmpty() || Row.Asset.IsEmpty() || !(Fit.IsEmpty() || Fit == TEXT("real") || Row.bFit) ||
			!(Turn.IsEmpty() || LexTryParseString(Row.Turn, *Turn)) || !(Dz.IsEmpty() || LexTryParseString(Row.Dz, *Dz)))
		{
			UE_LOG(LogForgottenThird, Error,
				TEXT("FTBuildMassingWorld: %s: a kit row needs a box and an asset, fit real or footprint, and numbers for turn and dz: '%s'."), *File,
				*Line);
			return false;
		}
		Rows.Add(Row);
	}
	return true;
}

// What a box is, for the log.
const TCHAR* BoxKind(const ftcore::MassingBox& Box)
{
	const ftcore::MassingRole Role = ftcore::massingRole(Box);
	if (ftcore::massingVisible(Role))
	{
		return TEXT("a built box");
	}
	return Role == ftcore::MassingRole::Hidden ? TEXT("a hidden kind, not built") : TEXT("a row the build skips");
}

// Where a plan point stands against a box, for the log: off its footprint, over its top or under its bottom (true), or
// inside it (false).
bool Against(const ftcore::MassingBox& Box, double X, double Y, double Z, FString& Out)
{
	const double Gap = ftcore::massingFootprintGap(Box, X, Y);
	if (Gap > 0.0)
	{
		Out = FString::Printf(TEXT("%.1f m off its footprint"), Gap);
		return true;
	}
	if (Z >= Box.z1)
	{
		Out = FString::Printf(TEXT("%.1f m over its top"), Z - Box.z1);
		return true;
	}
	if (Z <= Box.z0)
	{
		Out = FString::Printf(TEXT("%.1f m under its bottom"), Box.z0 - Z);
		return true;
	}
	Out = TEXT("inside it");
	return false;
}

// "x,y" or "x,y,z" (metres); false if malformed.
bool ParsePoint(const FString& Text, int32 Count, double* Out)
{
	TArray<FString> Parts;
	Text.ParseIntoArray(Parts, TEXT(","), false);
	if (Parts.Num() != Count)
	{
		return false;
	}
	for (int32 I = 0; I < Count; ++I)
	{
		if (!LexTryParseString(Out[I], *Parts[I].TrimStartAndEnd()))
		{
			return false;
		}
	}
	return true;
}

// A tint of the world surface material, saved inside the map package; a Roughness of 0 or more replaces the master's, and
// a Variation of 0 or more replaces its mottle's amount (M_WorldSurface's "Variation", 0.12 by default:
// FTBuildWorldMaterialsCommandlet.cpp BuildSurfaceMaterial; 0 is the flat face the grey card wears).
UMaterialInterface* Tint(UPackage* Package, UMaterialInterface* Base, const TCHAR* Name, const FLinearColor& Color, float Roughness = -1.f,
	float Variation = -1.f)
{
	UMaterialInstanceConstant* Mic = NewObject<UMaterialInstanceConstant>(Package, Name, RF_Public);
	Mic->SetParentEditorOnly(Base);
	Mic->SetVectorParameterValueEditorOnly(FMaterialParameterInfo(TEXT("Color")), Color);
	if (Roughness >= 0.f)
	{
		Mic->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("Roughness")), Roughness);
	}
	if (Variation >= 0.f)
	{
		Mic->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("Variation")), Variation);
	}
	Mic->PostEditChange();
	return Mic;
}

AStaticMeshActor* Block(UWorld* World, const FActorSpawnParameters& Spawn, UStaticMesh* Mesh, UMaterialInterface* Material, const FString& Label,
	const FVector& Location, const FVector& Scale, double Yaw, double Pitch = 0.0, double Roll = 0.0)
{
	AStaticMeshActor* Prop = World->SpawnActor<AStaticMeshActor>(Location, FRotator(Pitch, Yaw, Roll), Spawn);
	Prop->GetStaticMeshComponent()->SetStaticMesh(Mesh);
	if (Material)
	{
		Prop->GetStaticMeshComponent()->SetMaterial(0, Material);
	}
	Prop->SetActorScale3D(Scale);
	Prop->SetActorLabel(Label);
	return Prop;
}

// -NightLamps: a light point under the head of every placed mesh whose path names kNightLampMesh (the TQ-04 street
// lamp: its arm out along +X from the pole at about 0.2 of its bounds, the cobra head over 0.5 to 1.0 of X, the lens'
// bottom at 0.94 of Z), and a lens for its head. The point is at kNightLampHeadX, Y and Z of the mesh's bounds, just
// under the lens. No light actor is built: the points, the shopfronts' spill points and the light values
// (FTNightLight::) go in the map's one AFTNightLights (FTNightLightData.h), and at run time a small pool of spots
// moves to the points nearest the camera at night.
constexpr const TCHAR* kNightLampMesh = TEXT("TQ-04");
constexpr double kNightLampHeadX = 0.75, kNightLampHeadY = 0.5, kNightLampHeadZ = 0.93;
constexpr double kNightLampLensZ = 0.94;      // the lens' bottom, a share of the bounds' Z: the disc hangs from it
constexpr double kNightLampLensLong = 0.45;   // m along the arm
constexpr double kNightLampLensWide = 0.28;   // m across it
constexpr double kNightLampLensThick = 0.02;  // m

// The night lights being built: the holder, and the lamps' heads, the engine's cylinder as flat lenses wearing
// FTScene::NightLampMaterial (null when FTBuildSurfaces -Windows hasn't built it; the night look puts it on by the
// holder's FTScene::NightLampHeadTag). The TQ-04 mesh has one material, so the glow goes on the lens and not on the
// whole post. The lenses are gathered and added at once (FinishNightLamps).
struct FNightLampParts
{
	AFTNightLights* Lights = nullptr;
	UStaticMesh* Lens = nullptr;
	UMaterialInterface* Glow = nullptr;
	TArray<FTransform> Heads;
};

// A lamp mesh placed at Placed (see kNightLampMesh): its light point, straight under the head, goes in the data, and
// its lens (long along the arm, its top at the lens' bottom) in the heads to add.
void NightLamp(FNightLampParts& Parts, const UStaticMesh& Mesh, const FTransform& Placed)
{
	if (!Parts.Lights)
	{
		return;
	}
	const FBox Bounds = Mesh.GetBoundingBox();
	const FVector Head = Placed.TransformPosition(Bounds.Min + Bounds.GetSize() * FVector(kNightLampHeadX, kNightLampHeadY, kNightLampHeadZ));
	Parts.Lights->Data->LampAt.Add(FVector3f(Head));
	if (Parts.Lens)
	{
		const FVector Scale = Placed.GetScale3D();
		const FVector LensAt = Placed.TransformPosition(Bounds.Min + Bounds.GetSize() * FVector(kNightLampHeadX, kNightLampHeadY, kNightLampLensZ)) -
			FVector(0.0, 0.0, kNightLampLensThick * 50.0 * Scale.Z);
		Parts.Heads.Add(FTransform(FRotator(0.0, Placed.Rotator().Yaw, 0.0), LensAt,
			FVector(kNightLampLensLong, kNightLampLensWide, kNightLampLensThick) * Scale));
	}
}

// Adds the gathered lenses to the holder's LampHeads (no collision, no shadow, no navigation). Returns how many.
int32 FinishNightLamps(FNightLampParts& Parts)
{
	if (!Parts.Lights || !Parts.Lens || Parts.Heads.Num() == 0)
	{
		return 0;
	}
	UInstancedStaticMeshComponent* LampHeads = Parts.Lights->LampHeads;
	LampHeads->SetStaticMesh(Parts.Lens);
	if (Parts.Glow)
	{
		LampHeads->SetMaterial(0, Parts.Glow);
	}
	LampHeads->AddInstances(Parts.Heads, false, true);
	const int32 Added = Parts.Heads.Num();
	Parts.Heads.Reset();
	return Added;
}

// A shopfront's spill point (ftcore::massingShopLights, plan frame) in the data: a spot there faces out of its face,
// pitched Pitch (degrees under the horizontal) at Gain of the shop candela. Every call writes all four lists, so they
// stay index for index.
void NightShop(UFTNightLightData& Data, double Side, const ftcore::MassingShopLight& At, float Pitch = FTNightLight::ShopPitch, float Gain = 1.f)
{
	Data.ShopAt.Add(FVector3f(Cm(ftcore::massingEnginePoint(Side, At.x, At.y, At.z))));
	Data.ShopYaw.Add(static_cast<float>(ftcore::massingEngineYaw(At.face)));
	Data.ShopSlotPitch.Add(Pitch);
	Data.ShopGain.Add(Gain);
}

// A cover plate (ftcore::massingNavObstacle) as a navmesh obstacle: a UFTPlateNavNull on the plate's actor (a sloped
// box's own, or the holder of the cell a flat box is an instance of) holding the box's null strips
// (ftcore::massingNullBand). It stands in the world frame on its own (absolute location, rotation and scale), so the
// actor's transform doesn't move it: at the box's
// centre, the strips' middle height and the box's yaw, its X along the box's u and its Y along -w (the engine's Y runs
// south). Registered at once, so the navmesh build that follows takes it. Returns how many strips it holds.
int32 AddPlateNavNull(AActor& Built, const ftcore::MassingBox& Box, double Side)
{
	const size_t Count = ftcore::massingNullBandCount(Box);
	double Low = TNumericLimits<double>::Max();
	double High = TNumericLimits<double>::Lowest();
	for (size_t I = 0; I < Count; ++I)
	{
		const ftcore::MassingNullBand Band = ftcore::massingNullBand(Box, I);
		Low = FMath::Min(Low, Band.z0);
		High = FMath::Max(High, Band.z1);
	}
	const double Mid = (Low + High) * 0.5;
	UFTPlateNavNull* Null = NewObject<UFTPlateNavNull>(&Built, NAME_None); // a cell's holder carries many
	Null->NullBoxes.Reserve(static_cast<int32>(Count));
	FVector Extent = FVector::ZeroVector;
	for (size_t I = 0; I < Count; ++I)
	{
		const ftcore::MassingNullBand Band = ftcore::massingNullBand(Box, I);
		const FBox Strip(FVector(Band.u0, -Band.w1, Band.z0 - Mid) * 100.0, FVector(Band.u1, -Band.w0, Band.z1 - Mid) * 100.0);
		Null->NullBoxes.Add(Strip);
		Extent = Extent.ComponentMax(Strip.Min.GetAbs()).ComponentMax(Strip.Max.GetAbs());
	}
	Null->InitBoxExtent(Extent);
	Null->SetupAttachment(Built.GetRootComponent());
	Null->SetUsingAbsoluteLocation(true);
	Null->SetUsingAbsoluteRotation(true);
	Null->SetUsingAbsoluteScale(true);
	Null->SetRelativeTransform(FTransform(FRotator(0.0, ftcore::massingEngineYaw(Box.rot), 0.0), Cm(ftcore::massingEnginePoint(Side, Box.cx, Box.cy, Mid))));
	Built.AddInstanceComponent(Null);
	Null->RegisterComponent();
	return static_cast<int32>(Count);
}

// A canal's swim strip (ftcore::waterSwimStrip) as a navmesh null: a UFTPlateNavNull on
// Holder (the director) over the strip, from 1 m under the body's bed up to SwimDepth under its level, so the walk mesh
// on a bed deeper than SwimDepth goes and a shelf, a tread or a deck over the water stays. Placed in the world frame
// on its own (absolute), as AddPlateNavNull: its X along the body's own x, its Y along -y (the engine's Y runs south).
// Registered at once, so the navmesh build that follows takes it.
void AddSwimNull(AActor& Holder, const ftcore::WaterBody& PlanBody, const ftcore::WaterSwimStrip& Strip, double Side, double SwimDepth)
{
	const double Low = static_cast<double>(PlanBody.bed) - 1.0;
	const double High = static_cast<double>(PlanBody.level) - SwimDepth;
	const double Mid = (Low + High) * 0.5;
	const double HalfX = Strip.acrossIsY ? Strip.halfAlong : Strip.halfAcross;
	const double HalfY = Strip.acrossIsY ? Strip.halfAcross : Strip.halfAlong;
	UFTPlateNavNull* Null = NewObject<UFTPlateNavNull>(&Holder, NAME_None);
	const FBox Box(FVector(-HalfX, -HalfY, Low - Mid) * 100.0, FVector(HalfX, HalfY, High - Mid) * 100.0);
	Null->NullBoxes.Add(Box);
	Null->InitBoxExtent(Box.Max.GetAbs().ComponentMax(Box.Min.GetAbs()));
	Null->SetupAttachment(Holder.GetRootComponent());
	Null->SetUsingAbsoluteLocation(true);
	Null->SetUsingAbsoluteRotation(true);
	Null->SetUsingAbsoluteScale(true);
	const double YawDeg = FMath::RadiansToDegrees(FMath::Atan2(static_cast<double>(PlanBody.sinYaw), static_cast<double>(PlanBody.cosYaw)));
	Null->SetRelativeTransform(FTransform(FRotator(0.0, ftcore::massingEngineYaw(YawDeg), 0.0),
		Cm(ftcore::massingEnginePoint(Side, PlanBody.centre.x, PlanBody.centre.y, Mid))));
	Holder.AddInstanceComponent(Null);
	Null->RegisterComponent();
}

// A grey water row's run of swim cells (ftcore::waterCellRuns) as a navmesh null: a UFTPlateNavNull on
// Holder over the run, at the row's rotation, from 1 m under the run's lowest ground up to SwimDepth under the row's
// level (its top), so the walk mesh on a cell whose ground lies deeper than SwimDepth goes and a wade cell keeps its
// own. Placed and registered as AddSwimNull.
void AddCellNull(AActor& Holder, const ftcore::MassingBox& Row, const ftcore::WaterCellRun& Run, double Side, double SwimDepth)
{
	const double Low = static_cast<double>(Run.groundLow) - 1.0;
	const double High = Row.z1 - SwimDepth;
	const double Mid = (Low + High) * 0.5;
	const double HalfX = 0.5 * static_cast<double>(Run.u1 - Run.u0);
	const double HalfY = 0.5 * static_cast<double>(Run.w1 - Run.w0);
	const double U = 0.5 * static_cast<double>(Run.u0 + Run.u1);
	const double W = 0.5 * static_cast<double>(Run.w0 + Run.w1);
	const double A = FMath::DegreesToRadians(Row.rot);
	const double X = Row.cx + FMath::Cos(A) * U - FMath::Sin(A) * W;
	const double Y = Row.cy + FMath::Sin(A) * U + FMath::Cos(A) * W;
	UFTPlateNavNull* Null = NewObject<UFTPlateNavNull>(&Holder, NAME_None);
	const FBox Box(FVector(-HalfX, -HalfY, Low - Mid) * 100.0, FVector(HalfX, HalfY, High - Mid) * 100.0);
	Null->NullBoxes.Add(Box);
	Null->InitBoxExtent(Box.Max.GetAbs().ComponentMax(Box.Min.GetAbs()));
	Null->SetupAttachment(Holder.GetRootComponent());
	Null->SetUsingAbsoluteLocation(true);
	Null->SetUsingAbsoluteRotation(true);
	Null->SetUsingAbsoluteScale(true);
	Null->SetRelativeTransform(FTransform(FRotator(0.0, ftcore::massingEngineYaw(Row.rot), 0.0), Cm(ftcore::massingEnginePoint(Side, X, Y, Mid))));
	Holder.AddInstanceComponent(Null);
	Null->RegisterComponent();
}

// A swim cell's centre at its ground, kept for the check after the navmesh build: the nulls above should leave
// no walk mesh there.
struct FSwimCellProbe
{
	int32 Row = 0; // index into the rows' ids kept beside the probes
	FVector At;    // engine cm
};

// Each cell of a run (cells of CellSide along the row's own x, one cell across), its centre at the ground there, onto Out.
void AddCellProbes(const ftcore::MassingBox& Row, const ftcore::WaterCellRun& Run, float CellSide, const ftcore::MassingGround& Ground,
	double Side, int32 RowIndex, TArray<FSwimCellProbe>& Out)
{
	const double Length = static_cast<double>(Run.u1 - Run.u0);
	const int32 Count = CellSide > 0.f ? FMath::Max(1, FMath::RoundToInt32(Length / static_cast<double>(CellSide))) : 1;
	const double Step = Length / Count;
	const double W = 0.5 * static_cast<double>(Run.w0 + Run.w1);
	const double A = FMath::DegreesToRadians(Row.rot);
	for (int32 I = 0; I < Count; ++I)
	{
		const double U = static_cast<double>(Run.u0) + (I + 0.5) * Step;
		const double X = Row.cx + FMath::Cos(A) * U - FMath::Sin(A) * W;
		const double Y = Row.cy + FMath::Sin(A) * U + FMath::Cos(A) * W;
		const double Z = ftcore::massingGroundAt(Ground.grid, Ground.samplesX, Ground.samplesY, Ground.spacing, Ground.originX, Ground.originY, X, Y);
		Out.Add(FSwimCellProbe{RowIndex, Cm(ftcore::massingEnginePoint(Side, X, Y, Z))});
	}
}

// SlopedMesh's generator settings, read by it and folded into the mesh cache's key (SlopedCacheName), so a change to
// any of them names new meshes instead of reusing old ones.
constexpr double kSlopedUvCm = 100.0; // a UV unit a metre
constexpr bool bSlopedRecomputeNormals = false;
constexpr bool bSlopedRecomputeTangents = true;
constexpr bool bSlopedLightmapUvs = false;
constexpr ECollisionTraceFlag kSlopedCollision = CTF_UseComplexAsSimple;

// A sloped box's own mesh, its vertices relative to Pivot (cm), each face flat-shaded, with planar UVs in metres on
// the world and collision from its triangles.
UStaticMesh* SlopedMesh(UObject* Outer, const FString& Name, EObjectFlags Flags, const ftcore::MassingMesh& Shape, const FVector& Pivot,
	UMaterialInterface* Material)
{
	UStaticMesh* Mesh = NewObject<UStaticMesh>(Outer, *Name, Flags);
	FMeshDescription Desc;
	FStaticMeshAttributes Attributes(Desc);
	Attributes.Register();
	const FPolygonGroupID Group = Desc.CreatePolygonGroup();
	Attributes.GetPolygonGroupMaterialSlotNames()[Group] = kMassingSlot;
	TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
	TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
	TVertexInstanceAttributesRef<FVector2f> Uvs = Attributes.GetVertexInstanceUVs();
	std::array<FVertexID, 8> Verts;
	std::array<FVector, 8> Points;
	for (int32 I = 0; I < 8; ++I)
	{
		Points[I] = Cm(Shape.v[static_cast<size_t>(I)]);
		Verts[I] = Desc.CreateVertex();
		Positions[Verts[I]] = FVector3f(Points[I] - Pivot);
	}
	for (const auto& Quad : Shape.quads)
	{
		const FVector& A = Points[Quad[0]];
		const FVector& B = Points[Quad[1]];
		const FVector& C = Points[Quad[2]];
		const FVector& D = Points[Quad[3]];
		// The engine winds a face so its first triangle's cross product points in; the diagonals' cross product has
		// that orientation for a planar quad and doesn't fail on a thin one.
		const FVector Out = -FVector::CrossProduct(C - A, D - B).GetSafeNormal();
		const FVector AbsOut = Out.GetAbs();
		FVertexInstanceID Corners[4];
		for (int32 K = 0; K < 4; ++K)
		{
			const FVector& P = Points[Quad[K]];
			const FVertexInstanceID Inst = Desc.CreateVertexInstance(Verts[Quad[K]]);
			Normals[Inst] = FVector3f(Out);
			// Planar on the face's main axis, a unit a metre, on the world so neighbours line up.
			const FVector2D Uv = AbsOut.Z >= AbsOut.X && AbsOut.Z >= AbsOut.Y ? FVector2D(P.X, P.Y)
				: AbsOut.X >= AbsOut.Y                                          ? FVector2D(P.Y, -P.Z)
																				: FVector2D(P.X, -P.Z);
			Uvs[Inst] = FVector2f(Uv / kSlopedUvCm);
			Corners[K] = Inst;
		}
		Desc.CreatePolygon(Group, TArrayView<const FVertexInstanceID>(Corners, 4));
	}
	Mesh->GetStaticMaterials().Add(FStaticMaterial(Material, kMassingSlot, kMassingSlot));
	FStaticMeshSourceModel& Source = Mesh->AddSourceModel();
	Source.BuildSettings.bRecomputeNormals = bSlopedRecomputeNormals;
	Source.BuildSettings.bRecomputeTangents = bSlopedRecomputeTangents;
	// Lit by the shared look's dynamic lights (as the builders' cubes are), so no lightmap channel.
	Source.BuildSettings.bGenerateLightmapUVs = bSlopedLightmapUvs;
	Mesh->CreateMeshDescription(0, MoveTemp(Desc));
	Mesh->CommitMeshDescription(0);
	// A new mesh keeps an empty section map through its build, and the card task then sees no sections: 0 Lumen
	// cards (FTLumenCardsReport -Fresh). One entry per material slot.
	for (int32 S = 0; S < Mesh->GetStaticMaterials().Num(); ++S)
	{
		Mesh->GetSectionInfoMap().Set(0, S, FMeshSectionInfo(S));
	}
	Mesh->CreateBodySetup();
	Mesh->GetBodySetup()->CollisionTraceFlag = kSlopedCollision;
	Mesh->Build(true);
	Mesh->PostEditChange();
	return Mesh;
}

// A sloped box's shape (ftcore::massingMesh) and its mesh's pivot: under its centre, at its lowest vertex (cm).
FVector SlopedShape(const ftcore::MassingBox& Box, double Side, ftcore::MassingMesh& Shape)
{
	ftcore::massingMesh(Box, Side, 0.0, Shape);
	double Bottom = Shape.v[0].z;
	for (const ftcore::MassingVec& V : Shape.v)
	{
		Bottom = FMath::Min(Bottom, V.z);
	}
	return Cm(ftcore::massingEnginePoint(Side, Box.cx, Box.cy, Bottom));
}

// -MeshCache=<long package path> (say /Game/WorldCache/Massing: local only, in .gitignore): every sloped box's mesh in a
// package of its own, named by a hash of its shape and pivot, so a rebuild loads the meshes an earlier run built (their
// render data and distance fields from the DDC) instead of building them again. A cached mesh wears the world surface;
// the box's own material goes on its component, so no mesh points into a map package (the rock faces live in the map).
// The key: the version, SlopedMesh's generator settings (above it), and the shape and pivot quantised to 0.01 cm (so
// a last-bit float wobble or a -0.0 names the same mesh). Bump the version when SlopedMesh builds something else from
// the same shape and settings; WarmSlopedCache logs both.
constexpr uint32 kSlopedCacheVersion = 2;
constexpr double kSlopedCacheQuantumCm = 0.01;
// New cached meshes compiled and saved together: a chunk takes about a minute and a half.
constexpr int32 kSlopedCacheChunk = 100;

uint64 SlopedSettingsHash()
{
	const int64 Settings[] = {static_cast<int64>(kSlopedCacheVersion), FMath::RoundToInt64(kSlopedUvCm / kSlopedCacheQuantumCm),
		bSlopedRecomputeNormals ? 1 : 0, bSlopedRecomputeTangents ? 1 : 0, bSlopedLightmapUvs ? 1 : 0, static_cast<int64>(kSlopedCollision)};
	return CityHash64(reinterpret_cast<const char*>(Settings), static_cast<uint32>(sizeof(Settings)));
}

FString SlopedCacheName(const ftcore::MassingMesh& Shape, const FVector& Pivot)
{
	// Whole quanta: -0.0 and +0.0 both round to integer 0, so the sign of a zero never splits a key.
	const auto Q = [](double Cm) { return FMath::RoundToInt64(Cm / kSlopedCacheQuantumCm); };
	TArray<int64, TInlineAllocator<64>> Key;
	Key.Add(static_cast<int64>(SlopedSettingsHash()));
	for (const ftcore::MassingVec& V : Shape.v)
	{
		const FVector P = Cm(V);
		Key.Append({Q(P.X), Q(P.Y), Q(P.Z)});
	}
	Key.Append({Q(Pivot.X), Q(Pivot.Y), Q(Pivot.Z)});
	for (const auto& Quad : Shape.quads)
	{
		for (const auto Corner : Quad)
		{
			Key.Add(static_cast<int64>(Corner));
		}
	}
	const uint64 Hash = CityHash64(reinterpret_cast<const char*>(Key.GetData()), static_cast<uint32>(Key.Num() * sizeof(int64)));
	return FString::Printf(TEXT("SM_MC_%016llx"), Hash);
}

// Builds the cached meshes the drawn sloped boxes lack, compiling and saving them kSlopedCacheChunk at a time. Past
// Budget s from Start (0: no budget) it stops after a save and sets bStopped: the next run carries on from there.
// False when a save fails.
bool WarmSlopedCache(const FString& Cache, const std::vector<ftcore::MassingBox>& Boxes, double Side, UMaterialInterface* Material, double Start,
	double Budget, bool& bStopped, int32& Built)
{
	bStopped = false;
	int32 Hits = 0, Left = 0;
	Built = 0;
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: mesh cache %s: key version %u, generator settings %016llx, quantum %.2f cm."), *Cache,
		kSlopedCacheVersion, SlopedSettingsHash(), kSlopedCacheQuantumCm);
	TArray<UPackage*> Pending;
	TSet<FString> Seen;
	const auto SavePending = [&Pending]() {
		FAssetCompilingManager::Get().FinishAllCompilation();
		for (UPackage* Pack : Pending)
		{
			UStaticMesh* Mesh = FindObject<UStaticMesh>(Pack, *FPackageName::GetShortName(Pack));
			const FString File = FPackageName::LongPackageNameToFilename(Pack->GetName(), FPackageName::GetAssetPackageExtension());
			FSavePackageArgs Save;
			Save.TopLevelFlags = RF_Public | RF_Standalone;
			Save.SaveFlags = SAVE_NoError;
			if (!Mesh || !UPackage::SavePackage(Pack, Mesh, *File, Save))
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: mesh cache: couldn't save %s."), *File);
				return false;
			}
		}
		Pending.Reset();
		return true;
	};
	for (const ftcore::MassingBox& Box : Boxes)
	{
		if (!Box.sloped || !ftcore::massingVisible(ftcore::massingRole(Box)))
		{
			continue;
		}
		ftcore::MassingMesh Shape;
		const FVector Pivot = SlopedShape(Box, Side, Shape);
		const FString Name = SlopedCacheName(Shape, Pivot);
		bool bSeen = false;
		Seen.Add(Name, &bSeen);
		if (bSeen)
		{
			continue;
		}
		const FString PackageName = Cache / Name;
		if (FPackageName::DoesPackageExist(PackageName))
		{
			++Hits;
			continue;
		}
		if (bStopped)
		{
			++Left;
			continue;
		}
		UPackage* Pack = CreatePackage(*PackageName);
		UStaticMesh* Mesh = SlopedMesh(Pack, Name, RF_Public | RF_Standalone, Shape, Pivot, Material);
		FAssetRegistryModule::AssetCreated(Mesh);
		Pack->MarkPackageDirty();
		Pending.Add(Pack);
		++Built;
		if (Pending.Num() >= kSlopedCacheChunk)
		{
			if (!SavePending())
			{
				return false;
			}
			bStopped = Budget > 0.0 && FPlatformTime::Seconds() - Start > Budget;
		}
	}
	if (!Pending.IsEmpty() && !SavePending())
	{
		return false;
	}
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: mesh cache %s: %d meshes found, %d built and saved, %d left for the next run (%.0f s in)."),
		*Cache, Hits, Built, Left, FPlatformTime::Seconds() - Start);
	if (bStopped)
	{
		return true; // the map is not touched this run
	}
	// Every mesh the map will take must load now, before the caller deletes the old map: a package that exists but
	// won't load (cut short, from another engine) fails the run here with the old map still standing.
	int32 Unloadable = 0;
	for (const FString& Name : Seen)
	{
		if (!LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("%s/%s.%s"), *Cache, *Name, *Name)))
		{
			if (++Unloadable <= 10)
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: mesh cache: %s/%s won't load; delete it and run again."), *Cache, *Name);
			}
		}
	}
	if (Unloadable > 0)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: mesh cache: %d of %d meshes won't load; the map is untouched."), Unloadable, Seen.Num());
		return false;
	}
	return true;
}

// The sea bed's skin: the ground's own cells in a plan rectangle (metres) whose four corners all lie more than Under m
// below the datum, lifted Lift m, as one mesh in engine centimetres about the origin, its normals smooth and its UVs
// in metres on the world. It wears the bed's material over the ground's own; nothing collides with it. Null when no
// cell qualifies.
UStaticMesh* SeaBedMesh(UPackage* Package, const ftcore::MassingGround& Ground, double Side, double X0, double Y0, double X1, double Y1, double Under,
	double Lift, UMaterialInterface* Material, int32& Cells)
{
	Cells = 0;
	if (!Ground.grid || Ground.samplesX < 2 || Ground.samplesY < 2 || !(Ground.spacing > 0.0))
	{
		return nullptr;
	}
	const int32 Ix0 = FMath::Clamp(FMath::FloorToInt32((X0 - Ground.originX) / Ground.spacing), 0, static_cast<int32>(Ground.samplesX) - 2);
	const int32 Ix1 = FMath::Clamp(FMath::CeilToInt32((X1 - Ground.originX) / Ground.spacing), Ix0 + 1, static_cast<int32>(Ground.samplesX) - 1);
	const int32 Iy0 = FMath::Clamp(FMath::FloorToInt32((Y0 - Ground.originY) / Ground.spacing), 0, static_cast<int32>(Ground.samplesY) - 2);
	const int32 Iy1 = FMath::Clamp(FMath::CeilToInt32((Y1 - Ground.originY) / Ground.spacing), Iy0 + 1, static_cast<int32>(Ground.samplesY) - 1);
	const auto HeightAt = [&Ground](int32 Ix, int32 Iy) {
		return ftcore::massingHeightFromValue(Ground.grid[static_cast<size_t>(Iy) * Ground.samplesX + static_cast<size_t>(Ix)]);
	};
	FMeshDescription Desc;
	FStaticMeshAttributes Attributes(Desc);
	Attributes.Register();
	const FPolygonGroupID Group = Desc.CreatePolygonGroup();
	Attributes.GetPolygonGroupMaterialSlotNames()[Group] = kMassingSlot;
	TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
	TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
	TVertexInstanceAttributesRef<FVector2f> Uvs = Attributes.GetVertexInstanceUVs();
	const int32 Wide = Ix1 - Ix0 + 1, High = Iy1 - Iy0 + 1;
	TArray<FVertexID> Verts;
	Verts.Init(FVertexID(INDEX_NONE), Wide * High);
	const auto VertexAt = [&](int32 Ix, int32 Iy) {
		FVertexID& Slot = Verts[(Iy - Iy0) * Wide + (Ix - Ix0)];
		if (Slot == FVertexID(INDEX_NONE))
		{
			Slot = Desc.CreateVertex();
			const ftcore::MassingVec At = ftcore::massingEnginePoint(Side, Ground.originX + Ix * Ground.spacing, Ground.originY + Iy * Ground.spacing,
				HeightAt(Ix, Iy) + Lift);
			Positions[Slot] = FVector3f(Cm(At));
		}
		return Slot;
	};
	for (int32 Iy = Iy0; Iy < Iy1; ++Iy)
	{
		for (int32 Ix = Ix0; Ix < Ix1; ++Ix)
		{
			if (FMath::Max(FMath::Max(HeightAt(Ix, Iy), HeightAt(Ix + 1, Iy)), FMath::Max(HeightAt(Ix, Iy + 1), HeightAt(Ix + 1, Iy + 1))) > -Under)
			{
				continue;
			}
			// The plan's +y is the engine's -y: this order looks up there (wound as SlopedMesh winds a face).
			const int32 Corner[4][2] = {{Ix, Iy}, {Ix + 1, Iy}, {Ix + 1, Iy + 1}, {Ix, Iy + 1}};
			FVertexInstanceID Corners[4];
			for (int32 K = 0; K < 4; ++K)
			{
				const int32 Cx = Corner[K][0], Cy = Corner[K][1];
				const FVertexInstanceID Inst = Desc.CreateVertexInstance(VertexAt(Cx, Cy));
				// The ground's own slope there, by its neighbours.
				const double Dx = (HeightAt(FMath::Min(Cx + 1, static_cast<int32>(Ground.samplesX) - 1), Cy) - HeightAt(FMath::Max(Cx - 1, 0), Cy)) / (2.0 * Ground.spacing);
				const double Dy = (HeightAt(Cx, FMath::Min(Cy + 1, static_cast<int32>(Ground.samplesY) - 1)) - HeightAt(Cx, FMath::Max(Cy - 1, 0))) / (2.0 * Ground.spacing);
				Normals[Inst] = FVector3f(FVector(-Dx, Dy, 1.0).GetSafeNormal());
				Uvs[Inst] = FVector2f(static_cast<float>(Ground.originX + Cx * Ground.spacing), static_cast<float>(Ground.originY + Cy * Ground.spacing));
				Corners[K] = Inst;
			}
			Desc.CreatePolygon(Group, TArrayView<const FVertexInstanceID>(Corners, 4));
			++Cells;
		}
	}
	if (Cells == 0)
	{
		return nullptr;
	}
	UStaticMesh* Mesh = NewObject<UStaticMesh>(Package, TEXT("SM_SeaBed"), RF_Public);
	Mesh->GetStaticMaterials().Add(FStaticMaterial(Material, kMassingSlot, kMassingSlot));
	FStaticMeshSourceModel& Source = Mesh->AddSourceModel();
	Source.BuildSettings.bRecomputeNormals = false;
	Source.BuildSettings.bRecomputeTangents = true;
	Source.BuildSettings.bGenerateLightmapUVs = false;
	Mesh->CreateMeshDescription(0, MoveTemp(Desc));
	Mesh->CommitMeshDescription(0);
	// A new mesh keeps an empty section map through its build, and the card task then sees no sections: 0 Lumen
	// cards (FTLumenCardsReport -Fresh). One entry per material slot.
	for (int32 S = 0; S < Mesh->GetStaticMaterials().Num(); ++S)
	{
		Mesh->GetSectionInfoMap().Set(0, S, FMeshSectionInfo(S));
	}
	Mesh->Build(true);
	Mesh->PostEditChange();
	return Mesh;
}

ANavMeshBoundsVolume* NavBounds(UWorld* World, const FActorSpawnParameters& Spawn, const FVector& Centre, const FVector& Size)
{
	ANavMeshBoundsVolume* Bounds = World->SpawnActor<ANavMeshBoundsVolume>(Centre, FRotator::ZeroRotator, Spawn);
	// The builder fills the volume's brush model, so it needs one first (as the editor's volume factory does).
	Bounds->Brush = NewObject<UModel>(Bounds);
	Bounds->Brush->Initialize(nullptr, true);
	Bounds->Brush->Polys = NewObject<UPolys>(Bounds->Brush);
	Bounds->GetBrushComponent()->Brush = Bounds->Brush;
	UCubeBuilder* Box = NewObject<UCubeBuilder>();
	Box->X = Size.X;
	Box->Y = Size.Y;
	Box->Z = Size.Z;
	Box->Build(World, Bounds);
	Bounds->SetActorLabel(TEXT("NavMeshBounds"));
	return Bounds;
}

// The world's actors as a CSV, read back from the actors themselves, one row each, and how many rows. A mesh held in
// the map's own package is a sloped box's, so its row gives the vertices; the director's row gives its floors. Labels
// are read without creating one, so an unlabelled actor stays unlabelled and its row's label is empty.
FString ActorDump(UWorld* World, int32& Rows)
{
	FString Text = TEXT("# FTBuildMassingWorld -Dump: every actor of the saved map, in the engine frame; location in cm, rotation in degrees.\n"
						"# mesh_vertices_cm: a sloped box's own mesh, each vertex 'x y z' relative to the actor, ';' between them, in massingMesh's\n"
						"# order: 0-3 the bottom ring, 4-7 the top ring over them; 0 to 1 runs along the box's +u axis, whose heading here is minus the plan's rot.\n"
						"# district_floors_cm: the director's floors, D0 first, ';' between them.\n"
						"label,class,x_cm,y_cm,z_cm,pitch,yaw,roll,scale_x,scale_y,scale_z,hidden,mesh_vertices_cm,district_floors_cm\n");
	Rows = 0;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		const AActor* Actor = *It;
		FString Vertices;
		if (const AStaticMeshActor* Prop = Cast<AStaticMeshActor>(Actor))
		{
			const UStaticMesh* Mesh = Prop->GetStaticMeshComponent()->GetStaticMesh().Get();
			const FMeshDescription* Desc = Mesh && Mesh->GetPackage() == World->GetPackage() ? Mesh->GetMeshDescription(0) : nullptr;
			if (Desc)
			{
				const TVertexAttributesRef<const FVector3f> Positions = Desc->GetVertexPositions();
				for (const FVertexID Vertex : Desc->Vertices().GetElementIDs())
				{
					const FVector3f At = Positions[Vertex];
					Vertices += FString::Printf(TEXT("%s%.3f %.3f %.3f"), Vertices.IsEmpty() ? TEXT("") : TEXT(";"), At.X, At.Y, At.Z);
				}
			}
		}
		FString Floors;
		if (const AFTExploreDirector* Director = Cast<AFTExploreDirector>(Actor))
		{
			for (const float Floor : Director->DistrictFloors)
			{
				Floors += FString::Printf(TEXT("%s%.3f"), Floors.IsEmpty() ? TEXT("") : TEXT(";"), Floor);
			}
		}
		const FVector Location = Actor->GetActorLocation();
		const FRotator Rotation = Actor->GetActorRotation();
		const FVector Scale = Actor->GetActorScale3D();
		Text += FString::Printf(TEXT("%s,%s,%.3f,%.3f,%.3f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%d,%s,%s\n"), *Actor->GetActorLabel(false),
			*Actor->GetClass()->GetName(), Location.X, Location.Y, Location.Z, Rotation.Pitch, Rotation.Yaw, Rotation.Roll, Scale.X, Scale.Y, Scale.Z,
			Actor->IsHidden() ? 1 : 0, *Vertices, *Floors);
		++Rows;
	}
	return Text;
}

// What the reach check's path queries came back with, for its summary line.
struct FReachTally
{
	int32 Reached = 0, Full = 0, Partial = 0, NoPath = 0, OffMesh = 0, AtEntry = 0, LimitHit = 0, Projected = 0;
	// The goals whose forward search ran out of nodes, asked back from the goal (ftcore::reachBothWays). Kept
	// apart: the counts above, the reach line and each goal's own line stay the forward search's, byte for byte, so the
	// slot readers that match them read the same; the reverse prints on lines of its own (AskedLine, WalkFromEntry).
	int32 Asked = 0, BackReached = 0, BackUnreached = 0, BackUndecided = 0;
};

FString ReachLine(const TCHAR* What, const FReachTally& Tally, int32 Of)
{
	return FString::Printf(TEXT("%s %d of %d reached (%d full paths, %d at the entry; %d projected past %.2f m across or %.2f m vertical, %d partial, "
		"%d no path, %d off the navmesh; the node limit hit on %d)"), What, Tally.Reached, Of, Tally.Full, Tally.AtEntry, Tally.Projected,
		kNavGoalSlackAcross, kNavGoalSlackVertical, Tally.Partial, Tally.NoPath, Tally.OffMesh, Tally.LimitHit);
}

// The reverse's own summary, printed after the reach line.
FString AskedLine(const TCHAR* What, const FReachTally& Tally)
{
	return FString::Printf(TEXT("%s asked back from the goal on %d: %d reached, %d unreached, %d undecided"), What, Tally.Asked, Tally.BackReached,
		Tally.BackUnreached, Tally.BackUndecided);
}

// The navmesh's walkable area across, m2: every poly of every tile, fanned from its first corner. A control on the
// blocker check: a fill that spilled past its box would take street with it, and the inside count would not see it.
double NavAreaM2(const ARecastNavMesh& NavMesh, int32& OutPolys)
{
	double Area = 0.0;
	OutPolys = 0;
	TArray<FNavTileRef> TileRefs;
	NavMesh.GetAllNavMeshTiles(TileRefs);
	TArray<FNavPoly> Polys;
	TArray<FVector> Verts;
	for (const FNavTileRef& Ref : TileRefs)
	{
		Polys.Reset();
		if (!NavMesh.GetPolysInTile(Ref, Polys))
		{
			continue;
		}
		for (const FNavPoly& Poly : Polys)
		{
			Verts.Reset();
			if (!NavMesh.GetPolyVerts(Poly.Ref, Verts) || Verts.Num() < 3)
			{
				continue;
			}
			++OutPolys;
			double Twice = 0.0;
			for (int32 V = 1; V + 1 < Verts.Num(); ++V)
			{
				const FVector A = Verts[V] - Verts[0], B = Verts[V + 1] - Verts[0];
				Twice += FMath::Abs(A.X * B.Y - A.Y * B.X);
			}
			Area += 0.5 * Twice / 10000.0;
		}
	}
	return Area;
}

// The frontage blockers against the built navmesh: how many have walkable navmesh inside them (0 when they cut it, as
// they should). Each blocker's footprint, turned by its rot, is sampled on an inset 3 by 3 grid (0 and 0.6 of its half
// sizes each way); a point is projected with a reach of 5 cm across, from 0.3 m under the blocker's foot to 0.25 m under
// its top (the top, out of the lead's step, may carry a poly of its own, so it is left out), and a hit counts only when
// the poly met lies within 10 cm of the point across. A control runs beside it: the street off each blocker's long faces
// must keep its navmesh, and the total walkable area (NavAreaM2) is logged, so a fill that spills past its box shows.
// A blocker with no street point within reach (against water or a wall) is not counted as held; the first 8 are named.
// Logs the counts, the first few hit, and the navmesh's agent radius and cells against kNavKeepMargin; returns 1 on a
// hit, or when the margin is under the radius and the coarsest cell.
int32 CheckBlockerNav(UNavigationSystemV1& Nav, const ANavigationData& NavData, double Side, const std::vector<ftcore::MassingBox>& Blockers)
{
	int32 Inside = 0;
	FString First;
	// Where the hits stand, so one run explains itself: the projected height in the box (low: within 0.6 m of its foot;
	// high: within 0.8 m of its top; mid between) and the box's short side (under 1.5 m, 1.5 to 2.5 m, more).
	int32 ByHeight[3] = {0, 0, 0};
	int32 ByWidth[3] = {0, 0, 0};
	int32 AllByWidth[3] = {0, 0, 0};
	// The control: the street beside each blocker keeps its navmesh. Two points, one off each long face at mid-length,
	// kNavKeepMargin + 0.6 m out from the face (past the keep-clear and the agent's radius); a blocker holds when either
	// has navmesh within 10 cm across (one face often stands at the building's wall).
	int32 Beside = 0;
	FString NoStreet;
	int32 NoStreetN = 0;
	// Footprints, m2 (the boxes' own sides, turned): every blocker's, and the hit ones'. A fill that stays in its boxes
	// can take no more walkable area than the hit blockers' footprint.
	double FootAll = 0.0, FootHit = 0.0;
	auto OnNav = [&Nav, &NavData, Side](double X, double Y, double Lo, double Hi, double& OutZ)
	{
		const FVector At = Cm(ftcore::massingEnginePoint(Side, X, Y, 0.5 * (Lo + Hi)));
		FNavLocation On;
		if (Nav.ProjectPointToNavigation(At, On, FVector(5.0, 5.0, 50.0 * (Hi - Lo)), &NavData) && FVector::Dist2D(On.Location, At) <= 10.0)
		{
			OutZ = On.Location.Z / 100.0;
			return true;
		}
		return false;
	};
	for (const ftcore::MassingBox& Box : Blockers)
	{
		const double Lo = Box.z0 - 0.3, Hi = Box.z1 - 0.25;
		if (!(Hi > Lo))
		{
			continue;
		}
		const double Turn = Box.rot * UE_DOUBLE_PI / 180.0;
		const double C = FMath::Cos(Turn), S = FMath::Sin(Turn);
		bool bHit = false;
		double HitX = 0.0, HitY = 0.0, HitZ = 0.0;
		const double Short = FMath::Min(Box.sx, Box.sy);
		const int32 WidthBin = Short < 1.5 ? 0 : (Short < 2.5 ? 1 : 2);
		++AllByWidth[WidthBin];
		FootAll += Box.sx * Box.sy;
		for (int32 I = -1; I <= 1 && !bHit; ++I)
		{
			for (int32 J = -1; J <= 1 && !bHit; ++J)
			{
				const double U = 0.3 * I * Box.sx, V = 0.3 * J * Box.sy; // 0.6 of the half sizes
				const double X = Box.cx + U * C - V * S, Y = Box.cy + U * S + V * C;
				if (OnNav(X, Y, Lo, Hi, HitZ))
				{
					bHit = true;
					HitX = X;
					HitY = Y;
				}
			}
		}
		// The control's two points, off the two faces across the short side.
		const bool bShortIsY = Box.sy <= Box.sx;
		const double Out = 0.5 * Short + kNavKeepMargin + 0.6;
		bool bStreet = false;
		for (int32 K = -1; K <= 1 && !bStreet; K += 2)
		{
			const double U = bShortIsY ? 0.0 : K * Out, V = bShortIsY ? K * Out : 0.0;
			double Z = 0.0;
			bStreet = OnNav(Box.cx + U * C - V * S, Box.cy + U * S + V * C, Lo, Hi, Z);
		}
		if (bStreet)
		{
			++Beside;
		}
		else if (++NoStreetN <= 8)
		{
			NoStreet += FString::Printf(TEXT("%s%s"), NoStreet.IsEmpty() ? TEXT("") : TEXT(", "), *Utf8(Box.id));
		}
		if (!bHit)
		{
			continue;
		}
		++ByHeight[HitZ < Box.z0 + 0.6 ? 0 : (HitZ > Box.z1 - 0.8 ? 2 : 1)];
		++ByWidth[WidthBin];
		FootHit += Box.sx * Box.sy;
		if (++Inside <= 8)
		{
			First += FString::Printf(TEXT("%s%s at (%.1f, %.1f) z %.2f in %.2f-%.2f"), First.IsEmpty() ? TEXT("") : TEXT(", "), *Utf8(Box.id), HitX,
				HitY, HitZ, Box.z0, Box.z1);
		}
	}
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: blockers: hits by height in the box %d low, %d mid, %d high; by short side %d of %d "
		"under 1.5 m, %d of %d 1.5-2.5 m, %d of %d wider; footprint of the hit blockers %.0f m2 of all blockers' %.0f m2."), ByHeight[0],
		ByHeight[1], ByHeight[2], ByWidth[0], AllByWidth[0], ByWidth[1], AllByWidth[1], ByWidth[2], AllByWidth[2], FootHit, FootAll);
	const ARecastNavMesh* Recast = Cast<ARecastNavMesh>(&NavData);
	int32 PolyCount = 0;
	const double Area = Recast ? NavAreaM2(*Recast, PolyCount) : 0.0;
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: blockers: control: street navmesh beside %d of %d blockers (%.2f m off a face)%s%s; "
		"the navmesh's walkable area %.0f m2 in %d polys."), Beside, static_cast<int32>(Blockers.size()), kNavKeepMargin + 0.6,
		NoStreet.IsEmpty() ? TEXT("") : TEXT("; none beside "), *NoStreet, Area, PolyCount);
	const double Radius = Recast ? Recast->AgentRadius : 0.0;
	double Cell = 0.0;
	if (Recast)
	{
		for (uint8 R = 0; R < static_cast<uint8>(ENavigationDataResolution::MAX); ++R)
		{
			Cell = FMath::Max(Cell, static_cast<double>(Recast->GetCellSize(static_cast<ENavigationDataResolution>(R))));
		}
	}
	const bool bMarginHeld = Recast && kNavKeepMargin * 100.0 >= Radius + Cell - 0.5;
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: blockers: walkable navmesh inside a blocker %d of %d%s%s; the keep-clear margin %.0f cm, "
		"the navmesh's agent radius %.0f cm and coarsest cell %.0f cm (%s)."), Inside, static_cast<int32>(Blockers.size()),
		First.IsEmpty() ? TEXT("") : TEXT(": "), *First, kNavKeepMargin * 100.0, Radius, Cell, bMarginHeld ? TEXT("held") : TEXT("short"));
	if (Inside > 0 || !bMarginHeld)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: blockers: %s."),
			Inside > 0 ? TEXT("walkable navmesh stands inside a frontage blocker") : TEXT("the keep-clear margin is under the navmesh's radius and cell"));
		return 1;
	}
	return 0;
}

// -Load -BlockerNav: the saved map's frontage blockers (the BlockerTag instanced components) as plan boxes, for
// CheckBlockerNav on a navmesh rebuilt in memory; with bFill, each component is first set to rasterize as filled columns.
std::vector<ftcore::MassingBox> SavedBlockers(UWorld& World, double Side, bool bFill, int32& OutComponents)
{
	std::vector<ftcore::MassingBox> Boxes;
	OutComponents = 0;
	for (TActorIterator<AActor> It(&World); It; ++It)
	{
		TInlineComponentArray<UInstancedStaticMeshComponent*> Comps(*It);
		for (UInstancedStaticMeshComponent* Comp : Comps)
		{
			if (!Comp || !Comp->ComponentHasTag(FTCells::BlockerTag()) || !Comp->GetStaticMesh())
			{
				continue;
			}
			++OutComponents;
			if (bFill)
			{
				Comp->bRasterizeAsFilledConvexVolume = true;
			}
			const FBox Local = Comp->GetStaticMesh()->GetBoundingBox();
			for (int32 I = 0; I < Comp->GetInstanceCount(); ++I)
			{
				FTransform T;
				if (!Comp->GetInstanceTransform(I, T, true))
				{
					continue;
				}
				const FVector Mid = T.TransformPosition(Local.GetCenter()) / 100.0;
				const FVector Size = Local.GetSize() * T.GetScale3D().GetAbs() / 100.0;
				ftcore::MassingBox Box;
				Box.id = TCHAR_TO_UTF8(*FString::Printf(TEXT("%s#%d"), *Comp->GetName(), I));
				Box.cx = Mid.X + Side * 0.5;
				Box.cy = Side * 0.5 - Mid.Y;
				Box.sx = Size.X;
				Box.sy = Size.Y;
				Box.rot = -T.Rotator().Yaw;
				Box.z0 = Mid.Z - 0.5 * Size.Z;
				Box.z1 = Mid.Z + 0.5 * Size.Z;
				Boxes.push_back(Box);
			}
		}
	}
	return Boxes;
}

// The navmesh's agent as the build uses it: its config's name, radius and height (from the navigation
// system's supported agent, or the engine's fallback 35 by 144 when none is set, RecastNavMesh.cpp's SetConfig), and the
// navmesh's own radius, height and default-resolution step and cell height. The engine's own build line prints the radius
// only. Where says which branch.
void LogNavAgent(const ANavigationData* NavData, const TCHAR* Where)
{
	const ARecastNavMesh* Recast = Cast<ARecastNavMesh>(NavData);
	if (!Recast)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: %s: the navigation data isn't a navmesh, so no agent is printed."), Where);
		return;
	}
	const FNavDataConfig& Config = Recast->GetConfig();
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: %s: navmesh agent %s: radius %.0f cm, height %.0f cm (the config's %.0f by %.0f), "
		"step %.0f cm, cell height %.0f cm."), Where, *Config.Name.ToString(), Recast->AgentRadius, Recast->AgentHeight, Config.AgentRadius,
		Config.AgentHeight, Recast->GetAgentMaxStepHeight(ENavigationDataResolution::Default), Recast->GetCellHeight(ENavigationDataResolution::Default));
	// The tiles and cells (item 4 of the look compile): the tile's size and each resolution's cell
	// size and height, the engine's own values (RecastNavMesh.h :691, :1107, :1113). A print; it judges nothing.
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: %s: navmesh tiles: tile size %.0f cm; cell size low %.0f, default %.0f, high %.0f cm; "
		"cell height low %.0f, default %.0f, high %.0f cm."), Where, Recast->TileSizeUU, Recast->GetCellSize(ENavigationDataResolution::Low),
		Recast->GetCellSize(ENavigationDataResolution::Default), Recast->GetCellSize(ENavigationDataResolution::High),
		Recast->GetCellHeight(ENavigationDataResolution::Low), Recast->GetCellHeight(ENavigationDataResolution::Default),
		Recast->GetCellHeight(ENavigationDataResolution::High));
	// The ledge filter's mode (the filter mode print): Recast filters a ledge by the walkable climb, None
	// skips it, UseStepHeightFromAgentMaxSlope takes the step from the agent's max slope (RecastNavMesh.h :77 to :82).
	// The plate's candidate (i) sets it with an -ini: override, so a build says which mode it ran in.
	const TCHAR* Mode = TEXT("unknown");
	switch (Recast->LedgeSlopeFilterMode)
	{
	case ENavigationLedgeSlopeFilterMode::Recast: Mode = TEXT("Recast"); break;
	case ENavigationLedgeSlopeFilterMode::None: Mode = TEXT("None"); break;
	case ENavigationLedgeSlopeFilterMode::UseStepHeightFromAgentMaxSlope: Mode = TEXT("UseStepHeightFromAgentMaxSlope"); break;
	}
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: %s: navmesh ledge filter %s (max slope %.1f deg)."), Where, Mode,
		Recast->AgentMaxSlope);
}

// The built navmesh's off-mesh links, every tile's own (by tile reference): each tile header's
// offMeshConCount, read by ARecastNavMesh::GetNavLinksInTile (RecastNavMesh.cpp :1708), which takes a tile INDEX only.
// The tiles are walked as NavAreaM2 walks them, every reference GetAllNavMeshTiles gives (RecastNavMesh.cpp :1633: each
// of getMaxTiles() slots whose tile has a reference); a reference's index comes from its first ground poly
// (GetPolysInTile by reference, :1669, then GetPolyTileIndex, RecastNavMesh.h :1393). A tile with no ground poly has no
// index that way, and a link can only start on a ground poly of its own tile; to show the walk is complete, every slot
// index to GetNavMeshTilesCount() (getMaxTiles(), PImplRecastNavMesh.h :77, the same bound) is counted too, and both
// counts print. The count does not split one-way links from both-way ones, so the reach takes any link as one that may
// run one way. The larger of the two counts is returned. -1: not a Recast navmesh, nothing known.
int32 OffMeshLinkCount(const ANavigationData& NavData)
{
	const ARecastNavMesh* Recast = Cast<const ARecastNavMesh>(&NavData);
	if (!Recast)
	{
		return -1;
	}
	TArray<FNavTileRef> TileRefs;
	Recast->GetAllNavMeshTiles(TileRefs);
	TArray<FNavPoly> Polys;
	TArray<FNavPoly> Links;
	int32 ByRef = 0;
	int32 NoGround = 0;
	for (const FNavTileRef& Ref : TileRefs)
	{
		Polys.Reset();
		uint32 PolyIndex = 0;
		uint32 TileIndex = 0;
		if (!Recast->GetPolysInTile(Ref, Polys) || Polys.IsEmpty() || !Recast->GetPolyTileIndex(Polys[0].Ref, PolyIndex, TileIndex))
		{
			++NoGround;
			continue;
		}
		Links.Reset();
		if (Recast->GetNavLinksInTile(static_cast<int32>(TileIndex), Links, false))
		{
			ByRef += Links.Num();
		}
	}
	int32 BySlot = 0;
	for (int32 T = 0; T < Recast->GetNavMeshTilesCount(); ++T)
	{
		Links.Reset();
		if (Recast->GetNavLinksInTile(T, Links, false))
		{
			BySlot += Links.Num();
		}
	}
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: off-mesh links by tile reference: %d over %d tiles (%d with no ground poly, "
		"so no index); by slot, all %d slots: %d."), ByRef, TileRefs.Num(), NoGround, Recast->GetNavMeshTilesCount(), BySlot);
	return FMath::Max(ByRef, BySlot);
}

// Whether a full path runs from the entry (From, on NavData) to a plan point (m), logged either way with the query's own
// answer: a full path, a partial one or none, and whether its search ran out of nodes. Filter carries the budget.
// When that search ran out of nodes short of the goal, a second search runs from the goal's own projected
// point back to the entry with the same filter, and ftcore::reachBothWays reads the two; bOneWayLinks (any off-mesh
// link on the mesh) makes every reverse answer undecided. The goal's own line and the reach line keep the forward
// search's words; the reverse prints a line of its own after the goal's, and its tally.
bool WalkFromEntry(UNavigationSystemV1& Nav, const ANavigationData& NavData, const FSharedConstNavQueryFilter& Filter, const FNavLocation& From,
	double Side, const FString& What, double X, double Y, double Z, FReachTally& Tally, bool bOneWayLinks, const FString& StartNote = FString())
{
	FNavLocation To;
	const bool bOnMesh = Nav.ProjectPointToNavigation(Cm(ftcore::massingEnginePoint(Side, X, Y, Z)), To, kNavProjectExtent, &NavData);
	// Engine cm back to the plan's metres, for the log; and where the goal met the navmesh, and how far off.
	const auto PlanOf = [Side](const FVector& At) { return FVector(At.X / 100.0 + Side * 0.5, Side * 0.5 - At.Y / 100.0, At.Z / 100.0); };
	const FVector Met = bOnMesh ? PlanOf(To.Location) : FVector::ZeroVector;
	const double Across = bOnMesh ? FVector2D::Distance(FVector2D(Met.X, Met.Y), FVector2D(X, Y)) : 0.0;
	const double Vertical = bOnMesh ? Met.Z - Z : 0.0;
	const bool bProjected = bOnMesh && (Across > kNavGoalSlackAcross || FMath::Abs(Vertical) > kNavGoalSlackVertical);
	const FString Where = bOnMesh ? FString::Printf(TEXT("projected to (%.1f, %.1f, %+.1f), %.2f m across, %+.2f m vertical"), Met.X, Met.Y,
		Met.Z, Across, Vertical) : FString();
	// A point on the entry's own spot: the engine answers with a one-point path, which is not a valid one.
	const bool bAtEntry = bOnMesh && FVector::Dist(From.Location, To.Location) < 100.0;
	FPathFindingResult Route;
	if (bOnMesh && !bAtEntry)
	{
		Route = Nav.FindPathSync(FPathFindingQuery(static_cast<const UObject*>(nullptr), NavData, From.Location, To.Location, Filter),
			EPathFindingMode::Regular);
	}
	const bool bPath = Route.IsSuccessful() && Route.Path.IsValid() && Route.Path->IsValid();
	const bool bFull = bPath && !Route.Path->IsPartial();
	const bool bLimit = Route.Path.IsValid() && Route.Path->DidSearchReachedLimit();
	// The reverse: the goal's projected point back to the entry's, asked only of a spent forward search on a
	// counted goal. A projected-past-slack goal is never asked: it is not counted either way.
	const ftcore::ReachQuery Forward{bFull ? ftcore::ReachWay::Full : bPath ? ftcore::ReachWay::Partial : ftcore::ReachWay::None, bLimit};
	const bool bAsk = bOnMesh && !bAtEntry && !bProjected && ftcore::reachWantsReverse(Forward);
	ftcore::ReachQuery Reverse;
	FString BackLine;
	if (bAsk)
	{
		const FPathFindingResult Back = Nav.FindPathSync(FPathFindingQuery(static_cast<const UObject*>(nullptr), NavData, To.Location, From.Location,
			Filter), EPathFindingMode::Regular);
		const bool bBackPath = Back.IsSuccessful() && Back.Path.IsValid() && Back.Path->IsValid();
		const bool bBackFull = bBackPath && !Back.Path->IsPartial();
		Reverse.way = bBackFull ? ftcore::ReachWay::Full : bBackPath ? ftcore::ReachWay::Partial : ftcore::ReachWay::None;
		Reverse.limitHit = Back.Path.IsValid() && Back.Path->DidSearchReachedLimit();
	}
	const ftcore::ReachDecision Decision = ftcore::reachBothWays(Forward, bAsk, Reverse, bOneWayLinks);
	if (bAsk)
	{
		Tally.Asked += 1;
		Tally.BackReached += Decision == ftcore::ReachDecision::Reached ? 1 : 0;
		Tally.BackUnreached += Decision == ftcore::ReachDecision::Unreached ? 1 : 0;
		Tally.BackUndecided += Decision == ftcore::ReachDecision::Undecided ? 1 : 0;
		// Its own prefix ("asked back: "), never "goal ": the slot readers key a goal's line by "FTBuildMassingWorld: goal <id>".
		BackLine = FString::Printf(TEXT("FTBuildMassingWorld: asked back: %s (%.0f, %.0f, %+.0f): from the goal to the entry: query %s, node limit %s%s; both ways: %s."),
			*What, X, Y, Z, Reverse.way == ftcore::ReachWay::Full ? TEXT("full") : Reverse.way == ftcore::ReachWay::Partial ? TEXT("partial") : TEXT("none"),
			Reverse.limitHit ? TEXT("hit") : TEXT("not hit"), bOneWayLinks ? TEXT(" (the mesh has off-mesh links: not read)") : TEXT(""),
			UTF8_TO_TCHAR(ftcore::reachDecisionName(Decision)));
	}
	// Reached stays the forward search's (the reach line's identity: reached = full paths + at the entry); the reverse's
	// decision is its own line and its own tally.
	const bool bReached = !bProjected && (bAtEntry || bFull);
	Tally.Projected += bProjected ? 1 : 0;
	Tally.Reached += bReached ? 1 : 0;
	Tally.AtEntry += !bProjected && bAtEntry ? 1 : 0;
	Tally.Full += !bProjected && bFull ? 1 : 0;
	Tally.Partial += !bProjected && bPath && !bFull ? 1 : 0;
	Tally.NoPath += !bProjected && bOnMesh && !bAtEntry && !bPath ? 1 : 0;
	Tally.OffMesh += bOnMesh ? 0 : 1;
	Tally.LimitHit += bLimit ? 1 : 0;
	const FString Query = !bOnMesh || bAtEntry
		? FString(TEXT("no query"))
		: FString::Printf(TEXT("query %s, node limit %s"), bFull ? TEXT("full") : bPath ? TEXT("partial") : TEXT("none"), bLimit ? TEXT("hit") : TEXT("not hit"));
	const FString QueryFrom = Query + StartNote;
	if (bProjected)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: %s (%.0f, %.0f, %+.0f): %s, past %.2f m across or %.2f m vertical; not counted as "
			"reached; %s."), *What, X, Y, Z, *Where, kNavGoalSlackAcross, kNavGoalSlackVertical, *QueryFrom);
	}
	else if (bReached)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: %s (%.0f, %.0f, %+.0f): reached, %.0f m of path; %s; %s."), *What, X, Y, Z,
			bAtEntry ? 0.0 : Route.Path->GetLength() / 100.0, *Where, *QueryFrom);
	}
	else if (!bOnMesh)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: %s (%.0f, %.0f, %+.0f): not on the navmesh; %s."), *What, X, Y, Z, *QueryFrom);
	}
	else
	{
		// Where the point met the navmesh (Met, above), and where the nearest path from the entry stops short of it.
		FString Stop = TEXT("no path at all");
		if (bPath && Route.Path->GetPathPoints().Num() > 0)
		{
			const FVector Last = Route.Path->GetPathPoints().Last().Location;
			const FVector End = PlanOf(Last);
			Stop = FString::Printf(TEXT("the path stops at (%.1f, %.1f, %+.1f), %.1f m short"), End.X, End.Y, End.Z, FVector::Dist(Last, To.Location) / 100.0);
		}
		UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: %s (%.0f, %.0f, %+.0f): no full path from the entry; on the navmesh at "
			"(%.1f, %.1f, %+.1f); %s; %s."), *What, X, Y, Z, Met.X, Met.Y, Met.Z, *Stop, *QueryFrom);
	}
	if (bAsk)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("%s"), *BackLine);
	}
	return bReached;
}

// A goal's walk: from the map's entry (From), or from the goal's own start where its row names one. The start must stand
// on the navmesh (ftcore::goalStartOnMesh, the goal slack); then the same full-path query runs from it, and the goal's
// line ends with the start it used. A start off the navmesh is not walked: the goal's line says so and it is counted
// as no path. A goal without a start prints as before, byte for byte.
FORCENOINLINE void WalkGoal(UNavigationSystemV1& Nav, const ANavigationData& NavData, const FSharedConstNavQueryFilter& Filter, const FNavLocation& From,
	double Side, const FGoal& Goal, FReachTally& Tally, bool bOneWayLinks)
{
	const FString What = TEXT("goal ") + Goal.Id;
	if (!Goal.bStart)
	{
		WalkFromEntry(Nav, NavData, Filter, From, Side, What, Goal.X, Goal.Y, Goal.Z, Tally, bOneWayLinks);
		return;
	}
	FNavLocation Start;
	const bool bOnMesh = Nav.ProjectPointToNavigation(Cm(ftcore::massingEnginePoint(Side, Goal.StartX, Goal.StartY, Goal.StartZ)), Start, kNavProjectExtent,
		&NavData);
	const ftcore::MassingVec Met = bOnMesh ? ftcore::massingPlanPoint(Side, Start.Location.X / 100.0, Start.Location.Y / 100.0, Start.Location.Z / 100.0)
		: ftcore::MassingVec{};
	if (bOnMesh && ftcore::goalStartOnMesh(Goal.StartX, Goal.StartY, Goal.StartZ, Met.x, Met.y, Met.z, kNavGoalSlackAcross, kNavGoalSlackVertical))
	{
		WalkFromEntry(Nav, NavData, Filter, Start, Side, What, Goal.X, Goal.Y, Goal.Z, Tally, bOneWayLinks,
			FString::Printf(TEXT("; walked from its own start (%.1f, %.1f, %+.1f), not the map's entry"), Goal.StartX, Goal.StartY, Goal.StartZ));
		return;
	}
	Tally.NoPath += 1;
	const FString Off = bOnMesh ? FString::Printf(TEXT("it projects to (%.1f, %.1f, %+.1f), past %.2f m across or %.2f m vertical"), Met.x, Met.y, Met.z,
		kNavGoalSlackAcross, kNavGoalSlackVertical) : FString(TEXT("no navmesh under it"));
	UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: %s (%.0f, %.0f, %+.0f): its own start (%.1f, %.1f, %+.1f) is not on the navmesh (%s); "
		"not walked, counted as no path."), *What, Goal.X, Goal.Y, Goal.Z, Goal.StartX, Goal.StartY, Goal.StartZ, *Off);
}

// -NavDump=x0,y0,x1,y1[,z0,z1] (plan m; ftcore/NavDump.h): a read-only print of the built navmesh's polys with a corner in
// the box, for reading a break in a walk. At most ftcore::kNavDumpMaxPolys are printed, each with its corners turned back
// into plan metres, its area across, and whether a full path runs to its centre from the entry (From; null when the entry
// is not on the navmesh). It judges nothing and fails nothing. Runs once per build, after the navmesh is built.
void LogNavDump(UNavigationSystemV1& Nav, const ARecastNavMesh& NavMesh, const FSharedConstNavQueryFilter& Filter, const FNavLocation* From,
	double Side, const ftcore::NavDumpBox& Box)
{
	const auto Plan = [Side](const FVector& At) { return ftcore::massingPlanPoint(Side, At.X / 100.0, At.Y / 100.0, At.Z / 100.0); };
	const ftcore::NavDumpEngineBounds Eng = ftcore::navDumpEngineBounds(Side, Box);
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -NavDump: box x %.2f to %.2f, y %.2f to %.2f, %s (engine x %.2f to %.2f, y %.2f to %.2f m)."),
		Box.x0, Box.x1, Box.y0, Box.y1,
		Box.hasZ ? *FString::Printf(TEXT("z %.2f to %.2f"), Box.z0, Box.z1) : TEXT("any height"), Eng.lo.x, Eng.hi.x, Eng.lo.y, Eng.hi.y);
	TArray<FNavTileRef> TileRefs;
	NavMesh.GetAllNavMeshTiles(TileRefs);
	TArray<FNavPoly> Polys;
	TArray<FVector> Verts;
	int32 Found = 0, Printed = 0, Joined = 0, NotJoined = 0;
	for (const FNavTileRef& Ref : TileRefs)
	{
		Polys.Reset();
		if (!NavMesh.GetPolysInTile(Ref, Polys))
		{
			continue;
		}
		for (const FNavPoly& Poly : Polys)
		{
			Verts.Reset();
			if (!NavMesh.GetPolyVerts(Poly.Ref, Verts) || Verts.Num() < 3)
			{
				continue;
			}
			bool bIn = false;
			for (const FVector& V : Verts)
			{
				const ftcore::MassingVec P = Plan(V);
				bIn = bIn || ftcore::navDumpHolds(Box, P.x, P.y, P.z);
			}
			if (!bIn)
			{
				continue;
			}
			++Found;
			if (Printed >= static_cast<int32>(ftcore::kNavDumpMaxPolys))
			{
				continue;
			}
			++Printed;
			double Twice = 0.0;
			FString Corners;
			for (int32 V = 0; V < Verts.Num(); ++V)
			{
				if (V >= 1 && V + 1 < Verts.Num())
				{
					const FVector A = Verts[V] - Verts[0], B = Verts[V + 1] - Verts[0];
					Twice += FMath::Abs(A.X * B.Y - A.Y * B.X);
				}
				const ftcore::MassingVec P = Plan(Verts[V]);
				Corners += FString::Printf(TEXT("%s(%.2f, %.2f, %+.2f)"), V ? TEXT(" ") : TEXT(""), P.x, P.y, P.z);
			}
			FString Reach = TEXT("no entry on the navmesh, so no query");
			if (From)
			{
				if (FVector::Dist(From->Location, Poly.Center) < 100.0)
				{
					Reach = TEXT("joined (at the entry)");
					++Joined;
				}
				else
				{
					const FPathFindingResult Route = Nav.FindPathSync(
						FPathFindingQuery(static_cast<const UObject*>(nullptr), NavMesh, From->Location, Poly.Center, Filter), EPathFindingMode::Regular);
					const bool bPath = Route.IsSuccessful() && Route.Path.IsValid() && Route.Path->IsValid();
					const bool bFull = bPath && !Route.Path->IsPartial();
					const bool bLimit = Route.Path.IsValid() && Route.Path->DidSearchReachedLimit();
					Reach = FString::Printf(TEXT("%s from the entry, node limit %s"),
						bFull ? TEXT("joined by a full path") : bPath ? TEXT("NOT joined (partial path)") : TEXT("NOT joined (no path)"), bLimit ? TEXT("hit") : TEXT("not hit"));
					Joined += bFull ? 1 : 0;
					NotJoined += bFull ? 0 : 1;
				}
			}
			const ftcore::MassingVec C = Plan(Poly.Center);
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -NavDump: poly %d: centre (%.2f, %.2f, %+.2f), %d corners, %.2f m2; %s; corners %s."),
				Printed, C.x, C.y, C.z, Verts.Num(), 0.5 * Twice / 10000.0, *Reach, *Corners);
		}
	}
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -NavDump: %d polys with a corner in the box, %d printed%s; of those printed, %d joined to the entry by a full path, %d not%s."),
		Found, Printed, Found > Printed ? *FString::Printf(TEXT(" and %d more"), Found - Printed) : TEXT(""), Joined, NotJoined,
		From ? TEXT("") : TEXT(" (the entry is not on the navmesh)"));
}

// The reach check's filter: the navmesh's own, with the reach check's search budget (Nodes: -ReachNodes, 32768 when not
// given; at most the engine's 65535, ftcore::parseReachSearchNodes).
FSharedConstNavQueryFilter ReachFilter(const ANavigationData& NavData, uint32 Nodes)
{
	FSharedNavQueryFilter Filter = NavData.GetDefaultQueryFilter()->GetCopy();
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: reach check: the path search budget is %u nodes (the navmesh's own %u)."),
		Nodes, NavData.GetDefaultQueryFilter()->GetMaxSearchNodes());
	Filter->SetMaxSearchNodes(Nodes);
	return Filter;
}

// -Tour: the stops the director's tour walks after its districts (ftcore::importTourStops).
bool LoadTour(const FString& File, std::vector<ftcore::TourStop>& Stops)
{
	TArray<uint8> Bytes;
	if (!LoadBytes(File, Bytes))
	{
		return false;
	}
	std::string Error;
	if (!ftcore::importTourStops(View(Bytes), Stops, &Error))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: %s"), *File, *Utf8(Error));
		return false;
	}
	return true;
}

// -Coverage: the points that declare the navmesh's islands (ftcore::importCoveragePoints).
bool LoadCoverage(const FString& File, std::vector<ftcore::CoveragePoint>& Points)
{
	TArray<uint8> Bytes;
	if (!LoadBytes(File, Bytes))
	{
		return false;
	}
	std::string Error;
	if (!ftcore::importCoveragePoints(View(Bytes), Points, &Error))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: %s"), *File, *Utf8(Error));
		return false;
	}
	return true;
}

// -Coverage: the navmesh's islands against the coverage points. The islands are its ground polys (each tile's, with
// their corners in the plan frame), joined where a poly's neighbours list another, or an off-mesh link whose own
// neighbours do (ftcore::navIslands). The home island holds the poly the entry (HomeAt, engine cm; the
// lead's own start, no longer district 0's spawn) projects to; an
// island over ftcore::kNavIslandBig mÂ² besides it must hold a pocket point, and each on-point must project into it
// (ftcore::classifyNavIslands). With a sea (bSea: SeaLevel in m, SeaFrom saying where it came from), the polys under it
// are left out first (ftcore::navPolysAboveSea): the sea plane has no collision, so the ground under it gets navmesh too.
// A point on a poly left out is off the navmesh. An island over the size on a built box's roof or inside built boxes
// (Solids: the boxes and walls tables' rows; ftcore::navIslandsInBoxes) is no fault of the coverage, which leaves out
// interiors and roofs no stair row reaches: it is counted apart, with a line for each of the largest. Logs a summary
// line, then a line per undeclared island and per on-point off the entry's island or the navmesh; returns how many of
// those there are. Then, judging nothing, a line for each probe (every goal walked and every district spawn,
// FCoverageProbe) with the island its point projects to, so a goal or a spawn on an island of its own shows by id.
// Allocates: build time only.
struct FCoverageProbe
{
	FString Name;  // "goal <id>" or "district <n>'s spawn"
	FVector PlanAt; // plan frame, m
};
int32 CheckCoverage(const UNavigationSystemV1& Nav, const ARecastNavMesh& NavMesh, double Side, const FVector& HomeAt,
	const std::vector<ftcore::CoveragePoint>& Points, const TArray<FCoverageProbe>& Probes, const std::vector<ftcore::MassingBox>& Solids, bool bSea,
	double SeaLevel, const TCHAR* SeaFrom)
{
	const auto PlanOf = [Side](const FVector& At) { return ftcore::MassingVec{At.X / 100.0 + Side * 0.5, Side * 0.5 - At.Y / 100.0, At.Z / 100.0}; };
	FFTNavIslands Islands;
	FTGatherNavIslands(NavMesh, PlanOf, bSea ? SeaLevel : ftcore::kNoSea, Islands);
	const std::vector<ftcore::MassingVec>& Corners = Islands.Corners;
	const std::vector<ftcore::NavPolyRef>& Polys = Islands.Polys;
	const TMap<NavNodeRef, uint32>& IndexOf = Islands.IndexOf;
	const ftcore::SeaLeftOut& UnderSea = Islands.UnderSea;
	const ftcore::NavIslandSet& Set = Islands.Set;

	const auto PolyAt = [&Nav, &NavMesh, &IndexOf](const FVector& At) -> std::int64_t {
		FNavLocation On;
		if (!Nav.ProjectPointToNavigation(At, On, kNavProjectExtent, &NavMesh))
		{
			return -1;
		}
		const uint32* I = IndexOf.Find(On.NodeRef);
		return I ? static_cast<std::int64_t>(*I) : -1;
	};
	const std::int64_t HomePoly = PolyAt(HomeAt);
	std::vector<std::int64_t> PointPolys;
	PointPolys.reserve(Points.size());
	for (const ftcore::CoveragePoint& Point : Points)
	{
		PointPolys.push_back(PolyAt(Cm(ftcore::massingEnginePoint(Side, Point.x, Point.y, Point.z))));
	}
	std::vector<ftcore::NavIslandInBoxes> InBoxes;
	ftcore::navIslandsInBoxes(Corners, Polys, Set, Solids, InBoxes);
	ftcore::CoverageSummary Sum;
	ftcore::classifyNavIslands(Set, HomePoly, Points, PointPolys, ftcore::kNavIslandBig, Sum, &InBoxes);

	const int32 Fails = static_cast<int32>(Sum.bigUndeclared + Sum.onMissed.size());
	const FString Home = Sum.home < 0
		? FString(TEXT("none (the entry is off the navmesh)"))
		: FString::Printf(TEXT("#%d, %.0f m2 (%.1f%% of it), x %.1f to %.1f, y %.1f to %.1f"), static_cast<int32>(Sum.home) + 1, Sum.homeArea,
			  Sum.homePercent, Set.islands[static_cast<size_t>(Sum.home)].xMin, Set.islands[static_cast<size_t>(Sum.home)].xMax,
			  Set.islands[static_cast<size_t>(Sum.home)].yMin, Set.islands[static_cast<size_t>(Sum.home)].yMax);
	const FString SeaPart = bSea
		? FString::Printf(TEXT(" (under the sea at %.2f m, from %s: %d polys, %.0f m2, left out)"), SeaLevel, SeaFrom,
			  static_cast<int32>(UnderSea.polys), UnderSea.area)
		: FString();
	const FString Line = FString::Printf(TEXT("FTBuildMassingWorld: coverage: %d navmesh polys in %d tiles%s, %d islands, %.0f m2 walkable; the "
		"entry's island %s; %d islands over %.0f m2 besides it: %d declared by a pocket, %d in built boxes (left out: %d roofs, %.0f m2, and %d "
		"interiors, %.0f m2), %d undeclared (%d of them roofs a walk surface meets); on-points on the entry's island %d of %d; pockets %d (%d "
		"in an island over the size, %d off the navmesh)."), Islands.Gathered, Islands.Tiles, *SeaPart,
		static_cast<int32>(Set.islands.size()), Set.area, *Home, static_cast<int32>(Sum.big), ftcore::kNavIslandBig,
		static_cast<int32>(Sum.bigDeclared), static_cast<int32>(Sum.inBoxes.size()), static_cast<int32>(Sum.bigRoof), Sum.roofArea,
		static_cast<int32>(Sum.bigInterior), Sum.interiorArea, static_cast<int32>(Sum.bigUndeclared), static_cast<int32>(Sum.roofsMet),
		static_cast<int32>(Sum.onHome), static_cast<int32>(Sum.onPoints), static_cast<int32>(Sum.pockets), static_cast<int32>(Sum.pocketsMarking),
		static_cast<int32>(Sum.pocketsOffMesh));
	if (Fails == 0)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("%s"), *Line);
	}
	else
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("%s"), *Line);
	}
	// The largest islands in built boxes, for a look at what was left out.
	for (size_t I = 0; I < Sum.inBoxes.size() && I < kCoverageInBoxLines; ++I)
	{
		const size_t K = Sum.inBoxes[I];
		const ftcore::NavIsland& Island = Set.islands[K];
		const std::int64_t Box = InBoxes[K].box;
		const FString BoxId = Box >= 0 && static_cast<size_t>(Box) < Solids.size() ? Utf8(Solids[static_cast<size_t>(Box)].id) : FString(TEXT("?"));
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: coverage: left out, the %s of %s and the boxes beside it: island #%d, %.0f m2, "
			"centroid (%.1f, %.1f), x %.1f to %.1f, y %.1f to %.1f, z %.1f to %.1f m, %d polys."),
			InBoxes[K].part == ftcore::NavBoxPart::Roof ? TEXT("roof") : TEXT("inside"), *BoxId, static_cast<int32>(K) + 1, Island.area, Island.cx,
			Island.cy, Island.xMin, Island.xMax, Island.yMin, Island.yMax, Island.zMin, Island.zMax, static_cast<int32>(Island.polys));
	}
	for (const size_t K : Sum.undeclared)
	{
		const ftcore::NavIsland& Island = Set.islands[K];
		const bool bMet = K < InBoxes.size() && InBoxes[K].met;
		UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: coverage: undeclared island #%d: %.0f m2, centroid (%.1f, %.1f), x %.1f to %.1f, "
			"y %.1f to %.1f, z %.1f to %.1f m, %d polys%s."), static_cast<int32>(K) + 1, Island.area, Island.cx, Island.cy, Island.xMin, Island.xMax,
			Island.yMin, Island.yMax, Island.zMin, Island.zMax, static_cast<int32>(Island.polys), bMet ? TEXT("; a roof a walk surface meets") : TEXT(""));
	}
	for (const size_t I : Sum.onMissed)
	{
		const ftcore::CoveragePoint& Point = Points[I];
		const std::int64_t Poly = PointPolys[I];
		const FString Where = Poly < 0
			? FString(TEXT("off the navmesh"))
			: FString::Printf(TEXT("on island #%d, not the entry's"), static_cast<int32>(Set.islandOf[static_cast<size_t>(Poly)]) + 1);
		UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: coverage: on-point %s (%.1f, %.1f, %+.1f) is %s."), *Utf8(Point.id), Point.x, Point.y,
			Point.z, *Where);
	}
	// Each goal's and spawn's island, judging nothing.
	int32 ProbesHome = 0;
	for (const FCoverageProbe& Probe : Probes)
	{
		const std::int64_t Poly = PolyAt(Cm(ftcore::massingEnginePoint(Side, Probe.PlanAt.X, Probe.PlanAt.Y, Probe.PlanAt.Z)));
		FString Where = TEXT("off the navmesh");
		if (Poly >= 0)
		{
			const size_t K = Set.islandOf[static_cast<size_t>(Poly)];
			const bool bHome = Sum.home >= 0 && K == static_cast<size_t>(Sum.home);
			ProbesHome += bHome ? 1 : 0;
			Where = FString::Printf(TEXT("island #%d, %.0f m2%s"), static_cast<int32>(K) + 1, Set.islands[K].area, bHome ? TEXT(", the entry's") : TEXT(""));
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: coverage: %s (%.1f, %.1f, %+.1f): %s."), *Probe.Name, Probe.PlanAt.X, Probe.PlanAt.Y,
			Probe.PlanAt.Z, *Where);
	}
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: coverage: %d of %d goals and spawns on the entry's island."), ProbesHome, Probes.Num());
	return Fails;
}

// -ReadBack: the built Landscape read back against a height field at the built field's spacing (the field it was built
// from, or a window of it; Window says where it lies, ftcore::readBackWindow). (1) Every sample of the window, read from
// the Landscape's heightmap through its edit data interface, must match the field's exactly. (2) At
// ftcore::kReadBackSurfacePoints fixed points between the samples, the collision surface's height
// (ALandscapeProxy::GetHeightAtLocation) must match the field's two triangles a cell, cut as the collision cuts them
// (north-west to south-east in the plan frame), within ftcore::kReadBackSurfaceTolerance. GetHeightAtLocation gives the
// collision's height as a world Z (cm): the engine moves the collision's local height through the component's transform,
// Z scale and all, so it is only turned into metres here. Logs a line for each; true when both hold. Allocates: build time
// only.
bool ReadBack(const ALandscape& Land, ULandscapeInfo& LandInfo, const FHeightField& Read, const ftcore::ReadBackWindow& Window, double Side)
{
	const size_t NX = Window.nx;
	const size_t NY = Window.ny;
	int32 MinX = 0, MinY = 0, MaxX = 0, MaxY = 0;
	LandInfo.GetLandscapeExtent(MinX, MinY, MaxX, MaxY);
	const int32 X1 = MinX + static_cast<int32>(Window.x1);
	const int32 Y1 = MinY + static_cast<int32>(Window.y1);
	const int32 X2 = MinX + static_cast<int32>(Window.x2);
	const int32 Y2 = MinY + static_cast<int32>(Window.y2);
	TArray<uint16> Got;
	Got.SetNumUninitialized(static_cast<int32>(NX * NY));
	// A cell the read leaves unwritten keeps a value that can't match.
	ftcore::readBackSentinel(Read.Grid.GetData(), NX, NY, Got.GetData());
	{
		// The final heightmap (no edit layer named), read without writing anything back.
		FLandscapeEditDataInterface Edit(&LandInfo, FGuid(), false);
		Edit.GetHeightDataFast(X1, Y1, X2, Y2, Got.GetData(), 0);
	}
	ftcore::HeightCompare Exact;
	ftcore::compareHeightsExact(Read.Grid.GetData(), NX, NY, Read.Spacing, Read.OriginX, Read.OriginY, Got.GetData(), Exact);
	const bool bExact = Exact.mismatched == 0 && Exact.compared == NX * NY;
	const FString ExactLine = FString::Printf(TEXT("FTBuildMassingWorld: read-back: heightmap %d x %d samples from plan (%.1f, %.1f), Landscape "
		"vertices (%d, %d) to (%d, %d): %d of %d match exactly, %d don't; the worst is %.4f m at (%.1f, %.1f)."), static_cast<int32>(NX),
		static_cast<int32>(NY), Read.OriginX, Read.OriginY, X1, Y1, X2, Y2, static_cast<int32>(Exact.compared - Exact.mismatched),
		static_cast<int32>(NX * NY), static_cast<int32>(Exact.mismatched), Exact.worst, Exact.worstX, Exact.worstY);
	if (bExact)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("%s"), *ExactLine);
	}
	else
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("%s"), *ExactLine);
	}

	std::vector<ftcore::SurfacePoint> Points;
	ftcore::readBackSurfacePoints(NX, NY, Read.Spacing, Read.OriginX, Read.OriginY, ftcore::kReadBackSurfacePoints, Points);
	std::vector<double> Measured(Points.size(), std::numeric_limits<double>::quiet_NaN());
	for (size_t I = 0; I < Points.size(); ++I)
	{
		const TOptional<float> Height = Land.GetHeightAtLocation(Cm(ftcore::massingEnginePoint(Side, Points[I].x, Points[I].y, 0.0)));
		if (Height.IsSet())
		{
			Measured[I] = static_cast<double>(Height.GetValue()) / 100.0;
		}
	}
	ftcore::SurfaceCompare Cut, Other;
	ftcore::compareSurface(Points, Measured, Read.Grid.GetData(), NX, NY, Read.Spacing, Read.OriginX, Read.OriginY,
		ftcore::CellDiagonal::NorthWestSouthEast, ftcore::kReadBackSurfaceTolerance, Cut);
	ftcore::compareSurface(Points, Measured, Read.Grid.GetData(), NX, NY, Read.Spacing, Read.OriginX, Read.OriginY,
		ftcore::CellDiagonal::SouthWestNorthEast, ftcore::kReadBackSurfaceTolerance, Other);
	const bool bSurface = Cut.over == 0 && Cut.compared == Points.size() && !Points.empty();
	const FString SurfaceLine = FString::Printf(TEXT("FTBuildMassingWorld: read-back: surface at %d points between the samples, cut north-west to "
		"south-east: %d within %.3f m, %d over (%d unread); the worst is %.4f m at (%.1f, %.1f). Cut south-west to north-east instead: %d over, "
		"the worst %.4f m."), static_cast<int32>(Points.size()), static_cast<int32>(Cut.compared - Cut.over), ftcore::kReadBackSurfaceTolerance,
		static_cast<int32>(Cut.over), static_cast<int32>(Cut.unread), Cut.worst, Cut.worstX, Cut.worstY, static_cast<int32>(Other.over), Other.worst);
	if (bSurface)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("%s"), *SurfaceLine);
	}
	else
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("%s"), *SurfaceLine);
	}
	return bExact && bSurface;
}

// Round 5 (-FacadeR5): a windowed box's type, wall tint and roof finish (ftcore::massingFacadeData) in its instance's
// custom data 6..8, which the r5 window master (FTBuildSurfaces -Windows -FacadeR5) reads; the r4 master ignores them.
void SetFacadeR5Data(FFTCellInstancer& Cells, const FFTCellHandle& Piece, const ftcore::MassingBox& Box, const ftcore::MassingWindowData& Data,
	int32 (&Types)[ftcore::kWindowTypes])
{
	const ftcore::MassingFacadeData Facade = ftcore::massingFacadeData(Box, Data);
	Cells.SetCustomData(Piece, FTScene::WindowDataType, static_cast<float>(Facade.type));
	Cells.SetCustomData(Piece, FTScene::WindowDataTint, static_cast<float>(Facade.wallTint));
	Cells.SetCustomData(Piece, FTScene::WindowDataRoof, static_cast<float>(Facade.roofFinish));
	++Types[static_cast<int32>(Facade.type)];
}

// Round 5 (-RoofLayouts): how many roofs took each layout and what they carry.
void LogRoofLayouts(const ftcore::MassingRoofCounts& Counts)
{
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: roof layouts (empty, tanks, unit farm, stair head, laundry, shed and masts, "
		"dense): %d, %d, %d, %d, %d, %d, %d; %d stair-head huts (the BK-HUT kit swap's places), %d sheds, %d laundry frames, %d tank stands."),
		static_cast<int32>(Counts.layouts[0]), static_cast<int32>(Counts.layouts[1]), static_cast<int32>(Counts.layouts[2]),
		static_cast<int32>(Counts.layouts[3]), static_cast<int32>(Counts.layouts[4]), static_cast<int32>(Counts.layouts[5]),
		static_cast<int32>(Counts.layouts[6]), static_cast<int32>(Counts.huts), static_cast<int32>(Counts.sheds),
		static_cast<int32>(Counts.frames), static_cast<int32>(Counts.stands));
}

// The old map file, moved aside (to <file>.ftold, which the asset registry ignores) while the new one is built. Unless
// Commit() is called after the new map is saved, the destructor removes whatever was written in its place and moves the
// old one back, so no failed run (any of the returns after the set-aside) leaves the checkout without a map.
class FMapSetAside
{
public:
	explicit FMapSetAside(const FString& InFile)
		: File(FPaths::ConvertRelativePathToFull(InFile))
		, Old(File + TEXT(".ftold"))
		, Root(FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("Maps")))
	{
	}
	FMapSetAside(const FMapSetAside&) = delete;
	FMapSetAside& operator=(const FMapSetAside&) = delete;

	~FMapSetAside()
	{
		if (bCommitted)
		{
			if (bMoved)
			{
				DeleteOne(Old);
			}
			return;
		}
		if (!bMoved && !bCreated)
		{
			return;
		}
		DeleteOne(File);
		if (bMoved && !MoveOne(File, Old))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: couldn't put back %s (left as %s)."), *File, *Old);
			return;
		}
		UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: build failed; %s."),
			bMoved ? TEXT("the old map was put back") : TEXT("the new map was removed (there was none before)"));
	}

	// Whether the map file opens as a whole package: its summary reads with the package tag and a valid version, and the
	// header, the bulk data start and the payload table it names all lie inside the file, and the file ends with the
	// package tag (a cut-off write fails this).
	static bool OpensCleanly(const FString& Path)
	{
		const TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent));
		if (!Reader)
		{
			return false;
		}
		const int64 Size = Reader->TotalSize();
		if (Size < static_cast<int64>(sizeof(int32)) * 8)
		{
			return false;
		}
		FPackageFileSummary Summary;
		*Reader << Summary;
		if (Reader->IsError() || Summary.Tag != static_cast<int32>(PACKAGE_FILE_TAG) || !Summary.IsFileVersionValid() ||
			Summary.TotalHeaderSize <= 0 || Summary.TotalHeaderSize > Size || Summary.BulkDataStartOffset > Size ||
			Summary.PayloadTocOffset >= Size)
		{
			return false;
		}
		// Every package file ends with the tag (after the exports, or as the last field of the package trailer's
		// footer), so a file cut anywhere, the bulk data included, fails here.
		uint32 Footer = 0;
		Reader->Seek(Size - static_cast<int64>(sizeof(Footer)));
		*Reader << Footer;
		return !Reader->IsError() && Footer == PACKAGE_FILE_TAG;
	}

	// Moves the map aside when it exists, else notes it as new; false (logged) when it can't be. A .ftold is left by a
	// run that died before deleting it. When the map beside it opens cleanly, that run saved and the map is the good
	// one, so the .ftold is deleted; otherwise (no map, or one cut off mid-write, whatever its age) the .ftold is the
	// last good map and is put back first.
	bool Begin()
	{
		IFileManager& Files = IFileManager::Get();
		if (!Allowed(File) || !Allowed(Old))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: the map file %s is not a full path under %s; nothing set aside."), *File, *Root);
			return false;
		}
		if (Files.FileExists(*Old) && Files.FileExists(*File) && OpensCleanly(File))
		{
			if (!DeleteOne(Old))
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: couldn't delete the stale %s."), *Old);
				return false;
			}
			UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: deleted %s; the map beside it opens cleanly (an earlier run saved, then died)."), *Old);
		}
		if (Files.FileExists(*Old))
		{
			DeleteOne(File);
			if (Files.FileExists(*File) || !MoveOne(File, Old))
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s from an earlier run couldn't be put back; restore it by hand."), *Old);
				return false;
			}
			UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: put back %s from an earlier run's .ftold."), *File);
		}
		if (!Files.FileExists(*File))
		{
			bCreated = true;
			return true;
		}
		if (!MoveOne(Old, File))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: couldn't set aside %s."), *File);
			return false;
		}
		bMoved = true;
		return true;
	}

	void Commit() { bCommitted = true; }

private:
	// ftcore::deletePathAllowed against Content/Maps, both full paths: a map file or its .ftold, never the folder, never an
	// empty or relative path (the process's working folder).
	bool Allowed(const FString& Path) const
	{
		return ftcore::deletePathAllowed(std::string_view(TCHAR_TO_UTF8(*Path)), std::string_view(TCHAR_TO_UTF8(*Root)));
	}

	// One file deleted (true when gone or never there), only when it passes the guard.
	bool DeleteOne(const FString& Path) const
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: delete '%s' (root %s): guard %s."), *Path, *Root,
			Allowed(Path) ? TEXT("allowed") : TEXT("refused"));
		if (!Allowed(Path))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s is not a full path under %s; not deleted."), *Path, *Root);
			return false;
		}
		return IFileManager::Get().Delete(*Path, false, true, true);
	}

	// One file moved (To from From), only when both pass the guard.
	bool MoveOne(const FString& To, const FString& From) const
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: move '%s' to '%s' (root %s): guard %s."), *From, *To, *Root,
			Allowed(To) && Allowed(From) ? TEXT("allowed") : TEXT("refused"));
		if (!Allowed(To) || !Allowed(From))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s or %s is not a full path under %s; not moved."), *To, *From, *Root);
			return false;
		}
		return IFileManager::Get().Move(*To, *From);
	}

	FString File;
	FString Old;
	FString Root;
	bool bMoved = false;
	bool bCreated = false;
	bool bCommitted = false;
};
#endif // WITH_EDITOR

} // namespace

#if WITH_EDITOR
namespace
{
// -Grey's id lists (-Landmarks=, -Enterables=): one box id a line, '#' lines and blank lines skipped; sorted and
// unique, as ftcore::GreyMarks wants them. An empty file name is an empty list.
bool LoadGreyIds(const FString& File, std::vector<std::string>& Ids)
{
	Ids.clear();
	if (File.IsEmpty())
	{
		return true;
	}
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *File))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: couldn't read '%s'."), *File);
		return false;
	}
	TArray<FString> Lines;
	Text.ParseIntoArrayLines(Lines);
	for (const FString& Raw : Lines)
	{
		const FString Line = Raw.TrimStartAndEnd();
		if (!Line.IsEmpty() && !Line.StartsWith(TEXT("#")))
		{
			Ids.emplace_back(TCHAR_TO_UTF8(*Line));
		}
	}
	std::sort(Ids.begin(), Ids.end());
	Ids.erase(std::unique(Ids.begin(), Ids.end()), Ids.end());
	return true;
}

// -Rooms: a room light's output, by the room's floor area (lm a square metre), and the least a room gets (lm).
constexpr double kGreyRoomLumensPerM2 = 150.0;
constexpr double kGreyRoomLumensMin = 3000.0;

// -Rooms=<csv>: the grey rooms table (ftcore/GreyRoom.h), read and parsed whole; a parse error names its line.
bool LoadGreyRooms(const FString& File, std::vector<ftcore::GreyRoomRow>& Rows)
{
	Rows.clear();
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *File))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Rooms: couldn't read '%s'."), *File);
		return false;
	}
	std::string Error;
	if (!ftcore::greyRoomsParse(std::string(TCHAR_TO_UTF8(*Text)), Rows, &Error))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Rooms: %s: %s"), *File, UTF8_TO_TCHAR(Error.c_str()));
		return false;
	}
	return true;
}

// The ground under a plan point (m), for the rooms' street+ floors: the height field the ground is built from.
double GreyRoomGroundAt(const void* Ctx, double X, double Y)
{
	const FHeightField& Field = *static_cast<const FHeightField*>(Ctx);
	return ftcore::massingGroundAt(Field.Grid.GetData(), static_cast<size_t>(Field.SamplesX), static_cast<size_t>(Field.SamplesY), Field.Spacing,
		Field.OriginX, Field.OriginY, X, Y);
}

// -Entries=<csv>: a header line, then id, x, y, z, facing a row (plan frame, m; facing outward in degrees,
// counter-clockwise from +x); '#' lines skipped. The entries' ids view Ids, which is filled first and not grown after.
bool LoadGreyEntries(const FString& File, std::vector<std::string>& Ids, std::vector<ftcore::GreyEntry>& Entries)
{
	Ids.clear();
	Entries.clear();
	if (File.IsEmpty())
	{
		return true;
	}
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *File))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: couldn't read '%s'."), *File);
		return false;
	}
	TArray<FString> Lines;
	Text.ParseIntoArrayLines(Lines);
	std::vector<std::array<double, 4>> At;
	bool bHeader = false;
	for (int32 L = 0; L < Lines.Num(); ++L)
	{
		const FString Line = Lines[L].TrimStartAndEnd();
		if (Line.IsEmpty() || Line.StartsWith(TEXT("#")))
		{
			continue;
		}
		if (!bHeader)
		{
			bHeader = true;
			continue;
		}
		TArray<FString> Fields;
		Line.ParseIntoArray(Fields, TEXT(","), false);
		std::array<double, 4> V{};
		bool bOk = Fields.Num() == 5 && !Fields[0].TrimStartAndEnd().IsEmpty();
		for (int32 K = 0; bOk && K < 4; ++K)
		{
			bOk = LexTryParseString(V[K], *Fields[K + 1].TrimStartAndEnd());
		}
		if (!bOk)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s line %d: want id, x, y, z, facing."), *File, L + 1);
			return false;
		}
		Ids.emplace_back(TCHAR_TO_UTF8(*Fields[0].TrimStartAndEnd()));
		At.push_back(V);
	}
	Entries.reserve(Ids.size());
	for (size_t I = 0; I < Ids.size(); ++I)
	{
		ftcore::GreyEntry E;
		E.id = Ids[I];
		E.x = At[I][0];
		E.y = At[I][1];
		E.z = At[I][2];
		E.facingDeg = At[I][3];
		Entries.push_back(E);
	}
	return true;
}
// -Grey: the class count lines, kept out of Main, whose size is at the compiler's limit for optimizing (C4883). Drawn is the
// boxes drawn by GreyClass; NoCollide the water boxes drawn with no collision; Moored the skiff boxes drawn colliding, cutting
// no navmesh.
FORCENOINLINE void LogGreyClassCounts(const int32 (&Drawn)[ftcore::kGreyClassCount], const ftcore::GreyCounts& Counted,
	const int32 NoCollide, const int32 Moored)
{
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -Grey: the Core list counts %d ground, %d building, %d landmark and %d enterable."),
		Counted.n[0], Counted.n[1], Counted.n[2], Counted.n[3]);
	constexpr int32 RouteC = static_cast<int32>(ftcore::GreyClass::Route);
	constexpr int32 SkiffC = static_cast<int32>(ftcore::GreyClass::Skiff);
	constexpr int32 WaterC = static_cast<int32>(ftcore::GreyClass::Water);
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -Grey: drawn %d route, %d skiff and %d water boxes; the Core list counts %d route, "
		"%d skiff and %d water."), Drawn[RouteC], Drawn[SkiffC], Drawn[WaterC], Counted.n[RouteC], Counted.n[SkiffC], Counted.n[WaterC]);
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -Grey: %d water boxes drawn with no collision; %d skiff boxes drawn colliding, "
		"cutting no navmesh."), NoCollide, Moored);
	// The far skyline (ftcore::GreyClass::Skyline) wears MI_Grey_Skyline, the building grey under its own name, so its
	// instances sit in their own components and a reader of the map (the minimap) can leave them out.
	constexpr int32 SkylineC = static_cast<int32>(ftcore::GreyClass::Skyline);
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -Grey: drawn %d skyline boxes; the Core list counts %d skyline."),
		Drawn[SkylineC], Counted.n[SkylineC]);
}
// -GroundCut=host|cells|inside (with -Rooms only): the ground lowered under the carved rooms once they are built, before
// anything else reads it (ftcore/GreyGroundCut.h). host moves no ground outside a room's own building; cells clears every
// room and may dig outside its walls; inside lowers the samples in a room's footprint only. -GroundCutOut=<r16>: the cut
// field written out, the input's size and order, so the offline checks read the ground the map is built on. Kept out of
// Main, whose size is at the compiler's limit for optimizing (C4883). False, with an Error line, when the switches are wrong.
FORCENOINLINE bool ReadGroundCutSwitches(const FString& Params, const bool bRooms, FString& Text, FString& OutFile, ftcore::GreyCutReach& Reach)
{
	FParse::Value(*Params, TEXT("GroundCut="), Text);
	FParse::Value(*Params, TEXT("GroundCutOut="), OutFile);
	const bool bCut = !Text.IsEmpty();
	Reach = ftcore::GreyCutReach::CellsInHost;
	if (bCut)
	{
		if (!bRooms)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -GroundCut= is read with -Rooms= only; nothing built."));
			return false;
		}
		if (Text == TEXT("host"))
		{
			Reach = ftcore::GreyCutReach::CellsInHost;
		}
		else if (Text == TEXT("cells"))
		{
			Reach = ftcore::GreyCutReach::Cells;
		}
		else if (Text == TEXT("inside"))
		{
			Reach = ftcore::GreyCutReach::Inside;
		}
		else
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -GroundCut=%s: not host, cells or inside; nothing built."), *Text);
			return false;
		}
	}
	if (!OutFile.IsEmpty() && !bCut)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -GroundCutOut= is read with -GroundCut= only; nothing built."));
		return false;
	}
	return true;
}

// -GroundCut: the rooms were placed on the field as loaded (a street+ floor reads the ground at its centre); from here on
// every reader, the Landscape first, takes the cut ground. greyRoomsIntoBoxes only appended pieces, so each plan's host
// still indexes its own box. False, with an Error line, when nothing may be built.
FORCENOINLINE bool ApplyGroundCut(const ftcore::GreyRooms& RoomsBuilt, const std::vector<ftcore::GreyRoomRow>& RoomRows,
	const std::vector<ftcore::MassingBox>& MassBoxes, FHeightField& Ground, const ftcore::GreyCutReach Reach, const FString& Text,
	const FString& OutFile)
{
	for (size_t I = 0; I < RoomsBuilt.plans.size(); ++I)
	{
		const ftcore::GreyRoomPlan& Plan = RoomsBuilt.plans[I];
		if (Plan.fate == ftcore::GreyRoomFate::Carved && Plan.host >= MassBoxes.size())
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -GroundCut: %s is carved but its host is not among the boxes; nothing built."),
				UTF8_TO_TCHAR(RoomRows[I].room.c_str()));
			return false;
		}
	}
	ftcore::GreyGroundCuts GroundCuts;
	if (!ftcore::greyGroundCut(RoomsBuilt, &MassBoxes, Ground.Grid.GetData(), static_cast<size_t>(Ground.SamplesX), static_cast<size_t>(Ground.SamplesY),
			Ground.Spacing, Ground.OriginX, Ground.OriginY, Reach, ftcore::kGreyGroundCutMargin, GroundCuts) ||
		GroundCuts.grid.size() != static_cast<size_t>(Ground.Grid.Num()))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -GroundCut: the height field can't be cut (no samples or no spacing); nothing built."));
		return false;
	}
	for (size_t I = 0; I < RoomsBuilt.plans.size(); ++I)
	{
		if (GroundCuts.rooms[I].samples > 0)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -GroundCut: %s: %d samples lowered, the deepest by %.2f m."),
				UTF8_TO_TCHAR(RoomRows[I].room.c_str()), static_cast<int32>(GroundCuts.rooms[I].samples), GroundCuts.rooms[I].deepest);
		}
	}
	FMemory::Memcpy(Ground.Grid.GetData(), GroundCuts.grid.data(), GroundCuts.grid.size() * sizeof(uint16));
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -GroundCut=%s: %d rooms cut, %d samples lowered, the deepest by %.2f m; the build "
		"reads the cut ground from here on."), *Text, GroundCuts.roomsCut, static_cast<int32>(GroundCuts.samples), GroundCuts.deepest);
	if (!OutFile.IsEmpty())
	{
		TArray<uint8> GroundCutBytes;
		GroundCutBytes.Append(reinterpret_cast<const uint8*>(Ground.Grid.GetData()), Ground.Grid.Num() * static_cast<int32>(sizeof(uint16)));
		if (!FFileHelper::SaveArrayToFile(GroundCutBytes, *OutFile))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -GroundCutOut: %s can't be written; nothing built."), *OutFile);
			return false;
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -GroundCutOut: %s: %d bytes (%d x %d samples, as the field given)."), *OutFile,
			GroundCutBytes.Num(), Ground.SamplesX, Ground.SamplesY);
	}
	return true;
}

// With -World: a district's plaza and spawn as the build places them (Main's own table of them, and RunLoadCheck's).
struct FDistrictPlace
{
	double CentreX = 0.0, CentreY = 0.0, Floor = 0.0; // plan frame, m
	double SpawnX = 0.0, SpawnY = 0.0, SpawnFloor = 0.0;
	int32 OnBox = -1;  // the box the spawn stands on, or -1 for the ground
	int32 Inside = -1; // a box (or with bInsideWall, a wall) the lead would stand inside at the spawn
	bool bInsideWall = false;
	ftcore::MassingFooting Footing; // how far the floor steps within the lead's reach of the spawn
	double RuleX = 0.0, RuleY = 0.0; // the generator's spawn (spawnFor), plan frame
	int32 SpawnBox = INDEX_NONE;     // the row's spawn_box: the spawn is a temporary placement outside it
};

// With -Load: the saved map in an editor world of its own, with the navmesh saved with it, which is the one the game
// walks. The world is destroyed unsaved; the map's file isn't written. Only a map saved without navmesh tiles has
// them built, in memory.
// Kept out of Main, whose size is at the compiler's limit for optimizing (C4883); Main returns what it returns.
FORCENOINLINE int32 RunLoadCheck(const FString& Params, const FString& MapPath, const FString& File, const FString& TourFile,
	const FString& CoverageFile, const ftcore::NavDumpBox& NavDumpBox, const bool bNavDump, const uint32 ReachNodes, const double Side,
	const bool bSea, const bool bStrict, const double (&Entry)[3], const TArray<FGoal>& Goals, const std::vector<ftcore::TourStop>& TourStops,
	const std::vector<ftcore::CoveragePoint>& CoveragePoints, const std::vector<ftcore::MassingBox>& Solids, const int32 Counted,
	const TArray<FDistrictPlace>& Places, const int32 FootingHeld, const FString& FootingLine, const FVector& EntryAt,
	const TArray<FCoverageProbe>& CoverageProbes)
{
	if (!IFileManager::Get().FileExists(*File))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Load: there is no %s."), *File);
		return 1;
	}
	UWorld::InitializationValues Init;
	Init.RequiresHitProxies(false)
		.ShouldSimulatePhysics(false)
		.EnableTraceCollision(false)
		.CreateNavigation(true)
		.CreateAISystem(false)
		.AllowAudioPlayback(false)
		.CreatePhysicsScene(true);
	FScopedEditorWorld Loaded(FStringView(MapPath), Init);
	UWorld* World = Loaded.GetWorld();
	if (!World)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Load: couldn't load %s."), *MapPath);
		return 1;
	}
	// -BlockerNav: the blockers as saved, read before the navigation system gathers them; -BlockerFill first sets them to
	// rasterize as filled columns (what the Blocker kind now sets), so one saved map gives both navmeshes side by side.
	const bool bBlockerNav = FParse::Param(*Params, TEXT("BlockerNav"));
	const bool bBlockerFill = FParse::Param(*Params, TEXT("BlockerFill"));
	int32 BlockerComps = 0;
	const std::vector<ftcore::MassingBox> SavedBoxes =
		bBlockerNav ? SavedBlockers(*World, Side, bBlockerFill, BlockerComps) : std::vector<ftcore::MassingBox>();
	FNavigationSystem::AddNavigationSystemToWorld(*World, FNavigationSystemRunMode::EditorMode);
	UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	ARecastNavMesh* NavMesh = Nav ? Cast<ARecastNavMesh>(Nav->GetDefaultNavDataInstance(FNavigationSystem::DontCreate)) : nullptr;
	const bool bRegistered = NavMesh != nullptr;
	for (TActorIterator<ARecastNavMesh> It(World); It && !NavMesh; ++It)
	{
		NavMesh = *It;
	}
	if (!Nav || !NavMesh)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Load: %s has no navigation system or no navmesh."), *MapPath);
		return 1;
	}
	const int32 Tiles = NavMesh->GetNavMeshTilesCount();
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -Load: loaded %s, not to be saved; its navmesh (%s) has %d tiles."), *MapPath,
		bRegistered ? TEXT("the navigation system's own") : TEXT("found among the actors"), Tiles);
	LogNavAgent(NavMesh, TEXT("-Load"));
	if (bBlockerNav)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -Load -BlockerNav: %d blockers in %d components, %s; the navmesh is rebuilt "
			"in memory, not saved."), static_cast<int32>(SavedBoxes.size()), BlockerComps,
			bBlockerFill ? TEXT("set to rasterize as filled columns") : TEXT("as saved"));
		Nav->RemoveNavigationBuildLock(ENavigationBuildLock::AsyncLoadLock, UNavigationSystemV1::ELockRemovalRebuildAction::NoRebuild);
		const double BuildStart = FPlatformTime::Seconds();
		Nav->Build();
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -Load -BlockerNav: navmesh rebuilt in %.0f s, %d tiles."),
			FPlatformTime::Seconds() - BuildStart, NavMesh->GetNavMeshTilesCount());
		return CheckBlockerNav(*Nav, *NavMesh, Side, SavedBoxes);
	}
	if (Tiles == 0)
	{
		Nav->RemoveNavigationBuildLock(ENavigationBuildLock::AsyncLoadLock, UNavigationSystemV1::ELockRemovalRebuildAction::NoRebuild);
		Nav->Build();
		UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: -Load: the saved map has no navmesh tiles; built %d in memory, not saved."),
			NavMesh->GetNavMeshTilesCount());
	}

	// The spawns the tour walks to are the director's, saved with the map; the check walks the plan's, worked out
	// above. They should be the same points.
	const AFTExploreDirector* Director = nullptr;
	for (TActorIterator<AFTExploreDirector> It(World); It && !Director; ++It)
	{
		Director = *It;
	}
	if (!Places.IsEmpty())
	{
		double Worst = 0.0;
		const int32 Saved = Director ? Director->DistrictSpawns.Num() : 0;
		for (int32 D = 0; D < FMath::Min(Saved, Places.Num()); ++D)
		{
			const FVector Plan = Cm(ftcore::massingEnginePoint(Side, Places[D].SpawnX, Places[D].SpawnY, Places[D].SpawnFloor));
			Worst = FMath::Max(Worst, FVector::Dist(Plan, Director->DistrictSpawns[D]) / 100.0);
		}
		if (Saved == Places.Num() && Worst <= 1.0)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -Load: the map's director has the plan's %d district spawns, the "
				"furthest %.2f m from the plan's."), Saved, Worst);
		}
		else
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: -Load: the map's director has %d district spawns, the plan %d; the "
				"furthest is %.2f m from the plan's, so the check doesn't walk to the spawns the tour walks to."), Saved, Places.Num(), Worst);
		}
	}
	// The tour's stops are the director's too, saved with the map; -Load doesn't change them.
	if (!TourFile.IsEmpty())
	{
		const int32 SavedStops = Director ? Director->TourStopIds.Num() : 0;
		if (SavedStops == static_cast<int32>(TourStops.size()))
		{
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -Load: the map's director has the table's %d tour stops."), SavedStops);
		}
		else
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: -Load: the map's director has %d tour stops, the table %d; build the map "
				"again with -Tour for the tour to walk the table's."), SavedStops, static_cast<int32>(TourStops.size()));
		}
	}

	FReachTally GoalTally, SpawnTally;
	FNavLocation From;
	if (!Nav->ProjectPointToNavigation(EntryAt, From, kNavProjectExtent, NavMesh))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: the entry (%.1f, %.1f, %.1f) is not on the navmesh."), Entry[0], Entry[1],
			Entry[2]);
	}
	else
	{
		const FSharedConstNavQueryFilter Filter = ReachFilter(*NavMesh, ReachNodes);
		// Any off-mesh link may run one way, and then no reverse answer is read.
		const int32 MeshLinks = OffMeshLinkCount(*NavMesh);
		const bool bOneWayLinks = MeshLinks != 0;
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: reach: the navmesh has %d off-mesh links%s."), MeshLinks,
			bOneWayLinks ? TEXT(" (or is not Recast): a goal asked back from itself stays undecided") : TEXT("; every walk runs both ways"));
		for (const FGoal& Goal : Goals)
		{
			// A held goal is listed apart (logged with the table), never walked or counted.
			if (Goal.HeldAt == INDEX_NONE)
			{
				WalkGoal(*Nav, *NavMesh, Filter, From, Side, Goal, GoalTally, bOneWayLinks);
			}
		}
		for (int32 D = 0; D < Places.Num(); ++D)
		{
			const FDistrictPlace& Place = Places[D];
			WalkFromEntry(*Nav, *NavMesh, Filter, From, Side, FString::Printf(TEXT("district %d's spawn"), D), Place.SpawnX, Place.SpawnY,
				Place.SpawnFloor, SpawnTally, bOneWayLinks);
		}
	}
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: reach (search budget %u nodes): %s; %s%s."), ReachNodes,
		*ReachLine(TEXT("goals"), GoalTally, Counted), *ReachLine(TEXT("district spawns"), SpawnTally, Places.Num()), *FootingLine);
	// The reverse's summary, a line of its own after the reach line.
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: reach both ways: %s; %s."), *AskedLine(TEXT("goals"), GoalTally),
		*AskedLine(TEXT("district spawns"), SpawnTally));
	// -NavDump on -Load: the saved map's polys in its box, after the reach, as the build branch prints
	// them (it judges nothing). From the entry, with the reach check's budget.
	if (bNavDump)
	{
		FNavLocation DumpFrom;
		const bool bDumpFrom = Nav->ProjectPointToNavigation(EntryAt, DumpFrom, kNavProjectExtent, NavMesh);
		FSharedNavQueryFilter DumpFilter = NavMesh->GetDefaultQueryFilter()->GetCopy();
		DumpFilter->SetMaxSearchNodes(ReachNodes);
		LogNavDump(*Nav, *NavMesh, DumpFilter, bDumpFrom ? &DumpFrom : nullptr, Side, NavDumpBox);
	}
	// The sea for the coverage check: -Sea=<x> when given (the plane stands at the datum), else the saved director's.
	const bool bSavedSea = !bSea && Director && Director->bHasSeaLevel;
	const double LoadSeaLevel = bSea ? 0.0 : bSavedSea ? static_cast<double>(Director->SeaLevel) / 100.0 : ftcore::kNoSea;
	const TCHAR* const LoadSeaFrom = bSea ? TEXT("-Sea") : TEXT("the saved director");
	const int32 LoadCoverageFails = CoverageFile.IsEmpty()
		? 0
		: CheckCoverage(*Nav, *NavMesh, Side, EntryAt, CoveragePoints, CoverageProbes, Solids, bSea || bSavedSea, LoadSeaLevel, LoadSeaFrom);
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -Load: %s checked, not saved: goals reached %d of %d, district spawns reached %d of %d."),
		*MapPath, GoalTally.Reached, Counted, SpawnTally.Reached, Places.Num());
	const bool bLoadShort =
		GoalTally.Reached < Counted || SpawnTally.Reached < Places.Num() || FootingHeld < Places.Num() || LoadCoverageFails > 0;
	return bStrict && bLoadShort ? 1 : 0;
}

// The water rows on the director or the water holder: the canal and sea bodies, their ways out, the swim strips and cell
// nulls with their probes, and the swim-out prints. Kept out of Main, whose size is at the compiler's limit for optimizing (C4883).
FORCENOINLINE void WriteWaterRows(const FString& Params, const double Side, const double SeaWest, const bool bSea,
	const std::vector<ftcore::RoadBuild>& RoadBuilds, const FHeightField& Field, const std::vector<ftcore::MassingBox>& Boxes,
	AFTExploreDirector* Director, AFTWaterHolder* WaterHolder, TArray<FSwimCellProbe>& SwimCellProbes, TArray<FString>& SwimCellRows,
	std::vector<ftcore::WaterBody>& PlanBodies)
{
	AActor& WaterActor = Director ? static_cast<AActor&>(*Director) : static_cast<AActor&>(*WaterHolder);
	TArray<FFTWaterBodyRow>& WaterBodies = Director ? Director->WaterBodies : WaterHolder->WaterBodies;
	TArray<FFTWaterExitRow>& WaterExits = Director ? Director->WaterExits : WaterHolder->WaterExits;
	// The water the lead wades and swims in and the view dips under (FTWaterSubsystem.h): each canal row's surface
	// and the sea, taken to the engine's frame.
	WaterBodies.Reset();
	WaterExits.Reset();
	int32 ExitsDropped = 0;
	PlanBodies.clear(); // the same bodies in the plan frame, for the swim-out print and the swim-in judge
	for (const ftcore::RoadBuild& RoadBuilt : RoadBuilds)
	{
		for (const ftcore::RoadWater& Canal : RoadBuilt.waters)
		{
			const ftcore::WaterBody PlanBody = ftcore::waterBodyFromCanal(Canal);
			WaterBodies.Add(FFTWaterBodyRow::From(ftcore::waterBodyToEngine(PlanBody, static_cast<float>(Side))));
			PlanBodies.push_back(PlanBody);
			// No walk path under swim-depth water: keyed on this body's one level, the
			// director's (as the game's water is today; no story-state water file is read by the build).
			ftcore::WaterSwimStrip Strip;
			if (ftcore::waterSwimStrip(PlanBody, ftcore::kWaterSwimDepth, Strip))
			{
				AddSwimNull(WaterActor, PlanBody, Strip, Side, ftcore::kWaterSwimDepth);
				UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: water: %s: level %.2f (the director's, one per body); walk mesh nulled "
					"where the bed lies over %.2f m under it: %.2f m in from each long wall, %.2f by %.2f m, bed %.2f."), *Utf8(Canal.id),
					PlanBody.level, ftcore::kWaterSwimDepth, Strip.fromWall, 2.f * Strip.halfAcross, 2.f * Strip.halfAlong, PlanBody.bed);
			}
			else
			{
				UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: water: %s: level %.2f; no bed over %.2f m under it, nothing nulled."),
					*Utf8(Canal.id), PlanBody.level, ftcore::kWaterSwimDepth);
			}
		}
		for (const ftcore::RoadWaterExit& Exit : RoadBuilt.exits)
		{
			if (WaterExits.Num() < static_cast<int32>(ftcore::kWaterMaxExits))
			{
				WaterExits.Add(FFTWaterExitRow::From(ftcore::waterExitToEngine(ftcore::waterExitFromRoad(Exit), static_cast<float>(Side))));
			}
			else
			{
				++ExitsDropped;
			}
		}
	}
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: %d of %d ways out kept for the swim (canals)."), WaterExits.Num(),
		static_cast<int32>(ftcore::kWaterMaxExits));
	if (ExitsDropped > 0)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: %d ways out of the canals past ftcore::kWaterMaxExits (%d) dropped."), ExitsDropped,
			static_cast<int32>(ftcore::kWaterMaxExits));
	}
	float SeaBuoyLine = ftcore::kWaterBuoyLine; // the sea's own, once made (waterSeaSwimEdge moves it with the swim edge; 0: none)
	if (bSea)
	{
		// -SeaSwimEdge=<x> (plan m; off by default): the sea's swimming water starts at x (the quay's face) instead
		// of -Sea='s edge, which runs on under the quay and its buildings; its buoy line stays where it was.
		double SwimEdge = SeaWest;
		if (FParse::Value(*Params, TEXT("SeaSwimEdge="), SwimEdge) && SwimEdge > SeaWest)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: water: the sea is swum from x %.1f, %.1f m out from its edge (-SeaSwimEdge)."),
				SwimEdge, SwimEdge - SeaWest);
		}
		ftcore::WaterBody Sea = ftcore::waterSeaSwimEdge(static_cast<float>(SeaWest), static_cast<float>(SwimEdge), 0.f, static_cast<float>(-kSeaBedDeepest));
		SeaBuoyLine = Sea.buoyLine;
		// The free swim's dive area, in the plan frame (waterBodyToEngine turns it over with the rest).
		FString DiveText;
		const bool bDiveGiven = FParse::Value(*Params, TEXT("SeaDive="), DiveText);
		if (!(bDiveGiven && DiveText.Equals(TEXT("none"), ESearchCase::IgnoreCase)))
		{
			double Box[4] = {SeaWest, kSeaDiveSouthY, SeaWest + ftcore::kWaterBuoyLine, kSeaDiveNorthY};
			if (bDiveGiven)
			{
				TArray<FString> Parts;
				DiveText.ParseIntoArray(Parts, TEXT(","));
				if (Parts.Num() == 4)
				{
					for (int32 I = 0; I < 4; ++I)
					{
						Box[I] = FCString::Atod(*Parts[I]);
					}
				}
				else
				{
					UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: -SeaDive=%s is not X0,Y0,X1,Y1: the wall basin is used."), *DiveText);
				}
			}
			Sea.swimDeep = true;
			Sea.hasDiveArea = true;
			Sea.diveMin = {static_cast<float>(FMath::Min(Box[0], Box[2])), static_cast<float>(FMath::Min(Box[1], Box[3]))};
			Sea.diveMax = {static_cast<float>(FMath::Max(Box[0], Box[2])), static_cast<float>(FMath::Max(Box[1], Box[3]))};
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: water: the sea is dived in x %.0f..%.0f, y %.0f..%.0f (plan)."),
				Sea.diveMin.x, Sea.diveMax.x, Sea.diveMin.y, Sea.diveMax.y);
		}
		WaterBodies.Add(FFTWaterBodyRow::From(ftcore::waterBodyToEngine(Sea, static_cast<float>(Side))));
		PlanBodies.push_back(Sea);
	}
	// Grey water rows as director bodies (cut cell by cell): each built row of kind "water" a box body
	// (ftcore::waterBodyFromRow) with one level, the row's top; each cell under it holds water, its bed the ground in that
	// cell (the game reads the column from the ground under the lead; the body's own flat bed, the lowest ground read, is
	// only where no ground is given). The walk mesh goes cell by cell (ftcore::waterCellRuns, the height field's own
	// spacing a cell) where the ground lies over kWaterSwimDepth under the level, never by the footprint's highest ground.
	// Past kWaterMaxBodies the game refuses a body, so none is added past it.
	int32 RowBodies = 0;
	int32 RowBodiesDropped = 0;
	int32 RowSwimCells = 0;
	int32 RowRuns = 0;
	const ftcore::MassingGround CellGround{Field.Grid.GetData(), static_cast<size_t>(Field.SamplesX), static_cast<size_t>(Field.SamplesY),
		Field.Spacing, Field.OriginX, Field.OriginY};
	const float CellSide = static_cast<float>(Field.Spacing);
	TArray<ftcore::WaterCellRun> CellRuns;
	for (const ftcore::MassingBox& Row : Boxes)
	{
		const ftcore::MassingRole Role = ftcore::massingRole(Row);
		if (Row.kind != "water" || !ftcore::massingBuilt(Role) || Role == ftcore::MassingRole::Wall)
		{
			continue;
		}
		if (WaterBodies.Num() >= static_cast<int32>(ftcore::kWaterMaxBodies))
		{
			++RowBodiesDropped;
			continue;
		}
		// Room for every cell's run (a run is at least one cell), so none is dropped.
		const int64 RowCellCount = Field.Spacing > 0.0
			? static_cast<int64>(FMath::CeilToDouble(Row.sx / Field.Spacing)) * static_cast<int64>(FMath::CeilToDouble(Row.sy / Field.Spacing))
			: 1;
		CellRuns.SetNumUninitialized(static_cast<int32>(FMath::Clamp<int64>(RowCellCount, 1, MAX_int32)), EAllowShrinking::No);
		ftcore::WaterCellStats Cut;
		const size_t Written = ftcore::waterCellRuns(Row, CellGround, ftcore::kWaterSwimDepth, CellSide, CellRuns.GetData(),
			static_cast<size_t>(CellRuns.Num()), Cut);
		const ftcore::WaterBody PlanBody = ftcore::waterBodyFromRow(Row, FMath::Min(Cut.groundMin, static_cast<float>(Row.z1)));
		WaterBodies.Add(FFTWaterBodyRow::From(ftcore::waterBodyToEngine(PlanBody, static_cast<float>(Side))));
		PlanBodies.push_back(PlanBody);
		++RowBodies;
		const int32 ProbeRow = Written > 0 ? SwimCellRows.Add(Utf8(Row.id)) : INDEX_NONE;
		for (size_t R = 0; R < Written; ++R)
		{
			AddCellNull(WaterActor, Row, CellRuns[static_cast<int32>(R)], Side, ftcore::kWaterSwimDepth);
			AddCellProbes(Row, CellRuns[static_cast<int32>(R)], CellSide, CellGround, Side, ProbeRow, SwimCellProbes);
		}
		RowSwimCells += static_cast<int32>(Cut.swimCells);
		RowRuns += static_cast<int32>(Written);
		if (Cut.swimCells > 0)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: water: row %s: level %.2f (the director's, one per body); %d cells of %.2f m, "
				"the ground %.2f to %.2f; walk mesh nulled over %d cells whose ground lies over %.2f m under the level, in %d runs."), *Utf8(Row.id),
				PlanBody.level, static_cast<int32>(Cut.cells), CellSide, Cut.groundMin, Cut.groundMax, static_cast<int32>(Cut.swimCells),
				ftcore::kWaterSwimDepth, static_cast<int32>(Written));
		}
		else
		{
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: water: row %s: level %.2f; %d cells of %.2f m, the ground %.2f to %.2f; no cell "
				"over %.2f m under it, nothing nulled."), *Utf8(Row.id), PlanBody.level, static_cast<int32>(Cut.cells), CellSide, Cut.groundMin,
				Cut.groundMax, ftcore::kWaterSwimDepth);
		}
		if (Cut.runsDropped > 0)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: water: row %s: %d runs of swim cells past the buffer, not nulled."), *Utf8(Row.id),
				static_cast<int32>(Cut.runsDropped));
		}
	}
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: water: %d grey water rows on the director as bodies."), RowBodies);
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: water: grey water rows: %d swim cells nulled in %d runs."), RowSwimCells, RowRuns);
	if (RowBodiesDropped > 0)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: water: %d grey water rows dropped: the director holds %d bodies at most."),
			RowBodiesDropped, static_cast<int32>(ftcore::kWaterMaxBodies));
	}
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: water: %d bodies on the director (%s; buoy line %.0f m out)."), WaterBodies.Num(),
		bSea ? TEXT("canal rows and the sea") : TEXT("canal rows"), SeaBuoyLine);
	// The swim-out print, a world check that judges nothing: each table row, and each canal
	// flight's step (the road net's canal_steps pieces), at a body's water (its footprint within the capsule's
	// radius of the water) whose top lies between a swimmer's feet and the surface, by the rule: step-out from
	// kWaterSwimDraft to kWaterSwimDraft - the lead's step under the surface, too high over that. The step is the lead's
	// own 45 cm (the movement component's default; the game sets none).
	constexpr float kLeadStepM = 0.45f;
	constexpr float kRowReachM = 0.35f;
	for (const ftcore::WaterBody& Body : PlanBodies)
	{
		int32 Counts[3] = {0, 0, 0};
		int32 Printed = 0;
		int32 ClimbOut = 0, OverHigh = 0, OverStep = 0, ClimbPrinted = 0; // tops over the surface
		int32 Steps = 0;
		// A canal's flights stand on its shelf (WaterBody::shelfBed, waterBodyFromCanal: the canal's z - depth),
		// and a swimmer there stands on it: the feet are the higher of the draft's and the shelf. Other water: the draft.
		const float FloorUnder = Body.kind == ftcore::WaterKind::Canal ? Body.shelfBed : -std::numeric_limits<float>::infinity();
		const float Feet = ftcore::waterStepOutFeet(Body.level, FloorUnder);
		auto Judge = [&](const ftcore::MassingBox& Row, const TCHAR* What)
		{
			// Every height test here is on whole centimetres (ftcore::waterCm), as the rules' own compare.
			const float Top = static_cast<float>(Row.z1);
			const long TopCm = ftcore::waterCm(Top);
			const long LevelCm = ftcore::waterCm(Body.level);
			if (TopCm > LevelCm)
			{
				// A top over the surface, by the game's own climb (ftcore::kWaterClimbReachCm, kWaterClimbTopMostCm:
				// TryWaterClimb's figures): within the climb's reach of the water, with a face the climb's wall trace meets, 10 cm
				// over the surface (FTExploreCharacter.cpp TryWaterClimb), so a deck that spans over the water higher up is no
				// climb. A top over the climb's height is counted too high, not skipped. Counted and printed apart
				// from the step-out rule's tops below; the old summary line keeps its own meaning, and a top over the surface
				// that is still a step from a shelf counts on the new line only.
				if (ftcore::waterCm(static_cast<float>(Row.z0)) > LevelCm + std::lround(ftcore::kWaterClimbFaceOverSurfaceCm)
					|| !ftcore::waterRowTouches(Body, Row, static_cast<float>(ftcore::kWaterClimbReachCm * 0.01)))
				{
					return;
				}
				const ftcore::WaterExitClass Way = ftcore::waterExitClassOf(Body.level, Top, kLeadStepM, FloorUnder);
				if (Way == ftcore::WaterExitClass::StepOut) { ++OverStep; }
				else { ++(Way == ftcore::WaterExitClass::ClimbOut ? ClimbOut : OverHigh); }
				if (ClimbPrinted < 200)
				{
					++ClimbPrinted;
					UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: swim-out: %s water at %.2f: %s %s top %.2f, %.2f over the feet: %s."),
						ANSI_TO_TCHAR(ftcore::waterKindName(Body.kind)), Body.level, What, *Utf8(Row.id), Top, Top - Feet,
						ANSI_TO_TCHAR(ftcore::waterExitClassName(Way)));
				}
				return;
			}
			if (TopCm < ftcore::waterCm(Feet) || !ftcore::waterRowTouches(Body, Row, kRowReachM))
			{
				return;
			}
			const ftcore::WaterStepOut Class = ftcore::waterStepOutOf(Body.level, Top, kLeadStepM, FloorUnder);
			++Counts[static_cast<int32>(Class)];
			if (Printed < 200)
			{
				++Printed;
				UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: swim-out: %s water at %.2f: %s %s top %.2f, %.2f over the feet: %s."),
					ANSI_TO_TCHAR(ftcore::waterKindName(Body.kind)), Body.level, What, *Utf8(Row.id), Top, Top - Feet,
					ANSI_TO_TCHAR(ftcore::waterStepOutName(Class)));
			}
		};
		for (const ftcore::MassingBox& Row : Boxes)
		{
			// Only rows that are built and stood on: not the water, a route or a skiff row, not a zone or a hidden row.
			const ftcore::MassingRole Role = ftcore::massingRole(Row);
			if (!ftcore::massingBuilt(Role) || Role == ftcore::MassingRole::Wall || Row.kind == "water" || Row.kind == "route" || Row.kind == "skiff")
			{
				continue;
			}
			Judge(Row, TEXT("row"));
		}
		for (const ftcore::RoadBuild& RoadBuilt : RoadBuilds)
		{
			for (const ftcore::RoadSolid& Solid : RoadBuilt.solids)
			{
				if (Solid.box.kind == "canal_steps")
				{
					++Steps;
					Judge(Solid.box, TEXT("canal step"));
				}
			}
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: swim-out: %s water at %.2f: %d step-out, %d too high (feet %.2f, step %.2f; "
			"%d printed; %d canal steps read)."), ANSI_TO_TCHAR(ftcore::waterKindName(Body.kind)), Body.level, Counts[1], Counts[2], Feet, kLeadStepM,
			Printed, Steps);
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: swim-out: %s water at %.2f: tops over the surface: %d climb-out, %d too high, "
			"%d step-out from the shelf (the game's own climb: within %.2f m over the feet, %.2f m of the water, a face from %.2f m; %d printed)."),
			ANSI_TO_TCHAR(ftcore::waterKindName(Body.kind)), Body.level, ClimbOut, OverHigh, OverStep, ftcore::kWaterClimbTopMostCm * 0.01,
			ftcore::kWaterClimbReachCm * 0.01, Body.level + ftcore::kWaterClimbFaceOverSurfaceCm * 0.01, ClimbPrinted);
	}
}

// The navmesh's water prints, once it is built: each way out of the water on the walk mesh, then the swim cells off it.
// Kept out of Main, whose size is at the compiler's limit for optimizing (C4883).
FORCENOINLINE void LogWaterOnNav(UWorld* World, UNavigationSystemV1* Nav, const ANavigationData* NavData,
	const TArray<FSwimCellProbe>& SwimCellProbes, const TArray<FString>& SwimCellRows)
{
// The swim strip's second print: each way out of the water still stands on the walk mesh once the swim strips are
// nulled, a ladder's top and a flight's top alike, read within the walk check's own projected-outcome limits
// (0.60 m across, 0.75 m vertical).
if (NavData)
{
	// A director's ways out, and a water holder's.
	TArray<const TArray<FFTWaterExitRow>*> ExitSets;
	for (TActorIterator<AFTExploreDirector> It(World); It; ++It)
	{
		ExitSets.Add(&It->WaterExits);
	}
	for (TActorIterator<AFTWaterHolder> It(World); It; ++It)
	{
		ExitSets.Add(&It->WaterExits);
	}
	for (const TArray<FFTWaterExitRow>* Exits : ExitSets)
	{
		int32 OnMesh = 0;
		for (const FFTWaterExitRow& Row : *Exits)
		{
			const ftcore::WaterExit Exit = Row.ToExit();
			const FVector TopAt(Exit.top.x * 100.0, Exit.top.y * 100.0, Exit.topZ * 100.0);
			FNavLocation OnNav;
			const bool bOn = Nav->ProjectPointToNavigation(TopAt, OnNav, FVector(60.0, 60.0, 75.0), NavData);
			OnMesh += bOn ? 1 : 0;
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: water: way out (%s) top (%.2f, %.2f, %.2f): %s."),
				Exit.kind == ftcore::WaterExitKind::Ladder ? TEXT("ladder") : TEXT("steps"), Exit.top.x, Exit.top.y, Exit.topZ,
				bOn ? TEXT("on the walk mesh") : TEXT("OFF the walk mesh"));
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: water: %d of %d ways out stand on the walk mesh."), OnMesh, Exits->Num());
	}
}
// The cell nulls' proof: every print above counts nulls added, and would read the same if none removed
// any walk mesh. Each swim cell's centre, projected to the walk mesh at its ground (0.25 m across, 0.75 m vertical,
// so a wade cell's mesh beside it or a deck over it isn't read): the want is none on it, per row and in total.
if (NavData && SwimCellProbes.Num() > 0)
{
	TArray<int32> OnByRow;
	TArray<int32> AllByRow;
	OnByRow.Init(0, SwimCellRows.Num());
	AllByRow.Init(0, SwimCellRows.Num());
	int32 OnTotal = 0;
	for (const FSwimCellProbe& Probe : SwimCellProbes)
	{
		FNavLocation OnNav;
		const bool bOn = Nav->ProjectPointToNavigation(Probe.At, OnNav, FVector(25.0, 25.0, 75.0), NavData);
		OnTotal += bOn ? 1 : 0;
		if (SwimCellRows.IsValidIndex(Probe.Row))
		{
			OnByRow[Probe.Row] += bOn ? 1 : 0;
			++AllByRow[Probe.Row];
		}
	}
	for (int32 R = 0; R < SwimCellRows.Num(); ++R)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: water: row %s: %d of %d swim cell centres on the walk mesh (want 0)."),
			*SwimCellRows[R], OnByRow[R], AllByRow[R]);
	}
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: water: %d of %d swim cell centres on the walk mesh after the build (want 0)."),
		OnTotal, SwimCellProbes.Num());
}
}
// The swim-in judge (ftcore/SwimIn.h), a print that fails nothing and changes nothing in the map. Each room the rooms
// table marks "swim-in" gets one gating line, under its goal (G- and the room's id): its best wall door out (a pass
// first, then the shortest swim) either "reached by swim" (a swim from the shore the entry walks to, the entry's navmesh
// island with the polys under the sea left out, through water no solid blocks, then the game's own climb onto the sill),
// with the swim's length and the played proof's start (-WorldStartAt: plan metres, the feet at the swim's draft, the
// engine's yaw facing the door), or "FAILS" with the reason. The game sets no limit on a swim at the surface (breath is
// used under water only, and there is no stamina), so no length fails. With no navmesh every marked room fails; none is
// skipped. Then one line on the marked set against the goals table: each marked room has its goal row, one line each.
FORCENOINLINE void LogSwimInDoors(const UNavigationSystemV1* Nav, const ANavigationData* NavData, const FVector& EntryAt, const double Side,
	const bool bSea, const std::vector<ftcore::GreyRoomRow>& RoomRows, const ftcore::GreyRooms& RoomsBuilt, const TArray<FGoal>& Goals,
	const FHeightField& Field, const std::vector<ftcore::WaterBody>& PlanBodies, const std::vector<ftcore::MassingBox>& Boxes,
	const std::vector<ftcore::MassingBox>& Walls, const std::vector<ftcore::RoadBuild>& RoadBuilds)
{
	TArray<int32> Marked;
	for (int32 R = 0; R < static_cast<int32>(RoomRows.size()); ++R)
	{
		const std::vector<std::string>& Scenes = RoomRows[static_cast<size_t>(R)].scenes;
		if (std::find(Scenes.begin(), Scenes.end(), std::string("swim-in")) != Scenes.end())
		{
			Marked.Add(R);
		}
	}
	if (Marked.IsEmpty())
	{
		return;
	}
	const double JudgeStart = FPlatformTime::Seconds();
	ftcore::SwimGrid Grid;
	const ftcore::MassingGround Ground{Field.Grid.GetData(), static_cast<size_t>(Field.SamplesX), static_cast<size_t>(Field.SamplesY), Field.Spacing,
		Field.OriginX, Field.OriginY};
	ftcore::swimGridInit(Grid, Ground, PlanBodies.data(), PlanBodies.size());
	// The solids: every built row but the water rows (the room pieces among them; a carved host is a proxy now), the
	// walls table's rows and the road net's solids.
	std::vector<ftcore::MassingBox> SwimSolids;
	SwimSolids.reserve(Boxes.size() + Walls.size());
	for (const ftcore::MassingBox& Box : Boxes)
	{
		if (Box.kind != "water" && ftcore::massingBuilt(ftcore::massingRole(Box)))
		{
			SwimSolids.push_back(Box);
		}
	}
	SwimSolids.insert(SwimSolids.end(), Walls.begin(), Walls.end());
	for (const ftcore::RoadBuild& RoadBuilt : RoadBuilds)
	{
		for (const ftcore::RoadSolid& RoadPiece : RoadBuilt.solids)
		{
			SwimSolids.push_back(RoadPiece.box);
		}
	}
	ftcore::SwimCapsule Capsule;
	Capsule.radius = AFTExploreCharacter::CapsuleRadius * 0.01;
	Capsule.half = AFTExploreCharacter::CapsuleHalfHeight * 0.01;
	ftcore::swimGridBlock(Grid, SwimSolids.data(), SwimSolids.size(), Capsule);
	FString ShoreWhy;
	const ARecastNavMesh* Recast = Cast<ARecastNavMesh>(NavData);
	if (!Nav || !Recast)
	{
		ShoreWhy = TEXT("no navmesh");
	}
	else
	{
		const auto PlanOf = [Side](const FVector& At) { return ftcore::MassingVec{At.X / 100.0 + Side * 0.5, Side * 0.5 - At.Y / 100.0, At.Z / 100.0}; };
		FFTNavIslands Islands;
		FTGatherNavIslands(*Recast, PlanOf, bSea ? 0.0 : ftcore::kNoSea, Islands);
		FNavLocation On;
		const uint32* Home = Nav->ProjectPointToNavigation(EntryAt, On, kNavProjectExtent, Recast) ? Islands.IndexOf.Find(On.NodeRef) : nullptr;
		if (!Home || *Home >= Islands.Set.islandOf.size())
		{
			ShoreWhy = TEXT("the entry is not on the navmesh");
		}
		else
		{
			ftcore::swimGridShore(Grid, Islands.Corners.data(), Islands.Corners.size(), Islands.Polys.data(), Islands.Set.islandOf.data(),
				Islands.Polys.size(), Islands.Set.islandOf[*Home]);
		}
	}
	ftcore::swimGridReach(Grid);
	const FString ShorePart = ShoreWhy.IsEmpty() ? FString() : FString::Printf(TEXT(" (%s)"), *ShoreWhy);
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: swim-in: the grid %d x %d at %.2f m: %d water cells, %d of them blocked by %d solids, "
		"%d shore cells on the entry's island%s, %d seeds, %d cells reached; the capsule %.2f by %.2f m; %.1f s."), static_cast<int32>(Grid.nx),
		static_cast<int32>(Grid.ny), Grid.step, static_cast<int32>(Grid.waterCells), static_cast<int32>(Grid.blockedCells),
		static_cast<int32>(SwimSolids.size()), static_cast<int32>(Grid.shoreCells), *ShorePart,
		static_cast<int32>(Grid.seeds), static_cast<int32>(Grid.reached), Capsule.radius, Capsule.half, FPlatformTime::Seconds() - JudgeStart);
	int32 Passed = 0, WithGoal = 0;
	for (const int32 R : Marked)
	{
		const ftcore::GreyRoomRow& Row = RoomRows[static_cast<size_t>(R)];
		const FString Room = Utf8(Row.room);
		const FString GoalId = TEXT("G-") + Room;
		const bool bGoal = Goals.ContainsByPredicate([&GoalId](const FGoal& Goal) { return Goal.Id == GoalId; });
		WithGoal += bGoal ? 1 : 0;
		const FString Head = FString::Printf(TEXT("FTBuildMassingWorld: swim-in: goal %s (room %s%s)"), *GoalId, *Room,
			bGoal ? TEXT("") : TEXT(", no goal row names it"));
		const ftcore::GreyRoomPlan* Plan = static_cast<size_t>(R) < RoomsBuilt.plans.size() ? &RoomsBuilt.plans[static_cast<size_t>(R)] : nullptr;
		FString Why;
		if (!ShoreWhy.IsEmpty())
		{
			Why = ShoreWhy;
		}
		else if (!Plan || (Plan->fate != ftcore::GreyRoomFate::Carved && Plan->fate != ftcore::GreyRoomFate::Shell))
		{
			Why = TEXT("the room does not stand");
		}
		else if (Plan->doorsOut.empty())
		{
			Why = TEXT("no wall door of it leads out");
		}
		if (!Why.IsEmpty())
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("%s: FAILS: %s."), *Head, *Why);
			continue;
		}
		size_t Best = 0;
		ftcore::SwimInVerdict Verdict;
		for (size_t D = 0; D < Plan->doorsOut.size(); ++D)
		{
			const ftcore::SwimInVerdict Try = ftcore::swimInJudgeDoor(Grid, Plan->doorsOut[D], Plan->floor, Plan->top, Capsule);
			// A door that passes beats one that fails; of two that pass, one with a proof start; then the shorter swim.
			const bool bBetter = D == 0 || (Try.pass && !Verdict.pass) || (Try.pass && Verdict.pass && Try.startOpen && !Verdict.startOpen) ||
				(Try.pass == Verdict.pass && (!Try.pass || Try.startOpen == Verdict.startOpen) && Try.reached &&
					(!Verdict.reached || Try.length < Verdict.length));
			if (bBetter)
			{
				Verdict = Try;
				Best = D;
			}
		}
		const ftcore::GreyDoorOut& Door = Plan->doorsOut[Best];
		const FString DoorText = FString::Printf(TEXT("door %d of %d at (%.2f, %.2f) facing (%.2f, %.2f), %.2f m wide, sill %.2f, head %.2f, passage %.2f m"),
			static_cast<int32>(Best + 1), static_cast<int32>(Plan->doorsOut.size()), Door.x, Door.y, Door.nx, Door.ny, Door.width, Door.sill, Door.head,
			Door.depth);
		// Why no start was taken: no clear line at all, the longest too short, or long enough only past the climb's angle.
		const FString MissText = Verdict.startMiss == ftcore::SwimInStartMiss::Short
			? FString::Printf(TEXT("%s: the best only %.1f m (at least %.0f), %.1f deg off the door's normal"),
				ANSI_TO_TCHAR(ftcore::swimInStartMissName(Verdict.startMiss)), Verdict.startBest, ftcore::kSwimInStartLeast, Verdict.startBestAngle)
			: Verdict.startMiss == ftcore::SwimInStartMiss::Slant
			? FString::Printf(TEXT("%s: the best %.1f m is %.1f deg off the door's normal (at most %.1f)"),
				ANSI_TO_TCHAR(ftcore::swimInStartMissName(Verdict.startMiss)), Verdict.startBest, Verdict.startBestAngle, Verdict.startAngleMost)
			: FString(ANSI_TO_TCHAR(ftcore::swimInStartMissName(Verdict.startMiss)));
		const FString StartText = Verdict.startOpen && Verdict.startKind != ftcore::SwimInStartKind::Straight
			? FString::Printf(TEXT("the proof's start %s, a straight swim of %.1f m: -WorldStartAt=%.2f,%.2f,%.2f,%.1f (open water the swim reaches; %.1f deg off the door's normal, the climb's angle %.1f; the straight point %.0f m out is not open: %s)"),
				ANSI_TO_TCHAR(ftcore::swimInStartKindName(Verdict.startKind)), Verdict.startSwim, Verdict.startX, Verdict.startY, Verdict.startFeet,
				ftcore::massingEngineYaw(Verdict.startYaw), Verdict.startAngle, Verdict.startAngleMost, ftcore::kSwimInStartOut, ANSI_TO_TCHAR(Verdict.startWhy))
			: Verdict.startOpen
			? FString::Printf(TEXT("the proof's start %.0f m out: -WorldStartAt=%.2f,%.2f,%.2f,%.1f (open water the swim reaches, straight to the door; 0.0 deg off the door's normal, the climb's angle %.1f)"),
				ftcore::kSwimInStartOut, Verdict.startX, Verdict.startY, Verdict.startFeet, ftcore::massingEngineYaw(Verdict.startYaw), Verdict.startAngleMost)
			: FString::Printf(TEXT("the proof's start %.0f m out at (%.2f, %.2f) is not open: %s; no other start: %s"), ftcore::kSwimInStartOut,
				Verdict.startX, Verdict.startY, ANSI_TO_TCHAR(Verdict.startWhy), *MissText);
		if (Verdict.pass && bGoal && Verdict.startOpen)
		{
			++Passed;
			UE_LOG(LogForgottenThird, Display, TEXT("%s: reached by swim, %.1f m from the shore (the water at %.2f, the front at (%.2f, %.2f)); climbed out "
				"by the game's climb: the sill %.2f m over the feet (%s), onto %.2f, %.2f m past the face, %.2f m over the standing capsule; %s; %s."), *Head,
				Verdict.length, Verdict.level, Verdict.frontX, Verdict.frontY, Verdict.sillOverFeet, ANSI_TO_TCHAR(ftcore::waterExitClassName(Verdict.way)),
				Verdict.climbTop, Verdict.climbPast, Verdict.headroom, *DoorText, *StartText);
			continue;
		}
		const FString Reached = Verdict.reached
			? FString::Printf(TEXT(" (%.1f m swum to the front at (%.2f, %.2f), the water at %.2f, the sill %.2f m over the feet, %s)"), Verdict.length,
				Verdict.frontX, Verdict.frontY, Verdict.level, Verdict.sillOverFeet, ANSI_TO_TCHAR(ftcore::waterExitClassName(Verdict.way)))
			: FString();
		UE_LOG(LogForgottenThird, Warning, TEXT("%s: FAILS: %s%s; %s; %s."), *Head,
			!Verdict.pass ? ANSI_TO_TCHAR(ftcore::swimInFailName(Verdict.fail)) : !bGoal ? TEXT("no goal row names it") : TEXT("no proof start"), *Reached,
			*DoorText, *StartText);
	}
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: swim-in: %d rooms marked swim-in, %d of them with their goal row, one line each: %d "
		"reached by swim and climbed, %d fail; the marked set and the goal rows %s."), Marked.Num(), WithGoal, Passed, Marked.Num() - Passed,
		WithGoal == Marked.Num() ? TEXT("agree") : TEXT("DIFFER"));
}

// A goal, a start or a place above the nav box's top (on a roof) gets a box of its own round its walk, so the navmesh is
// built under it (ftcore::massingNavHighBox): a goal with its own start, a place with its spawn. None above: no box, and the
// build is the one box it was before. Each box is printed, then the count and the highest top.
void HighNavBounds(UWorld* World, const FActorSpawnParameters& Spawn, double Side, const ftcore::MassingNavSpan& Span,
	const TArray<FGoal>& Goals, const TArray<FDistrictPlace>& Places, TArray<ANavMeshBoundsVolume*, TInlineAllocator<8>>& Out)
{
	const double CapsuleM = 2.0 * AFTExploreCharacter::CapsuleHalfHeight / 100.0;
	double Top = Span.high;
	auto Add = [&](double AX, double AY, double AZ, double BX, double BY, double BZ)
	{
		if (!ftcore::massingNavPointAbove(Span, AZ, CapsuleM) && !ftcore::massingNavPointAbove(Span, BZ, CapsuleM))
		{
			return;
		}
		const ftcore::MassingNavBox3 B = ftcore::massingNavHighBox(AX, AY, AZ, BX, BY, BZ, ftcore::kMassingNavWallMargin, CapsuleM);
		const ftcore::MassingVec Centre =
			ftcore::massingEnginePoint(Side, (B.x0 + B.x1) * 0.5, (B.y0 + B.y1) * 0.5, (B.z0 + B.z1) * 0.5);
		Out.Add(NavBounds(World, Spawn, Cm(Centre), FVector(B.x1 - B.x0, B.y1 - B.y0, B.z1 - B.z0) * 100.0));
		Top = FMath::Max(Top, B.z1);
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: nav bounds above the top (%.1f m): plan x %.1f to %.1f, y %.1f to %.1f, z %.1f to %.1f."),
			Span.high, B.x0, B.x1, B.y0, B.y1, B.z0, B.z1);
	};
	for (const FGoal& Goal : Goals)
	{
		Add(Goal.X, Goal.Y, Goal.Z, Goal.bStart ? Goal.StartX : Goal.X, Goal.bStart ? Goal.StartY : Goal.Y,
			Goal.bStart ? Goal.StartZ : Goal.Z);
	}
	for (const FDistrictPlace& Place : Places)
	{
		Add(Place.CentreX, Place.CentreY, Place.Floor, Place.SpawnX, Place.SpawnY, Place.SpawnFloor);
	}
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: nav bounds height %.1f to %.1f m; %d boxes above the top, up to %.1f m."),
		Span.low, Span.high, Out.Num(), Top);
}

} // namespace
#endif // WITH_EDITOR

UFTBuildMassingWorldCommandlet::UFTBuildMassingWorldCommandlet()
{
	IsClient = false;
	IsEditor = true;
	IsServer = false;
	LogToConsole = true;
}

int32 UFTBuildMassingWorldCommandlet::Main(const FString& Params)
{
#if WITH_EDITOR
	UE_LOG(LogForgottenThird, Display, TEXT("%s: process working folder %s; an empty path resolves to %s."), TEXT("FTBuildMassingWorld"),
		*FPlatformProcess::GetCurrentWorkingDirectory(), *FPaths::ConvertRelativePathToFull(FString()));
	const double RunStart = FPlatformTime::Seconds();
	FString HeightFile, BoxesFile, WallsFile, GoalsFile, KitFile, DumpFile, EntryText, LookText, WorldText;
	FString TourFile, CoverageFile, ReadBackFile;
	FString MapName = TEXT("World_Massing");
	// -MeshCache=<long package path>: the sloped boxes' meshes cached there (WarmSlopedCache); -BudgetMinutes=N: past N
	// minutes the cache stops after a saved chunk and the run exits 2 before the map is touched (0: no budget). A long
	// build becomes stages of about N minutes; the stage that finds every mesh builds the map.
	FString MeshCache;
	double BudgetMinutes = 0.0;
	FParse::Value(*Params, TEXT("MeshCache="), MeshCache);
	FParse::Value(*Params, TEXT("BudgetMinutes="), BudgetMinutes);
	MeshCache.RemoveFromEnd(TEXT("/"));
	if (!MeshCache.IsEmpty() && (!MeshCache.StartsWith(TEXT("/Game/")) || !FPackageName::IsValidLongPackageName(MeshCache / TEXT("SM_MC_0"))))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -MeshCache=%s isn't a /Game/ package path."), *MeshCache);
		return 1;
	}
	FParse::Value(*Params, TEXT("Height="), HeightFile);
	FParse::Value(*Params, TEXT("Boxes="), BoxesFile);
	FParse::Value(*Params, TEXT("Walls="), WallsFile);
	FParse::Value(*Params, TEXT("Goals="), GoalsFile);
	// -NavDump=x0,y0,x1,y1[,z0,z1] (plan m): LogNavDump's box, read now so a bad one stops before anything is built.
	FString NavDumpText;
	ftcore::NavDumpBox NavDumpBox;
	const bool bNavDump = FParse::Value(*Params, TEXT("NavDump="), NavDumpText, false);
	if (bNavDump)
	{
		std::string Why;
		if (!ftcore::parseNavDumpBox(std::string(TCHAR_TO_UTF8(*NavDumpText)), NavDumpBox, &Why))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s (got %s)."), UTF8_TO_TCHAR(Why.c_str()), *NavDumpText);
			return 1;
		}
	}
	// -ReachNodes=<n>: the reach check's path search budget, 1 to the engine's 65535 search nodes (ftcore/NavDump.h); when
	// not given, 32768, as every run before it. Read now so a bad one stops before anything is built.
	uint32 ReachNodes = ftcore::kReachSearchNodesDefault;
	FString ReachNodesText;
	if (FParse::Value(*Params, TEXT("ReachNodes="), ReachNodesText, false))
	{
		std::string Why;
		std::uint32_t Given = 0;
		if (!ftcore::parseReachSearchNodes(std::string(TCHAR_TO_UTF8(*ReachNodesText)), Given, &Why))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s (got %s)."), UTF8_TO_TCHAR(Why.c_str()), *ReachNodesText);
			return 1;
		}
		ReachNodes = Given;
	}
	FParse::Value(*Params, TEXT("Kit="), KitFile);
	// -ClockTower=<box id>: an AFTClockTower stands on that box's centre and bottom (hide its boxes with kit "none"
	// rows), turned -ClockTowerTurn degrees (engine yaw; 0: its door faces the engine's +Y), wearing -ClockMeshes=<tower
	// path>;<hour hand path>;<minute hand path>, its dials -ClockDial=<height m>,<out m> from its centre.
	// -Pieces=<csv>: finished meshes placed as they are (asset, x, y, z (empty: the ground), turn (engine yaw), kind
	// solid|walk|none).
	FString ClockBox, ClockMeshes, ClockDialText, PiecesFile;
	double ClockTurn = 0.0;
	FParse::Value(*Params, TEXT("ClockTower="), ClockBox);
	FParse::Value(*Params, TEXT("ClockTowerTurn="), ClockTurn);
	FParse::Value(*Params, TEXT("ClockMeshes="), ClockMeshes, false);
	FParse::Value(*Params, TEXT("ClockDial="), ClockDialText, false);
	FParse::Value(*Params, TEXT("Pieces="), PiecesFile);
	FParse::Value(*Params, TEXT("Dump="), DumpFile);
	FParse::Value(*Params, TEXT("Tour="), TourFile);
	FParse::Value(*Params, TEXT("Coverage="), CoverageFile);
	FParse::Value(*Params, TEXT("ReadBack="), ReadBackFile);
	// The separator flag is off so "x,y,z" keeps its commas.
	FParse::Value(*Params, TEXT("Entry="), EntryText, false);
	FParse::Value(*Params, TEXT("Look="), LookText, false);
	FParse::Value(*Params, TEXT("Map="), MapName);
	// -Grey: a plain grey test map of the layout (ftcore/Greybox.h). Each built box wears one flat colour by role (ground,
	// building and landmark greys, one colour for anything entered or climbed; walls-table rows stay hidden colliders),
	// sloped rows are their own meshes as always, and a 1.8 m figure stands 0.5 m outside every entry for scale.
	// -Landmarks=<file> and -Enterables=<file> (one box id a line) mark boxes by hand; -Slice=<x0,y0,x1,y1> (plan m)
	// builds only the boxes whose centre is inside (edge included); -Entries=<csv> (id, x, y, z, facing) places the
	// figures. It writes only a map named World_Grey_<name> or World_Sol_Still_<name>, given with -Map= (never the
	// strip's), and refuses the dressing switches listed below (kit, props, roads, roofs, plinths, lots, interiors, the
	// hero corner, the look): both are checked here, before anything is read, loaded or set aside. The ground wears the
	// ground grey; the sea, sky and hidden walls are as always.
	const bool bGrey = FParse::Param(*Params, TEXT("Grey"));
	std::vector<std::string> GreyLandmarks, GreyEnterables, GreyEntryIds;
	std::vector<ftcore::GreyEntry> GreyEntries;
	ftcore::GreyBounds GreySlice;
	bool bGreySlice = false;
	// -Rooms=<csv> (with -Grey only): the story rooms, carved into their host boxes or drawn as shells (ftcore/GreyRoom.h),
	// each lit by a movable point light under its ceiling. Read and parsed here; built against the boxes once they load.
	FString GreyRoomsFile;
	std::vector<ftcore::GreyRoomRow> GreyRoomRows;
	FParse::Value(*Params, TEXT("Rooms="), GreyRoomsFile);
	if (!GreyRoomsFile.IsEmpty() && !bGrey)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Rooms= is read with -Grey only; nothing built."));
		return 1;
	}
	if (!GreyRoomsFile.IsEmpty())
	{
		if (!LoadGreyRooms(GreyRoomsFile, GreyRoomRows))
		{
			return 1;
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -Rooms: %s: %d rows read."), *GreyRoomsFile, static_cast<int32>(GreyRoomRows.size()));
	}
	// -GroundCut=host|cells|inside (with -Rooms only) and -GroundCutOut=<r16>: read by ReadGroundCutSwitches, cut by ApplyGroundCut.
	FString GroundCutText;
	FString GroundCutOut;
	ftcore::GreyCutReach GroundCutReach = ftcore::GreyCutReach::CellsInHost;
	if (!ReadGroundCutSwitches(Params, !GreyRoomsFile.IsEmpty(), GroundCutText, GroundCutOut, GroundCutReach))
	{
		return 1;
	}
	const bool bGroundCut = !GroundCutText.IsEmpty();
	if (bGrey)
	{
		FString GivenMap;
		if (!FParse::Value(*Params, TEXT("Map="), GivenMap) || !ftcore::greyMapNameOk(std::string(TCHAR_TO_UTF8(*GivenMap))))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Grey writes only a map named World_Grey_<name> or World_Sol_Still_<name>, "
				"given with -Map= (got '%s'); nothing built."), *GivenMap);
			return 1;
		}
		const TCHAR* const DressParams[] = {TEXT("Surfaces"), TEXT("Windows"), TEXT("FacadeR5"), TEXT("Kerbs"), TEXT("Quay"), TEXT("Roofs"),
			TEXT("RoofLayouts"), TEXT("RoofScatter"), TEXT("StandIns"), TEXT("NightLamps"), TEXT("HeroCorner"), TEXT("HeroSubLevel"),
			TEXT("HeroCornerOnly"), TEXT("Plinths"), TEXT("FloatFix"), TEXT("DeckPosts"), TEXT("Footways"), TEXT("Vehicles"), TEXT("CanalLip"),
			TEXT("CanalOpenings")};
		const TCHAR* const DressValues[] = {TEXT("Kit="), TEXT("Pieces="), TEXT("ClockTower="), TEXT("Props="), TEXT("PropStreets="), TEXT("Frontage="),
			TEXT("Streets="), TEXT("Lots="), TEXT("Interiors="), TEXT("Roads="), TEXT("RoadDoors="), TEXT("LaneLamps="), TEXT("RoofHut="),
			TEXT("SeaSlip="), TEXT("FloatEave="), TEXT("Lawn=")};
		FString Refused;
		for (const TCHAR* Name : DressParams)
		{
			if (FParse::Param(*Params, Name))
			{
				Refused += FString::Printf(TEXT(" -%s"), Name);
			}
		}
		for (const TCHAR* Name : DressValues)
		{
			FString Value;
			if (FParse::Value(*Params, Name, Value) && !Value.IsEmpty())
			{
				Refused += FString::Printf(TEXT(" -%s"), Name);
			}
		}
		if (!Refused.IsEmpty())
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Grey builds plain greys; refused:%s. Nothing built."), *Refused);
			return 1;
		}
		FString LandmarksFile, EnterablesFile, EntriesFile, SliceText;
		FParse::Value(*Params, TEXT("Landmarks="), LandmarksFile);
		FParse::Value(*Params, TEXT("Enterables="), EnterablesFile);
		FParse::Value(*Params, TEXT("Entries="), EntriesFile);
		if (!LoadGreyIds(LandmarksFile, GreyLandmarks) || !LoadGreyIds(EnterablesFile, GreyEnterables) ||
			!LoadGreyEntries(EntriesFile, GreyEntryIds, GreyEntries))
		{
			return 1;
		}
		if (FParse::Value(*Params, TEXT("Slice="), SliceText, false))
		{
			double S[4] = {};
			if (!ParsePoint(SliceText, 4, S) || S[0] > S[2] || S[1] > S[3])
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Slice=%s: want x0,y0,x1,y1 with x0 <= x1 and y0 <= y1 (plan m)."), *SliceText);
				return 1;
			}
			GreySlice = ftcore::GreyBounds{S[0], S[1], S[2], S[3]};
			bGreySlice = true;
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -Grey: map %s; %d landmark ids, %d enterable ids, %d entries; %s."), *MapName,
			static_cast<int32>(GreyLandmarks.size()), static_cast<int32>(GreyEnterables.size()), static_cast<int32>(GreyEntries.size()),
			bGreySlice ? *FString::Printf(TEXT("slice x %.1f to %.1f, y %.1f to %.1f"), GreySlice.x0, GreySlice.x1, GreySlice.y0, GreySlice.y1)
					   : TEXT("every box"));
	}
	const ftcore::GreyMarks GreyMarksIn{&GreyLandmarks, &GreyEnterables};
	FParse::Value(*Params, TEXT("World="), WorldText);
	// -HeroCornerOnly: the hero corner's sub-level alone (see -HeroSubLevel below); the strip's stages are off.
	const bool bHeroOnly = FParse::Param(*Params, TEXT("HeroCornerOnly"));
	double Side = 1000.0;
	FParse::Value(*Params, TEXT("Side="), Side);
	double SeaWest = 0.0;
	const bool bSea = FParse::Value(*Params, TEXT("Sea="), SeaWest) && !bHeroOnly;
	const bool bNav = !FParse::Param(*Params, TEXT("NoNav")) && !bHeroOnly;
	const bool bStrict = FParse::Param(*Params, TEXT("Strict"));
	// The reach check on the saved map as it stands: nothing is built, rebuilt or saved.
	const bool bLoad = FParse::Param(*Params, TEXT("Load"));
	// -Surfaces: the photographed look (see PrepareLook); -Streets is its road table and means nothing without it.
	const bool bSurfaces = FParse::Param(*Params, TEXT("Surfaces"));
	FString StreetsFile;
	FParse::Value(*Params, TEXT("Streets="), StreetsFile);
	// -Props: street furniture along -PropStreets (or -Streets when it isn't given).
	FString PropsFile, PropStreetsFile;
	FParse::Value(*Params, TEXT("Props="), PropsFile);
	FParse::Value(*Params, TEXT("PropStreets="), PropStreetsFile);
	if (PropStreetsFile.IsEmpty())
	{
		PropStreetsFile = StreetsFile;
	}
	if (!StreetTablesAgreeOnFoot(StreetsFile, PropStreetsFile))
	{
		return 1;
	}
	// -Frontage: pieces against the buildings' faces, by the kinds of the -PropStreets streets they front. -Kerbs: kerbs
	// along the pavements of -Streets (or -PropStreets). -Quay: the quays' rail, posts and bollards, with -QuayLamp's prop
	// rule as their lamps. -Roofs: rails and clutter on the buildings' flat tops. -PropLine: a prop standing further (m)
	// from every kerb and frontage line is logged.
	FString FrontFile, QuayLampId;
	FParse::Value(*Params, TEXT("Frontage="), FrontFile);
	FParse::Value(*Params, TEXT("QuayLamp="), QuayLampId);
	const bool bKerbs = FParse::Param(*Params, TEXT("Kerbs")) && !bHeroOnly;
	const bool bQuay = FParse::Param(*Params, TEXT("Quay")) && !bHeroOnly;
	const bool bRoofs = FParse::Param(*Params, TEXT("Roofs")) && !bHeroOnly;
	// -StandIns: a crane or boat box (a placeholder no kit mesh replaces yet) is built as a frame of steel boxes, legs,
	// boom and ties or a hull and cabin (ftcore::massingStandIn), in place of one solid.
	const bool bStandIns = FParse::Param(*Params, TEXT("StandIns")) && !bHeroOnly;
	// -NightLamps: a light point under the head of every TQ-04 lamp placed (kit, props, quay) and a lens instance on the
	// head (tagged FTScene::NightLampHeadTag); and with -Windows a spill point out of each shopfront: data in the map's
	// AFTNightLights, which the runtime's lamp pool lights at night.
	const bool bNightLamps = FParse::Param(*Params, TEXT("NightLamps"));
	// -HeroCorner: the hero corner's step 1 (ftcore/HeroCorner.h): five shop bays appended to the boxes, fronting the lane
	// on their west faces (lit 1, 3 and 4), the lane's granite setts, the eave, the lanterns and strings from
	// Content/Props/HeroCorner when imported, and a lamp slot at half a street lamp under each string's middle.
	//
	// The corner as a sub-level, so it rebuilds alone in minutes (two runs of this commandlet, the same flags but these):
	// -HeroSubLevel (the strip's run): the corner's layout holds (street lamps, masts and props kept out of it) and its
	// bays stand as hidden colliders only (the navmesh goes round them); the map streams in <Map>_HeroCorner, always
	// loaded. -HeroCornerOnly (the corner's run): the map is <Map>_HeroCorner and holds the corner alone: its bays (kit
	// lots), setts, eaves, lanterns, cables and its own night lights; no ground, sky, roads, props, navmesh or director.
	// Both imply -HeroCorner (the stand-ins read the flag from the command line, so pass it too). -HeroLampScale=<x>
	// and -HeroShopScale=<x> scale the corner's lamp and shop slot gains (default 1); -HeroShopIn=<m>, -HeroShopUp=<m> and
	// -HeroShopPitch=<deg> move and aim the lit rooms' shop slots, -HeroLanternGlow=<x> sets the lantern paper's strength
	// (the spec's by default), so the corner's lighting tunes without a compile. FTBuildLots reads the rooms' own glow.
	// More of them below (-HeroStringGain .. -HeroLanternBase).
	const bool bHeroSubLevel = FParse::Param(*Params, TEXT("HeroSubLevel"));
	const bool bHeroCorner = FParse::Param(*Params, TEXT("HeroCorner")) || bHeroSubLevel || bHeroOnly;
	const bool bHeroContent = bHeroCorner && !bHeroSubLevel;
	float HeroLampScale = 1.f, HeroShopScale = 1.f;
	FParse::Value(*Params, TEXT("HeroLampScale="), HeroLampScale);
	FParse::Value(*Params, TEXT("HeroShopScale="), HeroShopScale);
	ftcore::HeroCornerSpec HeroTune;
	FParse::Value(*Params, TEXT("HeroShopIn="), HeroTune.shopLightIn);
	FParse::Value(*Params, TEXT("HeroShopUp="), HeroTune.shopLightUp);
	FParse::Value(*Params, TEXT("HeroShopPitch="), HeroTune.shopLightPitch);
	FParse::Value(*Params, TEXT("HeroLanternGlow="), HeroTune.lanternGlow);
	// Tune 2's own (2026-11-16): -HeroStringGain, -HeroPairGain, -HeroEntranceGain set each kind of lamp slot's gain (the
	// spec's by default; -HeroLampScale still scales all of them), -HeroLanternScale the glazed bays' lanterns' scale (the
	// mesh is 0.6 m tall, so 1.25 is 0.75 m), -HeroLanternColour=<r,g,b> and -HeroLanternBase=<r,g,b> the paper's glow and
	// its unlit colour. FTBuildLots reads -HeroNorenTint and -HeroNorenBand.
	FParse::Value(*Params, TEXT("HeroStringGain="), HeroTune.stringLampGain);
	FParse::Value(*Params, TEXT("HeroPairGain="), HeroTune.pairLampGain);
	FParse::Value(*Params, TEXT("HeroEntranceGain="), HeroTune.entranceLampGain);
	FParse::Value(*Params, TEXT("HeroLanternScale="), HeroTune.largeScale);
	const auto ParseRgb = [&Params](const TCHAR* Key, float (&Rgb)[3])
	{
		FString Text;
		TArray<FString> Parts;
		if (FParse::Value(*Params, Key, Text, false) && Text.ParseIntoArray(Parts, TEXT(","), true) == 3)
		{
			for (int32 K = 0; K < 3; ++K)
			{
				Rgb[K] = FMath::Clamp(FCString::Atof(*Parts[K]), 0.f, 4.f);
			}
		}
	};
	ParseRgb(TEXT("HeroLanternColour="), HeroTune.lanternColour);
	ParseRgb(TEXT("HeroLanternBase="), HeroTune.lanternBase);
	HeroTune.largeScale = FMath::Clamp(HeroTune.largeScale, 0.5, 2.0);
	// Tune 3's own (2026-11-16): -HeroShopBack=<bays> (1-based, comma list: 4 is the glazed bay) gives those lit bays a
	// second shop slot facing into the room near level (ftcore::heroCornerShopSlots), at -HeroShopBackIn=<m>,
	// -HeroShopBackUp=<m>, -HeroShopBackPitch=<deg> and -HeroShopBackGain=<x> (times -HeroShopScale); none by default.
	{
		FString Back;
		TArray<FString> Bays;
		if (FParse::Value(*Params, TEXT("HeroShopBack="), Back, false) && Back.ParseIntoArray(Bays, TEXT(","), true) > 0)
		{
			for (const FString& Bay : Bays)
			{
				const int32 B = FCString::Atoi(*Bay) - 1;
				if (B >= 0 && B < ftcore::kHeroBays)
				{
					HeroTune.shopBack[B] = true;
				}
			}
		}
	}
	// Direction B (2026-11-17): -HeroLitBays=<bays> (1-based, comma list) lights exactly those bays: each a real room,
	// its front key, its shop slot and a lantern pair; the others are shutters. The spec's 1,3,4 by default.
	{
		FString Lit;
		TArray<FString> Bays;
		if (FParse::Value(*Params, TEXT("HeroLitBays="), Lit, false) && Lit.ParseIntoArray(Bays, TEXT(","), true) > 0)
		{
			for (int32 B = 0; B < ftcore::kHeroBays; ++B)
			{
				HeroTune.bayLit[B] = false;
			}
			for (const FString& Bay : Bays)
			{
				const int32 B = FCString::Atoi(*Bay) - 1;
				if (B >= 0 && B < ftcore::kHeroBays)
				{
					HeroTune.bayLit[B] = true;
				}
			}
		}
	}
	FParse::Value(*Params, TEXT("HeroShopBackIn="), HeroTune.shopBackIn);
	FParse::Value(*Params, TEXT("HeroShopBackUp="), HeroTune.shopBackUp);
	FParse::Value(*Params, TEXT("HeroShopBackPitch="), HeroTune.shopBackPitch);
	FParse::Value(*Params, TEXT("HeroShopBackGain="), HeroTune.shopBackGain);
	// The lantern paper's shape of light (M_NightLamp's LampEdge, LampEdgePower, LampRibs, LampRibWidth; the defaults are
	// tune 3's, edge 0.6 power 2, width 0.2; ribs 0 since step 2, whose lanterns carry 14 to 18 real ribs of their own;
	// 0 edge and 0 ribs are the flat glow): -HeroLanternEdge=<0..1> darkens the body toward its silhouette
	// by (1 - N.V)^-HeroLanternEdgePow=<p>, -HeroLanternRibs=<0..1> darkens the bamboo ribs (-HeroLanternRibPitch=<m> apart on
	// the 0.6 m lantern, scaled to each mesh's height; 0.04 sits on the mesh's own ridges; -HeroLanternRibWidth=<0..1> of
	// that pitch wide), faded out as a rib nears two pixels.
	float HeroLanternEdge = 0.6f, HeroLanternEdgePow = 2.f, HeroLanternRibs = 0.f, HeroLanternRibPitch = 0.04f, HeroLanternRibWidth = 0.2f;
	FParse::Value(*Params, TEXT("HeroLanternEdge="), HeroLanternEdge);
	FParse::Value(*Params, TEXT("HeroLanternEdgePow="), HeroLanternEdgePow);
	FParse::Value(*Params, TEXT("HeroLanternRibs="), HeroLanternRibs);
	FParse::Value(*Params, TEXT("HeroLanternRibPitch="), HeroLanternRibPitch);
	FParse::Value(*Params, TEXT("HeroLanternRibWidth="), HeroLanternRibWidth);
	HeroLanternEdge = FMath::Clamp(HeroLanternEdge, 0.f, 1.f);
	HeroLanternEdgePow = FMath::Clamp(HeroLanternEdgePow, 0.25f, 8.f);
	HeroLanternRibs = FMath::Clamp(HeroLanternRibs, 0.f, 1.f);
	HeroLanternRibPitch = FMath::Clamp(HeroLanternRibPitch, 0.005f, 0.5f);
	HeroLanternRibWidth = FMath::Clamp(HeroLanternRibWidth, 0.02f, 0.9f);
	if (bHeroSubLevel && bHeroOnly)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -HeroSubLevel (the strip) and -HeroCornerOnly (the corner) are two runs."));
		return 1;
	}
	// -Interiors=hero (promotion 83 slice, INTERIORS_PLAN.md): the hero corner's lit bays become enterable rooms
	// (ftcore::heroCornerRooms, interiorRoomPlan). The strip's run lays each room's shell and walk floor as hidden
	// colliders in the bay's single -COL box's stead, so the navmesh runs in through the door; the corner's run lays
	// the visible shell and linings and places the bay's front NoCollide. Both runs read the same Core plan.
	FString InteriorsArg;
	FParse::Value(*Params, TEXT("Interiors="), InteriorsArg);
	const bool bInteriors = InteriorsArg.Equals(TEXT("hero"), ESearchCase::IgnoreCase);
	if (!InteriorsArg.IsEmpty() && !bInteriors)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Interiors=%s: only -Interiors=hero is built yet (the slice)."), *InteriorsArg);
		return 1;
	}
	if (bInteriors && !bHeroSubLevel && !bHeroOnly)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Interiors=hero needs -HeroSubLevel (the strip's run) or -HeroCornerOnly (the corner's)."));
		return 1;
	}
	// A hero strip bakes the corner inline only on purpose: the 09:16 Strip lacked -HeroSubLevel and every walk after it
	// showed a default corner, not the built sub-level. -InlineCorner says the inline corner is wanted.
	if (bHeroCorner && !bHeroSubLevel && !bHeroOnly && !FParse::Param(*Params, TEXT("InlineCorner")))
	{
		UE_LOG(LogForgottenThird, Error,
		       TEXT("FTBuildMassingWorld: -HeroCorner without -HeroSubLevel bakes an inline default corner; pass -HeroSubLevel (or -InlineCorner on purpose)."));
		return 1;
	}
	if (bHeroOnly)
	{
		// Everything but the corner left out: the strip's run builds it.
		WallsFile.Empty();
		GoalsFile.Empty();
		KitFile.Empty();
		TourFile.Empty();
		CoverageFile.Empty();
		ReadBackFile.Empty();
		WorldText.Empty();
		LookText.Empty();
		ClockBox.Empty();
		PiecesFile.Empty();
		PropsFile.Empty();
		FrontFile.Empty();
		QuayLampId.Empty();
		MeshCache.Empty();
		MapName += kHeroSubLevelSuffix;
	}
	const FString HeroSubLevelPath = FString::Printf(TEXT("/Game/Maps/%s%s"), *MapName, bHeroOnly ? TEXT("") : kHeroSubLevelSuffix);
	ftcore::HeroCornerLayout Hero;
	size_t HeroFirst = 0;
	// Round 5 roads (FTBuildRoads.h): -Roads=<csv>, -Vehicles, -RoadDoors=<csv>, -LaneLamps=x0,y0,x1,y1, -RoadSeed=<n>.
	const FTBuildRoads::FOptions RoadOptions = bHeroOnly ? FTBuildRoads::FOptions() : FTBuildRoads::ParseOptions(*Params);
	// -Frontage keeps its ground pieces off the -RoadDoors doors; without that table it would keep no door clear, so it
	// needs one, or -FrontageNoDoors to say the build has no doors on purpose.
	if (!FrontFile.IsEmpty() && RoadOptions.DoorsFile.IsEmpty() && !FParse::Param(*Params, TEXT("FrontageNoDoors")))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Frontage needs -RoadDoors=<csv> (its pieces keep clear of the doors), or -FrontageNoDoors."));
		return 1;
	}
	std::vector<ftcore::RoadSpec> RoadSpecs;
	std::vector<ftcore::RoadBuild> RoadBuilds;
	// -Windows: the building boxes wear the window master's instances (FTBuildSurfaces -Windows), each box's seed, street
	// faces and street floors in its custom primitive data. Needs -Surfaces.
	const bool bWindows = FParse::Param(*Params, TEXT("Windows"));
	// Round 5. -FacadeR5: with -Windows, each box's window type, wall tint and roof finish for the r5 master (SetFacadeR5Data).
	// -RoofLayouts: with -Roofs, one of ftcore::MassingRoofLayout's seven layouts a roof (huts, sheds, laundry, unit farms).
	const bool bFacadeR5 = FParse::Param(*Params, TEXT("FacadeR5"));
	const bool bRoofLayouts = FParse::Param(*Params, TEXT("RoofLayouts"));
	// Round 6 (FTRoofDress.h): -RoofScatter, -RoofHut=<mesh>, -RoofHutTurn=<deg>.
	const FTRoofDress::FOptions RoofDressOptions = FTRoofDress::ParseOptions(*Params);
	double PropLine = 3.0;
	FParse::Value(*Params, TEXT("PropLine="), PropLine);
	// -LanePave=<m> and -HillRock=<m>: see kLookLaneRoadIds. Both need -Surfaces.
	double LanePaveUpTo = 0.0, HillRockM = 0.0;
	FParse::Value(*Params, TEXT("LanePave="), LanePaveUpTo);
	FParse::Value(*Params, TEXT("HillRock="), HillRockM);
	const FString KerbStreetsFile = StreetsFile.IsEmpty() ? PropStreetsFile : StreetsFile;
	// Street sections (ftcore::massingStreetSections) on the road mask's and the kerbs' streets; -PropStreets keeps its
	// own. -SharedUpTo=<m>: a street no wider is a shared surface, paved wall to wall with no kerb (a kerbed street's kerb
	// runs on past its mouth). -KerbBand=<from>,<to>,<share>: a street from..to m wide with no pavements takes share of
	// its width as each pavement, so -Kerbs lines its carriageway.
	ftcore::MassingStreetSections Sections;
	FParse::Value(*Params, TEXT("SharedUpTo="), Sections.sharedUpTo);
	FString KerbBandText;
	if (FParse::Value(*Params, TEXT("KerbBand="), KerbBandText, false))
	{
		double Band[3] = {0.0, 0.0, 0.0};
		if (!ParsePoint(KerbBandText, 3, Band) || !(Band[2] > 0.0 && Band[2] < 0.5) || Band[1] < Band[0])
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -KerbBand=<from>,<to>,<share> takes two widths (m) and a share over 0 and "
				"under 0.5; got '%s'."), *KerbBandText);
			return 1;
		}
		Sections.kerbFrom = Band[0];
		Sections.kerbTo = Band[1];
		Sections.pavementShare = Band[2];
	}

	double Entry[3] = {0.0, 0.0, 0.0};
	double Look[2] = {0.0, 0.0};
	const bool bLook = !LookText.IsEmpty();
	if (HeightFile.IsEmpty() || BoxesFile.IsEmpty() || !ParsePoint(EntryText, 3, Entry) || (bLook && !ParsePoint(LookText, 2, Look)) || Side <= 0.0)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: needs -Height=<json> -Boxes=<csv> -Entry=<x,y,z> (and a -Look=<x,y> and -Side "
											  "that are well formed)."));
		return 1;
	}
	if (MapName.IsEmpty() || !FName::IsValidXName(MapName, INVALID_LONGPACKAGE_CHARACTERS))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: '%s' is not a valid map name."), *MapName);
		return 1;
	}

	FHeightField Field;
	std::vector<ftcore::MassingBox> Boxes;
	std::vector<ftcore::MassingBox> Walls;
	TArray<FGoal> Goals;
	TArray<FKitRow> KitRows;
	std::vector<ftcore::TourStop> TourStops;
	std::vector<ftcore::CoveragePoint> CoveragePoints;
	FHeightField ReadField;
	if (!LoadHeightField(HeightFile, Field) || !LoadBoxes(BoxesFile, Boxes) || (!WallsFile.IsEmpty() && !LoadBoxes(WallsFile, Walls)) ||
		(!GoalsFile.IsEmpty() && !LoadGoals(GoalsFile, Goals)) || (!KitFile.IsEmpty() && !LoadKit(KitFile, KitRows)) ||
		(!TourFile.IsEmpty() && !LoadTour(TourFile, TourStops)) || (!CoverageFile.IsEmpty() && !LoadCoverage(CoverageFile, CoveragePoints)) ||
		(!ReadBackFile.IsEmpty() && !bLoad && !LoadHeightField(ReadBackFile, ReadField)))
	{
		return 1;
	}
	if (bHeroOnly)
	{
		// The sub-level holds the corner's bays alone; the strip's boxes are the strip's run's.
		Boxes.clear();
	}
	HeroFirst = Boxes.size();
	if (bHeroCorner)
	{
		ftcore::heroCornerLayout(HeroTune, Hero);
		for (const ftcore::MassingBox& Bay : Hero.bays)
		{
			Boxes.push_back(Bay);
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld -HeroCorner: %d shop bays appended (%s .. %s), lane %.0f..%.0f x %.0f..%.0f, "
			"%d lanterns, %d strings."), ftcore::kHeroBays, *Utf8(Hero.bays[0].id), *Utf8(Hero.bays[ftcore::kHeroBays - 1].id), Hero.pave.cx - 0.5 * Hero.pave.sx,
			Hero.pave.cx + 0.5 * Hero.pave.sx, Hero.pave.cy - 0.5 * Hero.pave.sy, Hero.pave.cy + 0.5 * Hero.pave.sy, static_cast<int32>(Hero.lanternCount),
			ftcore::kHeroStrings);
		// -HeroProbeOut=<csv>: the corner's luma probe points (ftcore::heroCornerProbes, plan frame m) for the stills' check.
		FString ProbeFile;
		if (FParse::Value(*Params, TEXT("HeroProbeOut="), ProbeFile) && !ProbeFile.IsEmpty())
		{
			ftcore::HeroProbe Probes[ftcore::kHeroMaxProbes];
			const int ProbeCount = ftcore::heroCornerProbes(HeroTune, Hero, Probes, ftcore::kHeroMaxProbes);
			FString Csv = TEXT("name,x,y,z\n");
			for (int P = 0; P < ProbeCount; ++P)
			{
				Csv += FString::Printf(TEXT("%s,%.3f,%.3f,%.3f\n"), UTF8_TO_TCHAR(Probes[P].name), Probes[P].at.x, Probes[P].at.y, Probes[P].at.z);
			}
			if (!FFileHelper::SaveStringToFile(Csv, *ProbeFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld -HeroProbeOut: couldn't write %s."), *ProbeFile);
				return 1;
			}
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld -HeroProbeOut: %d probe points to %s."), ProbeCount, *ProbeFile);
		}
	}
	// -Rooms: built against the boxes as loaded (and the ground for street+ floors); any refused room stops the build.
	// Then each carved host leaves the build and every piece is a box of its own (ftcore::greyRoomsIntoBoxes), drawn,
	// classed and counted below like any other row: solids in the building grey, floor linings and runs in the
	// enterable colour, a run or a sloped shell as its own mesh.
	ftcore::GreyRooms GreyRoomsBuilt;
	if (!GreyRoomRows.empty())
	{
		const ftcore::GreyGround RoomGround{&GreyRoomGroundAt, &Field};
		ftcore::greyRoomsBuild(GreyRoomRows, Boxes, &RoomGround, GreyRoomsBuilt);
		for (size_t I = 0; I < GreyRoomRows.size(); ++I)
		{
			const bool bBad = GreyRoomsBuilt.plans[I].fate == ftcore::GreyRoomFate::Refused;
			const FString Line = UTF8_TO_TCHAR(ftcore::greyRoomLine(GreyRoomRows[I], GreyRoomsBuilt.plans[I], Boxes).c_str());
			if (bBad)
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Rooms: %s"), *Line);
			}
			else
			{
				UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -Rooms: %s"), *Line);
			}
		}
		int32 PieceCount[3] = {0, 0, 0};
		for (const ftcore::GreyPiece& Piece : GreyRoomsBuilt.pieces)
		{
			++PieceCount[static_cast<int32>(Piece.kind)];
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -Rooms: %s: carved %d, shells %d, refused %d, skipped %d; %d pieces (%d solid, "
			"%d floor lining, %d runs), %d hosts out of the build, %d lights."), *GreyRoomsFile, GreyRoomsBuilt.carved, GreyRoomsBuilt.shells,
			GreyRoomsBuilt.refused, GreyRoomsBuilt.skipped, static_cast<int32>(GreyRoomsBuilt.pieces.size()), PieceCount[0], PieceCount[1], PieceCount[2],
			static_cast<int32>(GreyRoomsBuilt.hosts.size()), static_cast<int32>(GreyRoomsBuilt.lights.size()));
		if (GreyRoomsBuilt.refused > 0)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Rooms: %d rooms refused (above); nothing built."), GreyRoomsBuilt.refused);
			return 1;
		}
		std::string Why;
		if (!ftcore::greyRoomsIntoBoxes(GreyRoomsBuilt, Boxes, &Why))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Rooms: %s; nothing built."), UTF8_TO_TCHAR(Why.c_str()));
			return 1;
		}
		for (const size_t H : GreyRoomsBuilt.hosts)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -Rooms: host %s out of the build (its pieces stand in its place)."),
				*Utf8(Boxes[H].id));
		}
		// -GroundCut: the rooms were placed on the field as loaded (a street+ floor reads the ground at its centre); from here
		// on every reader, the Landscape first, takes the cut ground. greyRoomsIntoBoxes only appended pieces, so each plan's
		// host still indexes its own box.
		if (bGroundCut && !ApplyGroundCut(GreyRoomsBuilt, GreyRoomRows, Boxes, Field, GroundCutReach, GroundCutText, GroundCutOut))
		{
			return 1;
		}
	}
	// The hero corner's bay index of box I, or -1.
	const auto HeroBayOf = [&](size_t I) -> int
	{
		int Index = -1;
		return bHeroCorner && I >= HeroFirst && I < Boxes.size() && ftcore::heroCornerBay(Boxes[I].id, &Index) ? Index : -1;
	};
	// -Interiors=hero: each lit bay's room plan, by bay (none where a bay has no room).
	ftcore::InteriorPlan HeroRoomPlans[ftcore::kHeroBays];
	bool bHeroRoom[ftcore::kHeroBays] = {};
	const ftcore::KitDoorway* HeroRoomDoorways[ftcore::kHeroBays] = {};
	if (bInteriors)
	{
		ftcore::HeroRoom Rooms[ftcore::kHeroBays];
		const int RoomCount = ftcore::heroCornerRooms(HeroTune, Rooms);
		for (int K = 0; K < RoomCount; ++K)
		{
			std::string Why;
			const int B = Rooms[K].bay;
			if (!ftcore::interiorRoomPlan(Rooms[K].spec, HeroRoomPlans[B], &Why))
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld -Interiors=hero: bay %d's room: %s"), B + 1, *Utf8(Why));
				return 1;
			}
			bHeroRoom[B] = true;
			HeroRoomDoorways[B] = Rooms[K].doorway;
			const ftcore::InteriorPlan& Plan = HeroRoomPlans[B];
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld -Interiors=hero: bay %d (%s) is a %s room: %d boxes, %d slots (%d dropped off the "
				"walk line), gap %.2f m, floor %.2f, ceiling %.2f, door outside (%.2f, %.2f) inside (%.2f, %.2f), middle (%.2f, %.2f)."),
				B + 1, *Utf8(Rooms[K].spec.host.id), *Utf8(ftcore::roomKindText(Rooms[K].spec.kind)), static_cast<int32>(Plan.boxes.size()),
				static_cast<int32>(Plan.slots.size()), static_cast<int32>(Plan.dropped), Plan.gapU1 - Plan.gapU0, Rooms[K].spec.floorZ, Plan.ceilingTop,
				Plan.doorOutside.x, Plan.doorOutside.y, Plan.doorInside.x, Plan.doorInside.y, Plan.room.x, Plan.room.y);
		}
	}
	if (!FTBuildRoads::Prepare(RoadOptions, ftcore::MassingGround{Field.Grid.GetData(), static_cast<size_t>(Field.SamplesX),
			static_cast<size_t>(Field.SamplesY), Field.Spacing, Field.OriginX, Field.OriginY}, Boxes, RoadSpecs, RoadBuilds))
	{
		return 1;
	}
	FLook LookSet;
	LookSet.LanePaveUpTo = LanePaveUpTo;
	LookSet.HillRockM = HillRockM;
	if (bSurfaces && !bLoad)
	{
		if (StreetsFile.IsEmpty())
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Surfaces needs -Streets=<csv> (the road mask's streets)."));
			return 1;
		}
		if (!PrepareLook(StreetsFile, Sections, Field, Side, LookSet))
		{
			return 1;
		}
	}
	// The window instances by look surface, null for a surface that isn't a building's.
	UMaterialInterface* WindowLook[ftcore::kMassingLookSurfaceCount] = {};
	if (bWindows && !bLoad)
	{
		if (!bSurfaces)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Windows needs -Surfaces."));
			return 1;
		}
		for (size_t S = 0; S < ftcore::kMassingLookSurfaceCount; ++S)
		{
			const ftcore::MassingLookSurface Surface = static_cast<ftcore::MassingLookSurface>(S);
			if (ftcore::massingLookIsBuilding(Surface))
			{
				WindowLook[S] = LoadLookMaterial(FTScene::WindowInstancePackage(kLookWorldPrefix + Utf8(std::string(ftcore::massingLookSurfaceId(Surface)))));
				if (!WindowLook[S])
				{
					UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Windows: run FTBuildSurfaces -Windows first."));
					return 1;
				}
			}
		}
	}
	for (const ftcore::MassingBox& Wall : Walls)
	{
		if (ftcore::massingRole(Wall) != ftcore::MassingRole::Wall)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: %s is not a WALL row."), *WallsFile, *Utf8(Wall.id));
			return 1;
		}
	}
	// The coverage check's solids: the boxes and the walls, of which ftcore::navIslandsInBoxes takes the built ones.
	std::vector<ftcore::MassingBox> Solids;
	if (!CoverageFile.IsEmpty())
	{
		Solids.reserve(Boxes.size() + Walls.size());
		Solids.insert(Solids.end(), Boxes.begin(), Boxes.end());
		Solids.insert(Solids.end(), Walls.begin(), Walls.end());
	}

	// Each kit row's box and mesh must be there before anything is built.
	for (FKitRow& Row : KitRows)
	{
		for (int32 I = 0; I < static_cast<int32>(Boxes.size()) && Row.BoxAt == INDEX_NONE; ++I)
		{
			Row.BoxAt = Utf8(Boxes[static_cast<size_t>(I)].id) == Row.Box ? I : INDEX_NONE;
		}
		if (Row.BoxAt == INDEX_NONE)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: %s is not in the massing table."), *KitFile, *Row.Box);
			return 1;
		}
		Row.Mesh = Row.bHide ? nullptr : LoadObject<UStaticMesh>(nullptr, *Row.Asset);
		if (!Row.Mesh && !Row.bHide)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: %s names %s, which isn't a static mesh in the project."), *KitFile, *Row.Box,
				*Row.Asset);
			return 1;
		}
	}
	// So must each prop rule's mesh, and its streets.
	std::vector<ftcore::MassingPropRule> PropRules;
	std::vector<ftcore::MassingStreet> PropStreets;
	TArray<UStaticMesh*> PropMeshes;
	if (!PropsFile.IsEmpty() || !FrontFile.IsEmpty())
	{
		if (PropStreetsFile.IsEmpty())
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Props and -Frontage need -PropStreets=<csv> or -Streets=<csv>."));
			return 1;
		}
		if (!LoadStreets(PropStreetsFile, PropStreets) || (!PropsFile.IsEmpty() && !LoadProps(PropsFile, PropRules)))
		{
			return 1;
		}
		for (const ftcore::MassingPropRule& Rule : PropRules)
		{
			UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *Utf8(Rule.asset));
			if (!Mesh)
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: %s names %s, which isn't a static mesh in the project."), *PropsFile,
					*Utf8(Rule.id), *Utf8(Rule.asset));
				return 1;
			}
			PropMeshes.Add(Mesh);
		}
	}
	// And each frontage rule's.
	std::vector<ftcore::MassingFrontRule> FrontRules;
	TArray<UStaticMesh*> FrontMeshes;
	if (!FrontFile.IsEmpty())
	{
		if (!LoadFront(FrontFile, FrontRules))
		{
			return 1;
		}
		for (const ftcore::MassingFrontRule& Rule : FrontRules)
		{
			UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *Utf8(Rule.asset));
			if (!Mesh)
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: %s names %s, which isn't a static mesh in the project."), *FrontFile,
					*Utf8(Rule.id), *Utf8(Rule.asset));
				return 1;
			}
			FrontMeshes.Add(Mesh);
		}
	}
	// The quay's lamps are a prop rule's: its mesh and its dz, foot and turn (a rule of kinds no street has stands only there).
	size_t QuayLampAt = PropRules.size();
	if (!QuayLampId.IsEmpty())
	{
		for (size_t R = 0; R < PropRules.size() && QuayLampAt == PropRules.size(); ++R)
		{
			QuayLampAt = Utf8(PropRules[R].id) == QuayLampId ? R : PropRules.size();
		}
		if (!bQuay || QuayLampAt == PropRules.size())
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -QuayLamp=%s needs -Quay and a -Props table with that rule."), *QuayLampId);
			return 1;
		}
	}
	// The kerbs' streets: the road mask's.
	std::vector<ftcore::MassingStreet> KerbStreets;
	if (bKerbs)
	{
		if (KerbStreetsFile.IsEmpty())
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Kerbs needs -Streets=<csv> or -PropStreets=<csv>."));
			return 1;
		}
		if (!LoadStreets(KerbStreetsFile, KerbStreets))
		{
			return 1;
		}
		// -Roads lays its own kerbs: its rows leave the kerbs' streets.
		FTBuildRoads::DropRoadStreets(RoadSpecs, KerbStreets);
		size_t Paved = 0;
		const size_t Shared = ftcore::massingStreetSections(KerbStreets, Sections, &Paved);
		if (Shared > 0 || Paved > 0)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: kerbs: %d shared surfaces (%.1f m wide and under) take no kerb; %d streets %.1f to "
				"%.1f m wide given pavements of %.2f of their width."), static_cast<int32>(Shared), Sections.sharedUpTo, static_cast<int32>(Paved),
				Sections.kerbFrom, Sections.kerbTo, Sections.pavementShare);
		}
	}
	FAssetCompilingManager::Get().FinishAllCompilation();
	// A prop rule with no foot in its table takes its mesh's plan size (ftcore::massingPropFoot), so props never stand in
	// one another.
	for (size_t R = 0; R < PropRules.size(); ++R)
	{
		ftcore::MassingPropRule& Rule = PropRules[R];
		if (Rule.footX == 0.0 && Rule.footY == 0.0)
		{
			const FVector Size = PropMeshes[static_cast<int32>(R)]->GetBoundingBox().GetSize() / 100.0;
			Rule.footX = Size.X;
			Rule.footY = Size.Y;
		}
	}
	// A frontage rule's piece is its mesh's size, turned as it stands: depth out of the face, width along it. A piece the
	// table sets wholly out of the face (out at or over its depth) stays wholly out; otherwise out keeps the table's,
	// at most the mesh's depth.
	for (size_t R = 0; R < FrontRules.size(); ++R)
	{
		ftcore::MassingFrontRule& Rule = FrontRules[R];
		const FVector Size = FrontMeshes[static_cast<int32>(R)]->GetBoundingBox().GetSize() / 100.0 * Rule.scale;
		const double Cos = FMath::Abs(FMath::Cos(FMath::DegreesToRadians(Rule.turn)));
		const double Sin = FMath::Abs(FMath::Sin(FMath::DegreesToRadians(Rule.turn)));
		const double Depth = Cos * Size.X + Sin * Size.Y;
		const double Width = Sin * Size.X + Cos * Size.Y;
		if (Depth <= 0.0 || Width <= 0.0 || Size.Z <= 0.0)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: %s's mesh %s has no size (%.2f x %.2f x %.2f m)."), *FrontFile,
				*Utf8(Rule.id), *Utf8(Rule.asset), Size.X, Size.Y, Size.Z);
			return 1;
		}
		const double Out = Rule.out >= Rule.depth ? Depth : FMath::Min(Rule.out, Depth);
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: frontage %s: %s is %.2f wide, %.2f deep, %.2f high as it stands (the table "
			"%.2f, %.2f, %.2f); out %.2f m; scale %.2f."), *Utf8(Rule.id), *Utf8(Rule.asset), Width, Depth, Size.Z, Rule.width, Rule.depth,
			Rule.height, Out, Rule.scale);
		Rule.width = Width;
		Rule.depth = Depth;
		Rule.height = Size.Z;
		Rule.out = Out;
	}

	// The goals table's box ids name rows of the massing table. Each held goal and temporary placement is logged with its
	// box (a temporary spawn with the districts, below).
	int32 Counted = 0, GoalPlacements = 0, SpawnPlacements = 0;
	FString Apart;
	for (FGoal& Goal : Goals)
	{
		const FString* const Refs[3] = {&Goal.Held, &Goal.GoalBox, &Goal.SpawnBox};
		int32* const At[3] = {&Goal.HeldAt, &Goal.GoalBoxAt, &Goal.SpawnBoxAt};
		for (int32 C = 0; C < 3; ++C)
		{
			for (int32 I = 0; I < static_cast<int32>(Boxes.size()) && !Refs[C]->IsEmpty() && *At[C] == INDEX_NONE; ++I)
			{
				*At[C] = Utf8(Boxes[static_cast<size_t>(I)].id) == *Refs[C] ? I : INDEX_NONE;
			}
			if (!Refs[C]->IsEmpty() && *At[C] == INDEX_NONE)
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: goal %s names %s, which is not in the massing table."), *GoalsFile,
					*Goal.Id, **Refs[C]);
				return 1;
			}
		}
		SpawnPlacements += Goal.SpawnBoxAt != INDEX_NONE ? 1 : 0;
		if (Goal.HeldAt != INDEX_NONE)
		{
			const ftcore::MassingBox& Box = Boxes[static_cast<size_t>(Goal.HeldAt)];
			const double Gap = ftcore::massingFootprintGap(Box, Goal.X, Goal.Y);
			Apart += FString::Printf(TEXT("%s%s on %s"), Apart.IsEmpty() ? TEXT("") : TEXT(", "), *Goal.Id, *Goal.Held);
			if (Gap > 0.0)
			{
				UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: goal %s (%.1f, %.1f, %+.1f) is listed apart for held box %s, but stands "
					"%.1f m off its footprint."), *Goal.Id, Goal.X, Goal.Y, Goal.Z, *Goal.Held, Gap);
			}
			else
			{
				UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: goal %s (%.1f, %.1f, %+.1f) is listed apart: inside or on held box %s (%s), "
					"so it is not walked or counted."), *Goal.Id, Goal.X, Goal.Y, Goal.Z, *Goal.Held, BoxKind(Box));
			}
			continue;
		}
		++Counted;
		if (Goal.GoalBoxAt != INDEX_NONE)
		{
			++GoalPlacements;
			const ftcore::MassingBox& Box = Boxes[static_cast<size_t>(Goal.GoalBoxAt)];
			FString Where;
			if (Against(Box, Goal.X, Goal.Y, Goal.Z, Where))
			{
				UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: goal %s (%.1f, %.1f, %+.1f) is a temporary placement outside %s (%s, which "
					"holds the plan's own point): %s."), *Goal.Id, Goal.X, Goal.Y, Goal.Z, *Goal.GoalBox, BoxKind(Box), *Where);
			}
			else
			{
				UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: goal %s (%.1f, %.1f, %+.1f) is listed as a temporary placement outside %s, "
					"but stands inside it."), *Goal.Id, Goal.X, Goal.Y, Goal.Z, *Goal.GoalBox);
			}
		}
	}

	// With -World: the world's districts where the plan puts them. The goals table's rows D0, D1, ... are their plazas'
	// centres and floors; each spawn is the row's spawn_x, spawn_y or else the generator's rule (spawnFor), set down on
	// the highest deck or landing within kSpawnStepUp, and the lot is pinned here as the director pins it at run time.
	TArray<FDistrictPlace> Places;
	int32 FootingHeld = 0; // district spawns whose footing is within ftcore::kMassingFootingTolerance
	FString FootingLine;   // the reach summary's count of them
	FString WorldId;
	// What the lead stands on and walks into: the boxes the player sees, not the hidden kinds or references.
	std::vector<bool> Visible(Boxes.size(), false);
	for (size_t I = 0; I < Boxes.size(); ++I)
	{
		Visible[I] = ftcore::massingVisible(ftcore::massingRole(Boxes[I]));
	}
	const auto FootingAt = [&](double X, double Y, double Floor, double Ceiling)
	{
		return ftcore::massingSpawnFooting(Field.Grid.GetData(), static_cast<size_t>(Field.SamplesX), static_cast<size_t>(Field.SamplesY),
			Field.Spacing, Field.OriginX, Field.OriginY, Boxes, Visible, X, Y, Floor, Ceiling, kLeadHeight);
	};
	if (!WorldText.IsEmpty())
	{
		TArray<uint8> WorldBytes;
		ftcore::WorldTable Worlds;
		std::string Error;
		if (!LoadBytes(FPaths::ProjectDir() / TEXT("Data/Field/worlds.json"), WorldBytes) ||
			!ftcore::importWorldTable(View(WorldBytes), Worlds, &Error))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: Data/Field/worlds.json refused: %s"), *Utf8(Error).TrimEnd());
			return 1;
		}
		const FTCHARToUTF8 WorldUtf8(*WorldText);
		const int32 Index = Worlds.findWorld(std::string_view(WorldUtf8.Get(), static_cast<size_t>(WorldUtf8.Length())));
		if (Index < 0)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -World=%s is not in Data/Field/worlds.json."), *WorldText);
			return 1;
		}
		const ftcore::WorldSpec& Spec = Worlds.worlds[static_cast<size_t>(Index)];
		WorldId = Utf8(Spec.id);
		const int32 Count = static_cast<int32>(Spec.districts);
		if (Count < 1 || Count > static_cast<int32>(ftcore::WorldLayout::kMaxDistricts))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: world %s has %d districts."), *WorldId, Count);
			return 1;
		}
		const std::vector<bool> EveryWall(Walls.size(), true);
		ftcore::DistrictPin Pins[ftcore::WorldLayout::kMaxDistricts];
		for (int32 D = 0; D < Count; ++D)
		{
			const FString RowId = FString::Printf(TEXT("D%d"), D);
			const FGoal* Row = Goals.FindByPredicate([&](const FGoal& G) { return G.Id == RowId; });
			if (!Row)
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -World=%s needs the goals table's row %s (district %d's plaza centre)."),
					*WorldId, *RowId, D);
				return 1;
			}
			FDistrictPlace Place;
			Place.CentreX = Row->X;
			Place.CentreY = Row->Y;
			Place.Floor = Row->Z;
			const ftcore::MassingVec Centre = ftcore::massingEnginePoint(Side, Row->X, Row->Y, 0.0);
			const ftcore::Vec2 Rule = ftcore::WorldLayout::spawnFor({static_cast<float>(Centre.x), static_cast<float>(Centre.y)});
			Place.RuleX = Rule.x + Side * 0.5; // back to the plan frame
			Place.RuleY = Side * 0.5 - Rule.y;
			Place.SpawnX = Row->bSpawn ? Row->SpawnX : Place.RuleX;
			Place.SpawnY = Row->bSpawn ? Row->SpawnY : Place.RuleY;
			Place.SpawnBox = Row->SpawnBoxAt;
			const double Ground = ftcore::massingGroundAt(Field.Grid.GetData(), static_cast<size_t>(Field.SamplesX),
				static_cast<size_t>(Field.SamplesY), Field.Spacing, Field.OriginX, Field.OriginY, Place.SpawnX, Place.SpawnY);
			int OnBox = -1;
			const double Ceiling = FMath::Max(Place.Floor, Ground) + kSpawnStepUp;
			Place.SpawnFloor = ftcore::massingFloorAt(Boxes, Visible, Place.SpawnX, Place.SpawnY, Ground, Ceiling, &OnBox);
			Place.OnBox = OnBox;
			Place.Inside = ftcore::massingBlockingAt(Boxes, Visible, Place.SpawnX, Place.SpawnY, Place.SpawnFloor, kLeadHeight);
			if (Place.Inside < 0)
			{
				Place.Inside = ftcore::massingBlockingAt(Walls, EveryWall, Place.SpawnX, Place.SpawnY, Place.SpawnFloor, kLeadHeight);
				Place.bInsideWall = Place.Inside >= 0;
			}
			Place.Footing = FootingAt(Place.SpawnX, Place.SpawnY, Place.SpawnFloor, Ceiling);
			const ftcore::MassingVec SpawnAt = ftcore::massingEnginePoint(Side, Place.SpawnX, Place.SpawnY, 0.0);
			Pins[D].centre = {static_cast<float>(Centre.x), static_cast<float>(Centre.y)};
			Pins[D].spawn = {static_cast<float>(SpawnAt.x), static_cast<float>(SpawnAt.y)};
			Pins[D].hasSpawn = true;
			Places.Add(Place);
		}
		TUniquePtr<ftcore::WorldLayout> Layout = MakeUnique<ftcore::WorldLayout>();
		if (!ftcore::generateWorldLayout(Spec, *Layout, &Error) || !Layout->pinDistricts(Pins, static_cast<size_t>(Count), &Error))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: world %s's districts don't pin: %s"), *WorldId, *Utf8(Error).TrimEnd());
			return 1;
		}
		if (Spec.side != Side)
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: world %s's layout is %.0f m across, the plan %.0f m."), *WorldId,
				Spec.side, Side);
		}
		for (int32 D = 0; D < Count; ++D)
		{
			const FDistrictPlace& Place = Places[D];
			const FString On = Place.OnBox >= 0 ? Utf8(Boxes[static_cast<size_t>(Place.OnBox)].id) : FString(TEXT("the ground"));
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: district %d: plaza (%.1f, %.1f) at %.1f m; spawn (%.1f, %.1f) on %s at %.1f m, "
				"footing %.2f m (%d of %d points skipped as walls)."), D, Place.CentreX, Place.CentreY, Place.Floor, Place.SpawnX, Place.SpawnY, *On,
				Place.SpawnFloor, Place.Footing.step, Place.Footing.skipped, ftcore::kMassingFootingPoints);
			if (ftcore::massingFootingHolds(Place.Footing))
			{
				++FootingHeld;
			}
			else
			{
				UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: district %d's spawn footing steps %.2f m at (%.2f, %.2f), over %.2f m: the "
					"lead slides off the spawn, and a path asked to it finds no navmesh under it; the goals table can name its spawn_x, spawn_y."),
					D, Place.Footing.step, Place.Footing.x, Place.Footing.y, ftcore::kMassingFootingTolerance);
			}
			if (Place.Inside >= 0)
			{
				const ftcore::MassingBox& In = Place.bInsideWall ? Walls[static_cast<size_t>(Place.Inside)] : Boxes[static_cast<size_t>(Place.Inside)];
				UE_LOG(LogForgottenThird, Warning,
					TEXT("FTBuildMassingWorld: district %d's spawn stands inside %s (%.1f to %.1f m); the goals table can name its spawn_x, spawn_y."),
					D, *Utf8(In.id), In.z0, In.z1);
			}
			if (Place.SpawnBox != INDEX_NONE)
			{
				// The reason the spawn was placed by hand: the generator's own would stand in this box.
				const ftcore::MassingBox& Box = Boxes[static_cast<size_t>(Place.SpawnBox)];
				const double RuleGap = ftcore::massingFootprintGap(Box, Place.RuleX, Place.RuleY);
				FString Where;
				const bool bOutside = Against(Box, Place.SpawnX, Place.SpawnY, Place.SpawnFloor, Where);
				if (RuleGap > 0.0 || !bOutside)
				{
					UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: district %d's spawn (%.1f, %.1f) is listed as a temporary placement outside "
						"%s, but the generator's spawn (%.1f, %.1f) is %.1f m off its footprint and the placed one is %s."), D, Place.SpawnX,
						Place.SpawnY, *Utf8(Box.id), Place.RuleX, Place.RuleY, RuleGap, *Where);
				}
				else
				{
					UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: district %d's spawn (%.1f, %.1f) is a temporary placement outside %s (%s): "
						"the generator's spawn (%.1f, %.1f) stands in its footprint; the placed one is %s."), D, Place.SpawnX, Place.SpawnY,
						*Utf8(Box.id), BoxKind(Box), Place.RuleX, Place.RuleY, *Where);
				}
			}
		}
		int32 WorstAt = 0;
		for (int32 D = 1; D < Count; ++D)
		{
			WorstAt = Places[D].Footing.step > Places[WorstAt].Footing.step ? D : WorstAt;
		}
		FootingLine = FString::Printf(TEXT("; spawn footing within %.2f m: %d of %d"), ftcore::kMassingFootingTolerance, FootingHeld, Count);
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: spawn footing (%d points within %.1f m, tolerance %.2f m): %d of %d district "
			"spawns hold; the most is district %d's, %.2f m."), ftcore::kMassingFootingPoints, ftcore::kMassingFootingRadius,
			ftcore::kMassingFootingTolerance, FootingHeld, Count, WorstAt, Places[WorstAt].Footing.step);
	}

	// -Tour and -Coverage work from the districts: the tour is the director's, and coverage starts from district 0's spawn.
	if (Places.IsEmpty() && (!TourFile.IsEmpty() || !CoverageFile.IsEmpty()))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Tour and -Coverage need -World (the director, and district 0's spawn)."));
		return 1;
	}
	if (!TourFile.IsEmpty())
	{
		int32 Kinds[ftcore::kTourStopKinds] = {};
		int32 Stills = 0;
		for (const ftcore::TourStop& Stop : TourStops)
		{
			++Kinds[static_cast<size_t>(Stop.kind)];
			Stills += Stop.still ? 1 : 0;
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: tour: %d stops after the districts: %d reach, %d edge, %d push; %d end in a still."),
			static_cast<int32>(TourStops.size()), Kinds[0], Kinds[1], Kinds[2], Stills);
	}
	if (bLoad && !ReadBackFile.IsEmpty())
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -Load: -ReadBack is for a build; ignored."));
	}

	const FString MapPath = FString::Printf(TEXT("/Game/Maps/%s"), *MapName);
	const FString File = FPackageName::LongPackageNameToFilename(MapPath, FPackageName::GetMapPackageExtension());
	const FVector EntryAt = Cm(ftcore::massingEnginePoint(Side, Entry[0], Entry[1], Entry[2]));
	// The coverage print's probes: every goal the reach walks, then every district spawn, plan frame.
	TArray<FCoverageProbe> CoverageProbes;
	for (const FGoal& Goal : Goals)
	{
		if (Goal.HeldAt == INDEX_NONE)
		{
			CoverageProbes.Add(FCoverageProbe{TEXT("goal ") + Goal.Id, FVector(Goal.X, Goal.Y, Goal.Z)});
		}
	}
	for (int32 D = 0; D < Places.Num(); ++D)
	{
		CoverageProbes.Add(FCoverageProbe{FString::Printf(TEXT("district %d's spawn"), D), FVector(Places[D].SpawnX, Places[D].SpawnY, Places[D].SpawnFloor)});
	}
	// The entry is the player start too: it should stand on its own floor, with a footing that holds.
	{
		const double Ground = ftcore::massingGroundAt(Field.Grid.GetData(), static_cast<size_t>(Field.SamplesX),
			static_cast<size_t>(Field.SamplesY), Field.Spacing, Field.OriginX, Field.OriginY, Entry[0], Entry[1]);
		const double Ceiling = FMath::Max(Entry[2], Ground) + kSpawnStepUp;
		const double Floor = ftcore::massingFloorAt(Boxes, Visible, Entry[0], Entry[1], Ground, Ceiling);
		const ftcore::MassingFooting Footing = FootingAt(Entry[0], Entry[1], Floor, Ceiling);
		const double Off = FMath::Abs(Entry[2] - Floor);
		const FString Line = FString::Printf(TEXT("FTBuildMassingWorld: the entry (%.1f, %.1f, %.1f) stands on %.2f m, %.2f m from its z; footing "
			"%.2f m at (%.2f, %.2f)"), Entry[0], Entry[1], Entry[2], Floor, Off, Footing.step, Footing.x, Footing.y);
		if (ftcore::massingFootingHolds(Footing) && Off <= ftcore::kMassingFootingTolerance)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("%s."), *Line);
		}
		else
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("%s, over %.2f m: the player start drops or slides there, and the reach check starts off its floor."),
				*Line, ftcore::kMassingFootingTolerance);
		}
	}

	// With -Load: the saved map checked in an editor world of its own, unsaved (RunLoadCheck); the run ends there.
	if (bLoad)
	{
		return RunLoadCheck(Params, MapPath, File, TourFile, CoverageFile, NavDumpBox, bNavDump, ReachNodes, Side, bSea, bStrict, Entry, Goals,
			TourStops, CoveragePoints, Solids, Counted, Places, FootingHeld, FootingLine, EntryAt, CoverageProbes);
	}

	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UStaticMesh* Plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
	UMaterialInterface* Base = FTScene::LoadSurface();
	if (!Cube || !Plane || !Base)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: a /Engine/BasicShapes mesh or the world surface material is missing."));
		return 1;
	}

	// -MeshCache: the sloped boxes' meshes first, before the map is touched, so a run the budget stops leaves the old map
	// standing and exits 2 (run again). The map itself takes about -MapMinutes (default 12: assembly, navmesh, save): a
	// run that built meshes and has less than that left of its budget stops too, so no stage runs far past the budget.
	if (!MeshCache.IsEmpty())
	{
		double MapMinutes = 12.0;
		FParse::Value(*Params, TEXT("MapMinutes="), MapMinutes);
		bool bStopped = false;
		int32 CacheBuilt = 0;
		if (!WarmSlopedCache(MeshCache, Boxes, Side, Base, RunStart, BudgetMinutes * 60.0, bStopped, CacheBuilt))
		{
			return 1;
		}
		const double Spent = FPlatformTime::Seconds() - RunStart;
		if (bStopped || (BudgetMinutes > 0.0 && CacheBuilt > 0 && Spent + MapMinutes * 60.0 > BudgetMinutes * 60.0))
		{
			UE_LOG(LogForgottenThird, Display,
				TEXT("FTBuildMassingWorld: %.0f s of the %.0f-minute budget spent on the mesh cache (%s); the map is untouched. Run again."), Spent,
				BudgetMinutes, bStopped ? TEXT("meshes left") : TEXT("too little left for the map"));
			return 2;
		}
	}

	// A new editor world (so it gets a navigation system), replacing the map. The old map is set aside, not deleted, and
	// comes back on any failure before the new one is saved (FMapSetAside).
	FMapSetAside OldMap(File);
	if (!OldMap.Begin())
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: couldn't replace %s."), *File);
		return 1;
	}
	UPackage* Package = CreatePackage(*MapPath);
	UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, *MapName, Package);
	if (!World)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: couldn't create the world."));
		return 1;
	}
	World->SetFlags(RF_Public | RF_Standalone);
	if (AWorldSettings* Settings = World->GetWorldSettings())
	{
		Settings->DefaultGameMode = AFTExploreGameMode::StaticClass();
	}
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	// Flat tints until the surfaces and the kit come in.
	UMaterialInterface* const Finish[3] = {
		Tint(Package, Base, TEXT("MI_Massing_Plain"), FLinearColor(0.42f, 0.41f, 0.39f)),
		Tint(Package, Base, TEXT("MI_Massing_Wall"), FLinearColor(0.30f, 0.29f, 0.28f)),
		Tint(Package, Base, TEXT("MI_Massing_Deck"), FLinearColor(0.33f, 0.27f, 0.20f)),
	};
	UMaterialInterface* GroundTint = Tint(Package, Base, TEXT("MI_Massing_Ground"), FLinearColor(0.22f, 0.24f, 0.18f));
	// Still water: dark, and smooth enough to carry the sky's reflection.
	UMaterialInterface* SeaTint = Tint(Package, Base, TEXT("MI_Massing_Sea"), FLinearColor(0.05f, 0.11f, 0.14f), 0.05f);
	// -Grey: one flat colour a role (ftcore::greyTint), by GreyClass.
	UMaterialInterface* GreyMat[ftcore::kGreyClassCount] = {};
	UMaterialInterface* GreyRoomMat = nullptr;
	if (bGrey)
	{
		const TCHAR* const Names[ftcore::kGreyClassCount] = {TEXT("MI_Grey_Ground"), TEXT("MI_Grey_Building"), TEXT("MI_Grey_Landmark"),
			TEXT("MI_Grey_Enterable"), TEXT("MI_Grey_Route"), TEXT("MI_Grey_Skiff"), TEXT("MI_Grey_Water"), TEXT("MI_Grey_Skyline")};
		for (int32 C = 0; C < ftcore::kGreyClassCount; ++C)
		{
			const ftcore::GreyTint T = ftcore::greyTint(static_cast<ftcore::GreyClass>(C));
			GreyMat[C] = Tint(Package, Base, Names[C], FLinearColor(T.r, T.g, T.b), -1.f, 0.f);
		}
		// A room (ftcore::greyIsRoom) wears the enterable colour under its own name, so the grey night's lamp leak rule
		// keys on rooms and not on climbed pieces.
		const ftcore::GreyTint RoomTint = ftcore::greyTint(ftcore::GreyClass::Enterable);
		GreyRoomMat = Tint(Package, Base, TEXT("MI_Grey_EnterableRoom"), FLinearColor(RoomTint.r, RoomTint.g, RoomTint.b), -1.f, 0.f);
		// The grey faces' blotches were the surface's mottle left on; every grey tint sets it off.
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: grey tints: %d classes and the room tint, variation set to 0 (the "
			"surface's mottle off)."), ftcore::kGreyClassCount);
	}

	// The ground: the height field as a Landscape, padded east and north to whole components, its rows north first.
	const size_t LandSide = ftcore::massingLandscapeSide(static_cast<size_t>(Field.SamplesX), static_cast<size_t>(Field.SamplesY),
		static_cast<size_t>(kLandSubsections * kLandSubsectionQuads));
	const int32 Samples = static_cast<int32>(LandSide);
	TArray<uint16> Heights;
	Heights.SetNumUninitialized(Samples * Samples);
	if (!ftcore::massingLandscapeHeights(Field.Grid.GetData(), static_cast<size_t>(Field.SamplesX), static_cast<size_t>(Field.SamplesY), LandSide,
			Heights.GetData()))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: the height field doesn't fit a %d-sample Landscape."), Samples);
		World->DestroyWorld(false);
		return 1;
	}
	// -ReadBack: where its field lies in the Landscape, before anything is built on it.
	ftcore::ReadBackWindow ReadWindow;
	if (!ReadBackFile.IsEmpty())
	{
		std::string Error;
		if (!ftcore::readBackWindow(LandSide, static_cast<size_t>(Field.SamplesX), static_cast<size_t>(Field.SamplesY), Field.Spacing, Field.OriginX,
				Field.OriginY, static_cast<size_t>(ReadField.SamplesX), static_cast<size_t>(ReadField.SamplesY), ReadField.Spacing, ReadField.OriginX,
				ReadField.OriginY, ReadWindow, &Error))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -ReadBack: %s."), *Utf8(Error));
			World->DestroyWorld(false);
			return 1;
		}
	}
	uint16 Lowest = 0xFFFF;
	uint16 Highest = 0;
	for (const uint16 H : Field.Grid)
	{
		Lowest = FMath::Min(Lowest, H);
		Highest = FMath::Max(Highest, H);
	}
	const ftcore::MassingVec Corner = ftcore::massingLandscapeCorner(Side, Field.OriginX, Field.OriginY, Field.Spacing, LandSide);
	// -HeroCornerOnly: no ground (the strip's stands under the sub-level).
	ALandscape* Land = bHeroOnly ? nullptr : World->SpawnActor<ALandscape>(Cm(Corner), FRotator::ZeroRotator, Spawn);
	const ftcore::HeightField Hill{Field.Grid.GetData(), static_cast<size_t>(Field.SamplesX), static_cast<size_t>(Field.SamplesY), Field.Spacing,
		Field.OriginX, Field.OriginY};
	UMaterialInterface* const LandMaterial = !Land ? nullptr
		: bGrey		? GreyMat[static_cast<int32>(ftcore::GreyClass::Ground)]
		: bSurfaces ? FTBackdrop::HillGround(Package, LookGround(Package, LookSet), Hill, Side)
					: GroundTint;
	if (Land)
	{
		Land->LandscapeMaterial = LandMaterial;
	}
	if (bSurfaces)
	{
		// The lawn: the grass surface (or -LawnTex's scanned set) with a broad mottle so a green of 80 m doesn't read as
		// one tile repeated (FTLawn::LawnMaterial).
		const int32 LawnAt = static_cast<int32>(ftcore::MassingLookSurface::Lawn);
		LookSet.Box[LawnAt] = FTLawn::LawnMaterial(Package, LookSet.Box[LawnAt]);
		if (!LookSet.Box[LawnAt])
		{
			World->DestroyWorld(false);
			return 1;
		}
	}
	ULandscapeInfo* LandInfo = nullptr;
	if (Land)
	{
		Land->SetActorRelativeScale3D(FVector(Field.Spacing * 100.0, Field.Spacing * 100.0, 100.0));
		{
			TMap<FGuid, TArray<uint16>> HeightLayers;
			HeightLayers.Add(FGuid(), MoveTemp(Heights));
			TMap<FGuid, TArray<FLandscapeImportLayerInfo>> PaintLayers;
			PaintLayers.Add(FGuid(), TArray<FLandscapeImportLayerInfo>());
			Land->Import(FGuid::NewGuid(), 0, 0, Samples - 1, Samples - 1, kLandSubsections, kLandSubsectionQuads, HeightLayers, TEXT(""), PaintLayers,
				ELandscapeImportAlphamapType::Additive, TArrayView<const FLandscapeLayer>());
		}
		LandInfo = Land->GetLandscapeInfo();
		if (!LandInfo)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: the ground's Landscape has no info after its import."));
			World->DestroyWorld(false);
			return 1;
		}
		LandInfo->UpdateLayerInfoMap(Land);
		Land->SetActorLabel(TEXT("Ground"));
		{
			// What the Landscape came to, padding included, read back from it rather than from the height field.
			FIntRect Quads;
			LandInfo->GetLandscapeExtent(Quads);
			const FBox Bounds = Land->GetComponentsBoundingBox(true);
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: ground %d x %d quads of %.1f m, %.1f by %.1f m; plan x %.1f to %.1f, y %.1f to %.1f."),
				Quads.Width(), Quads.Height(), Field.Spacing, Bounds.GetSize().X / 100.0, Bounds.GetSize().Y / 100.0, Bounds.Min.X / 100.0 + Side * 0.5,
				Bounds.Max.X / 100.0 + Side * 0.5, Side * 0.5 - Bounds.Max.Y / 100.0, Side * 0.5 - Bounds.Min.Y / 100.0);
		}
	}

	// The boxes: each built one as an actor labelled with its id.
	std::vector<bool> Flat(Boxes.size(), false);
	for (size_t I = 0; I < Boxes.size(); ++I)
	{
		Flat[I] = ftcore::massingVisible(ftcore::massingRole(Boxes[I])) && !Boxes[I].sloped;
	}
	std::vector<double> Nudges;
	ftcore::massingTopNudges(Boxes, Flat, Nudges);
	// A top the ground was levelled to flickers against it as a shared top does: it goes up off the ground.
	int32 Raised = 0;
	std::vector<double> Raises;
	{
		std::vector<std::vector<size_t>> StuckGroups;
		const size_t Stuck = ftcore::massingGroundRaises(Field.Grid.GetData(), static_cast<size_t>(Field.SamplesX),
			static_cast<size_t>(Field.SamplesY), Field.Spacing, Field.OriginX, Field.OriginY, Boxes, Flat, Nudges, Raises, &StuckGroups);
		// Each group left on the ground: its boxes, its middle (the middle of their footprints' bounds) and whether the
		// sea lies within kStuckSeaReach of it.
		for (size_t G = 0; G < StuckGroups.size(); ++G)
		{
			double MinX = TNumericLimits<double>::Max(), MaxX = TNumericLimits<double>::Lowest();
			double MinY = MinX, MaxY = MaxX;
			FString Ids;
			for (size_t K = 0; K < StuckGroups[G].size(); ++K)
			{
				const ftcore::MassingBox& Box = Boxes[StuckGroups[G][K]];
				const double Cos = FMath::Abs(FMath::Cos(FMath::DegreesToRadians(Box.rot)));
				const double Sin = FMath::Abs(FMath::Sin(FMath::DegreesToRadians(Box.rot)));
				const double HalfX = 0.5 * (Cos * Box.sx + Sin * Box.sy);
				const double HalfY = 0.5 * (Sin * Box.sx + Cos * Box.sy);
				MinX = FMath::Min(MinX, Box.cx - HalfX);
				MaxX = FMath::Max(MaxX, Box.cx + HalfX);
				MinY = FMath::Min(MinY, Box.cy - HalfY);
				MaxY = FMath::Max(MaxY, Box.cy + HalfY);
				if (K < static_cast<size_t>(kStuckIdsShown))
				{
					Ids += (K > 0 ? TEXT(", ") : TEXT("")) + Utf8(Box.id);
				}
			}
			if (StuckGroups[G].size() > static_cast<size_t>(kStuckIdsShown))
			{
				Ids += FString::Printf(TEXT(" and %d more"), static_cast<int32>(StuckGroups[G].size()) - kStuckIdsShown);
			}
			const bool bBySea = bSea && MaxX >= SeaWest - kStuckSeaReach;
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: stuck group %d of %d boxes stays on the ground: %s; middle %.1f, %.1f; %s."),
				static_cast<int32>(G + 1), static_cast<int32>(StuckGroups[G].size()), *Ids, 0.5 * (MinX + MaxX), 0.5 * (MinY + MaxY),
				bBySea ? *FString::Printf(TEXT("within %.0f m of the sea"), kStuckSeaReach) : TEXT("away from the sea"));
		}
		for (size_t I = 0; I < Boxes.size(); ++I)
		{
			if (Raises[I] > 0.0)
			{
				Nudges[I] += Raises[I];
				++Raised;
				UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: %s's top goes up %.2f m off the ground, to %.2f m."), *Utf8(Boxes[I].id),
					Raises[I], Boxes[I].z1 + Nudges[I]);
			}
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: %d tops go up off the ground; %d groups no raise of up to %.2f m clears stay on it."),
			Raised, static_cast<int32>(Stuck), ftcore::kMassingNudgeStep * ftcore::kMassingGroundSteps);
	}
	std::vector<bool> Replaced(Boxes.size(), false);
	for (const FKitRow& Row : KitRows)
	{
		Replaced[static_cast<size_t>(Row.BoxAt)] = true;
	}
	// -Lots: the boxes on the frontage runs give way to kit buildings (FTBuildLots.h); they take no box, collider,
	// windows or frontage (the lots' own bodies and pieces collide).
	FTLots::FBuild LotBuild;
	if (!bHeroOnly && !FTLots::Plan(*Params, Boxes, LotBuild))
	{
		return 1;
	}
	// The hero corner's bays are kit lots of their own (ftcore::heroCornerLots): a kit row or a -Lots run that also took
	// one is refused, so a bay is never built twice.
	for (size_t I = HeroFirst; bHeroCorner && I < Boxes.size(); ++I)
	{
		if (HeroBayOf(I) >= 0 && (Replaced[I] || (I < LotBuild.Replaced.size() && LotBuild.Replaced[I])))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld -HeroCorner: %s was given to a lot or kit mesh too; the corner builds its bays."),
				*Utf8(Boxes[I].id));
			return 1;
		}
	}
	// -HeroSubLevel: the bays are built in the sub-level; here each stays a hidden collider (Replaced), so the navmesh
	// goes round them.
	for (size_t I = HeroFirst; bHeroSubLevel && I < Boxes.size(); ++I)
	{
		Replaced[I] = Replaced[I] || HeroBayOf(I) >= 0;
	}
	if (bHeroContent)
	{
		ftcore::HeroLots HeroLots;
		ftcore::heroCornerLots(HeroTune, HeroLots);
		std::string BayIds[ftcore::kHeroBays];
		for (int32 B = 0; B < ftcore::kHeroBays; ++B)
		{
			BayIds[B] = Hero.bays[B].id;
		}
		if (!FTLots::AddHeroLots(*Params, HeroLots, BayIds, Boxes, LotBuild))
		{
			return 1;
		}
		// -Interiors=hero: the rooms go to their bays' lots (the corner's run lays their shells and linings).
		for (int32 B = 0; B < ftcore::kHeroBays; ++B)
		{
			if (bHeroRoom[B] && LotBuild.HeroBayLots[B] >= 0)
			{
				LotBuild.RoomLots.Add(LotBuild.HeroBayLots[B]);
				LotBuild.RoomPlans.push_back(HeroRoomPlans[B]);
				LotBuild.RoomDoorways.push_back(HeroRoomDoorways[B]);
			}
		}
	}
	for (size_t I = 0; I < LotBuild.Replaced.size(); ++I)
	{
		Replaced[I] = Replaced[I] || LotBuild.Replaced[I];
	}
	// Playtest item 3's fix pass (-FloatFix, FTBuildPlinths.h): the floats' bases and piers fixed in Boxes before anything
	// is laid; its added boxes are laid with the plinths below. A kit mesh's box keeps its shape (a box under it instead).
	FTPlinths::FFloatFix FloatFix;
	{
		std::vector<bool> KitFitted(Boxes.size(), false);
		for (const FKitRow& Row : KitRows)
		{
			KitFitted[static_cast<size_t>(Row.BoxAt)] = true;
		}
		const ftcore::MassingGround FixGround{Field.Grid.GetData(), static_cast<size_t>(Field.SamplesX), static_cast<size_t>(Field.SamplesY),
			Field.Spacing, Field.OriginX, Field.OriginY};
		if (!bHeroOnly && !FTPlinths::FixFloats(FixGround, Boxes, Nudges, Visible, KitFitted, FloatFix))
		{
			return 1;
		}
	}
	int32 Named = 0, Kit = 0, Sloped = 0, Nudged = 0, Skipped = 0, BoxesLeft = 0;
	int32 GreyCount[ftcore::kGreyClassCount] = {}; // -Grey: boxes drawn in their grey, by GreyClass, counted where each is spawned
	int32 GreyLeftOut = 0;   // -Grey: visible boxes not built (a walls-table row, or outside the slice)
	int32 GreyNoCollide = 0; // -Grey: water boxes drawn with no collision (ftcore::greyCollides)
	int32 GreyMoored = 0;    // -Grey: skiff boxes drawn colliding but cutting no navmesh (ftcore::greyAffectsNav)
	int32 Tilted = 0;        // flat boxes laid on a grade (rise_u, rise_w), drawn as posed instanced cubes
	int32 NavObstacles = 0, NullStrips = 0;
	int32 InteriorColliders = 0; // -Interiors=hero: the room shells' and floors' hidden colliders laid (strip's run)
	// Every flat box, piece of dressing, placed mesh and road solid below is an instance of its cell
	// (FTCellInstancer.h), made at once before the navmesh; sloped boxes, the hidden walls and the sea stay actors.
	FFTCellInstancer Cells(World, Spawn);
	// The boxes wearing windows, by box (their instances): their data is set once the frontage has said which faces
	// front a street.
	std::vector<FFTCellHandle> Windowed(Boxes.size());
	// -StandIns: the frames built in place of the crane and boat boxes, laid with the dressing below.
	std::vector<ftcore::MassingBox> StandIns;
	int32 StandInBoxes = 0;
	int32 WindowSloped = 0, WindowReplaced = 0;
	for (size_t I = 0; I < Boxes.size(); ++I)
	{
		const ftcore::MassingBox& Box = Boxes[I];
		const ftcore::MassingRole Role = ftcore::massingRole(Box);
		if (!ftcore::massingVisible(Role))
		{
			// Added walls belong in the walls table; the rest are references.
			++Skipped;
			continue;
		}
		ftcore::GreyClass Grey = ftcore::GreyClass::Building;
		if (bGrey)
		{
			Grey = ftcore::greyClassOf(Box, GreyMarksIn);
			if (Grey == ftcore::GreyClass::Skip || !ftcore::greyInSlice(Box, bGreySlice ? &GreySlice : nullptr))
			{
				++GreyLeftOut;
				continue;
			}
		}
		(Role == ftcore::MassingRole::Named ? Named : Kit) += 1;
		BoxesLeft += Replaced[I] ? 0 : 1;
		if (LotBuild.bOn && LotBuild.Replaced[I])
		{
			continue;
		}
		UMaterialInterface* Material = bGrey ? (ftcore::greyIsRoom(Box, GreyMarksIn) ? GreyRoomMat : GreyMat[static_cast<int32>(Grey)])
			: bSurfaces						 ? WearLook(LookSet, Box)
											 : Finish[static_cast<int32>(ftcore::massingFinish(Box))];
		UMaterialInterface* const Rock = bSurfaces ? FTBackdrop::RockFace(Package, Material, Box, LandMaterial) : nullptr;
		UMaterialInterface* const WindowMaterial = bWindows ? WindowLook[static_cast<int32>(ftcore::massingLookSurface(Box))] : nullptr;
		if (WindowMaterial)
		{
			// A kit mesh's box is hidden, and a sloped box's faces aren't the cube's.
			WindowReplaced += Replaced[I] ? 1 : 0;
			WindowSloped += !Replaced[I] && Box.sloped ? 1 : 0;
			Material = !Replaced[I] && !Box.sloped ? WindowMaterial : Material;
		}
		Material = Rock ? Rock : Material;
		// A box a finished mesh stands in for stays as its hidden collider: an imported mesh may bring no simple
		// collision, and the lead would fall through it.
		const FString Id = Replaced[I] ? Utf8(Box.id) + TEXT("-COL") : Utf8(Box.id);
		if (Box.sloped)
		{
			ftcore::MassingMesh Shape;
			const FVector Pivot = SlopedShape(Box, Side, Shape);
			UStaticMesh* Mesh = nullptr;
			if (MeshCache.IsEmpty())
			{
				Mesh = SlopedMesh(Package, FString::Printf(TEXT("SM_Massing_%s"), *Id), RF_Public, Shape, Pivot, Material);
			}
			else
			{
				// Built or found by WarmSlopedCache before the map was replaced.
				const FString CacheName = SlopedCacheName(Shape, Pivot);
				Mesh = LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("%s/%s.%s"), *MeshCache, *CacheName, *CacheName));
				if (!Mesh)
				{
					UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: mesh cache: %s's mesh %s is missing."), *Id, *CacheName);
					return 1;
				}
			}
			AStaticMeshActor* Built = Block(World, Spawn, Mesh, MeshCache.IsEmpty() ? nullptr : Material, Id, Pivot, FVector::OneVector, 0.0);
			if (Replaced[I])
			{
				Built->GetStaticMeshComponent()->SetCastShadow(false);
				Built->SetActorHiddenInGame(true);
			}
			else if (bGrey && !ftcore::greyCollides(Grey))
			{
				// -Grey: water draws with no collision, and cuts no navmesh.
				Built->GetStaticMeshComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				Built->GetStaticMeshComponent()->SetCanEverAffectNavigation(false);
				Built->SetActorEnableCollision(false);
				++GreyNoCollide;
			}
			else if (bGrey && !ftcore::greyAffectsNav(Grey))
			{
				// -Grey: a moored skiff blocks the pawn (a solid to a swimmer, as the water check counts it) and cuts no navmesh.
				Built->GetStaticMeshComponent()->SetCanEverAffectNavigation(false);
				++GreyMoored;
			}
			if (ftcore::massingNavObstacle(Box))
			{
				++NavObstacles;
				NullStrips += AddPlateNavNull(*Built, Box, Side);
			}
			++Sloped;
			// -Grey: counted where a box is drawn in its grey (a hidden collider is not).
			GreyCount[static_cast<int32>(Grey)] += bGrey && !Replaced[I] ? 1 : 0;
			continue;
		}
		if (bStandIns && !Replaced[I] && ftcore::massingStandIn(Box, StandIns))
		{
			++StandInBoxes;
			continue;
		}
		// -Interiors=hero, both runs: a room bay's shell and walk floor as hidden colliders in its -COL box's stead.
		if (bInteriors && HeroBayOf(I) >= 0 && bHeroRoom[HeroBayOf(I)])
		{
			for (const ftcore::InteriorBox& Part : HeroRoomPlans[HeroBayOf(I)].boxes)
			{
				if (Part.part != ftcore::InteriorPart::Shell && Part.part != ftcore::InteriorPart::Walk)
				{
					continue;
				}
				const ftcore::MassingBox& Pb = Part.box;
				const double Ph = Pb.z1 - Pb.z0;
				FFTCellOptions PartOpts;
				PartOpts.Label = Utf8(Box.id) + TEXT("-ROOM-") + Utf8(Pb.id);
				UMaterialInterface* const PartMats[1] = {Material};
				Cells.Add(Cube, PartMats, FTransform(FRotator(0.0, ftcore::massingEngineYaw(Pb.rot), 0.0),
					Cm(ftcore::massingEnginePoint(Side, Pb.cx, Pb.cy, Pb.z0 + Ph * 0.5)), FVector(Pb.sx, Pb.sy, Ph)), {}, EFTCellKind::Hidden, PartOpts);
				++InteriorColliders;
			}
			continue;
		}
		const double Height = FMath::Max(Box.z1 + Nudges[I] - Box.z0, ftcore::kMassingMinHeight);
		Nudged += Nudges[I] != 0.0 || Raises[I] > 0.0 ? 1 : 0;
		// A box a kit mesh stands in for is a hidden collider casting no shadow (EFTCellKind::Hidden).
		const FVector BoxMid = Cm(ftcore::massingEnginePoint(Side, Box.cx, Box.cy, Box.z0 + Height * 0.5));
		FFTCellOptions CellOpts;
		CellOpts.Label = Id;
		UMaterialInterface* const BoxMats[1] = {Material};
		// A row laid on a grade (the table's rise_u and rise_w): the same instanced cube, posed by ftcore::massingCubePose so
		// its top lies on the row's plane. A level row keeps the level transform.
		const bool bTilted = Box.riseU != 0.0 || Box.riseW != 0.0;
		const ftcore::MassingCubePose Pose = ftcore::massingCubePose(Box, Height);
		const FTransform BoxXf = bTilted
			? FTransform(FRotator(Pose.pitch, Pose.yaw, Pose.roll), Cm(ftcore::massingEnginePoint(Side, Box.cx, Box.cy, Box.z0 + Height * 0.5 + Pose.lift)),
				FVector(Pose.scale.x, Pose.scale.y, Pose.scale.z))
			: FTransform(FRotator(0.0, ftcore::massingEngineYaw(Box.rot), 0.0), BoxMid, FVector(Box.sx, Box.sy, Height));
		Tilted += bTilted ? 1 : 0;
		const FFTCellHandle BoxHandle = Cells.Add(Cube, BoxMats, BoxXf, {}, Replaced[I] ? EFTCellKind::Hidden
			: bGrey && !ftcore::greyCollides(Grey)	 ? EFTCellKind::NoCollide // -Grey: water, no collision
			: bGrey && !ftcore::greyAffectsNav(Grey) ? EFTCellKind::Moored	  // -Grey: a skiff, colliding, no navmesh
													 : EFTCellKind::Solid, CellOpts);
		GreyNoCollide += bGrey && !Replaced[I] && !ftcore::greyCollides(Grey) ? 1 : 0;
		GreyMoored += bGrey && !Replaced[I] && ftcore::greyCollides(Grey) && !ftcore::greyAffectsNav(Grey) ? 1 : 0;
		GreyCount[static_cast<int32>(Grey)] += bGrey && !Replaced[I] ? 1 : 0; // -Grey: counted where it is drawn
		if (WindowMaterial && Material == WindowMaterial)
		{
			Windowed[I] = BoxHandle;
		}
		if (ftcore::massingNavObstacle(Box))
		{
			++NavObstacles;
			if (AActor* Holder = Cells.CellAt(BoxMid))
			{
				NullStrips += AddPlateNavNull(*Holder, Box, Side);
			}
		}
	}
	if (bInteriors)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld -Interiors=hero: %d room colliders (shell and walk floor) in the room bays' -COL boxes' stead."),
			InteriorColliders);
	}
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: cover plates: %d boxes are navmesh obstacles, %d null strips (each rising at most "
		"%.2f m, %.2f m past the slab); they keep their collision."), NavObstacles, NullStrips, ftcore::kMassingNullRise, ftcore::kMassingNullMargin);
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: %d flat boxes laid on a grade (rise_u, rise_w), each a posed instanced cube."), Tilted);

	// The kit: each row's mesh in its box's stead. It collides with nothing, its box stopping the lead instead; a box the
	// build doesn't make leaves its mesh without a collider, and says so.
	int32 KitPlaced = 0, KitNoCollider = 0, KitHidden = 0;
	// -NightLamps: the lights under the lamps' heads and their lenses, on kit boxes and as placed pieces.
	int32 NightLampsKit = 0, NightLampsPlaced = 0;
	FNightLampParts LampParts;
	// Every TQ-04 lamp placed (world cm), which -LaneLamps keeps clear of.
	TArray<FVector> LampsAt;
	if (bNightLamps)
	{
		LampParts.Lights = World->SpawnActor<AFTNightLights>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
		if (!LampParts.Lights)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -NightLamps: couldn't spawn the night lights."));
			World->DestroyWorld(false);
			return 1;
		}
		LampParts.Lights->SetActorLabel(TEXT("NightLights"));
		LampParts.Lens = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
		const FString GlowPath = FTScene::NightLampMaterial;
		LampParts.Glow = LoadObject<UMaterialInterface>(nullptr, *(GlowPath + TEXT(".") + FPackageName::GetShortName(GlowPath)), nullptr,
			LOAD_NoWarn | LOAD_Quiet);
	}
	if (!FTLots::Place(LotBuild, Cells, Package, Cube, Side))
	{
		return 1;
	}
	// The proof bay's ceiling fixtures: movable rect lights, warm white, their output written at run time by the lights'
	// share (FTNight::WriteBayLights); the build leaves them at the day's.
	int32 BayLightsSpawned = 0;
	for (const FTLots::FBuild::FBayLight& Fixture : LotBuild.BayLights)
	{
		ARectLight* Lamp = World->SpawnActor<ARectLight>(Fixture.At, Fixture.Turn, Spawn);
		URectLightComponent* Light = Lamp ? Lamp->RectLightComponent.Get() : nullptr;
		if (!Light)
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld -Lots: couldn't spawn a proof bay fixture at %s."), *Fixture.At.ToString());
			continue;
		}
		Lamp->SetActorLabel(FString::Printf(TEXT("GlassProofBayLight_%d"), BayLightsSpawned));
		Lamp->Tags.Add(FTNight::BayLightTag);
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetIntensityUnits(ELightUnits::Lumens);
		Light->SetIntensity(FTNight::BayLampAt(0.f));
		Light->SetSourceWidth(Fixture.WidthCm);
		Light->SetSourceHeight(Fixture.HeightCm);
		Light->SetAttenuationRadius(500.f);
		Light->SetUseTemperature(true);
		Light->SetTemperature(3800.f);
		++BayLightsSpawned;
	}
	if (LotBuild.BayLights.Num() > 0)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld -Lots: %d of %d proof bay fixtures (rect lights, 3800 K; %.0f lm each by day, %.0f by night)."),
			BayLightsSpawned, LotBuild.BayLights.Num(), FTNight::BayLampAt(0.f), FTNight::BayLampAt(1.f));
	}
	if (bGrey)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -Grey: drawn %d ground, %d building, %d landmark and %d enterable boxes (enterable: "
			"climbed kinds, and the enterables list: ids with a door in the doors table or of an interior or terrace kind, not built "
			"interiors); %d left out (a walls-table row, or outside the slice)."), GreyCount[0], GreyCount[1],
			GreyCount[2], GreyCount[3], GreyLeftOut);
		// The cross-check: the Core list (ftcore::greyboxList) on the same table, marks and slice must count what was built.
		std::vector<ftcore::GreyBox> Listed;
		Listed.reserve(Boxes.size());
		ftcore::greyboxList(Boxes, GreyMarksIn, bGreySlice ? &GreySlice : nullptr, Listed);
		const ftcore::GreyCounts ListedCounts = ftcore::greyCounts(Listed);
		ftcore::GreyCounts BuiltCounts;
		for (int32 C = 0; C < ftcore::kGreyClassCount; ++C)
		{
			BuiltCounts.n[C] = GreyCount[C];
		}
		LogGreyClassCounts(GreyCount, ListedCounts, GreyNoCollide, GreyMoored);
		if (!ftcore::greyCountsAgree(ListedCounts, BuiltCounts))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Grey: the boxes drawn do not match the Core list (a classed box not spawned, or "
				"spawned twice); the map is not saved."));
			World->DestroyWorld(false);
			return 1;
		}
		// The figures: the engine cylinder (1 m across and 1 m tall about its middle) at 0.5 x 0.5 x 1.8 m, its foot on the
		// entry's floor, on the default material, no collision (the navmesh doesn't see it).
		std::vector<ftcore::GreyFigure> Figures;
		ftcore::greyFigures(GreyEntries, Figures);
		UStaticMesh* const FigureMesh =
			Figures.empty() ? nullptr : LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"), nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Figures.empty() && !FigureMesh)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Grey: /Engine/BasicShapes/Cylinder didn't load; no figures, the map is not saved."));
			World->DestroyWorld(false);
			return 1;
		}
		for (const ftcore::GreyFigure& Figure : Figures)
		{
			const FString Label = FString::Printf(TEXT("FIG-%s"), UTF8_TO_TCHAR(std::string(Figure.id).c_str()));
			AStaticMeshActor* Body = Block(World, Spawn, FigureMesh, nullptr, Label,
				Cm(ftcore::massingEnginePoint(Side, Figure.x, Figure.y, Figure.z + Figure.height * 0.5)), FVector(0.5, 0.5, Figure.height), 0.0);
			Body->SetActorEnableCollision(false);
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -Grey: %d figures, %.1f m tall, %.1f m outside their entries%s."),
			static_cast<int32>(Figures.size()), ftcore::kGreyFigureHeight, ftcore::kGreyFigureOut, Figures.empty() ? TEXT(" (no -Entries)") : TEXT(""));
		// -Rooms: one movable point light a room, under its ceiling's middle (ftcore::GreyLight), white, in lumens by its
		// floor area, reaching its far corners: a buried room has no other light.
		int32 RoomLights = 0;
		for (const ftcore::GreyLight& Lamp : GreyRoomsBuilt.lights)
		{
			const ftcore::GreyRoomPlan& Plan = GreyRoomsBuilt.plans[Lamp.room];
			const FString Label = FString::Printf(TEXT("ROOMLIGHT-%s"), UTF8_TO_TCHAR(GreyRoomRows[Lamp.room].room.c_str()));
			APointLight* Light = World->SpawnActor<APointLight>(Cm(ftcore::massingEnginePoint(Side, Lamp.x, Lamp.y, Lamp.z)), FRotator::ZeroRotator, Spawn);
			UPointLightComponent* Bulb = Light ? Cast<UPointLightComponent>(Light->GetLightComponent()) : nullptr;
			if (!Bulb)
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -Rooms: couldn't spawn %s; the map is not saved."), *Label);
				World->DestroyWorld(false);
				return 1;
			}
			const double Reach = 0.5 * FMath::Sqrt(Plan.size[0] * Plan.size[0] + Plan.size[1] * Plan.size[1] + Plan.size[2] * Plan.size[2]) + 1.0;
			const double Lumens = FMath::Max(kGreyRoomLumensMin, kGreyRoomLumensPerM2 * Plan.size[0] * Plan.size[1]);
			Light->SetActorLabel(Label);
			Bulb->SetMobility(EComponentMobility::Movable);
			Bulb->SetIntensityUnits(ELightUnits::Lumens);
			Bulb->SetIntensity(static_cast<float>(Lumens));
			Bulb->SetAttenuationRadius(static_cast<float>(Reach * 100.0));
			Bulb->SetUseTemperature(true);
			Bulb->SetTemperature(5000.f);
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -Rooms: %s at %.2f, %.2f, %.2f m; %.0f lm, reach %.1f m."), *Label, Lamp.x, Lamp.y,
				Lamp.z, Lumens, Reach);
			++RoomLights;
		}
		if (!GreyRoomsBuilt.lights.empty())
		{
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -Rooms: %d of %d room lights spawned."), RoomLights,
				static_cast<int32>(GreyRoomsBuilt.lights.size()));
		}
	}
	TMap<int32, int32> KitOnBox;
	TMap<FString, int32> KitPerAsset;
	int32 KitStretched = 0;
	for (const FKitRow& Row : KitRows)
	{
		const ftcore::MassingBox& Box = Boxes[static_cast<size_t>(Row.BoxAt)];
		if (Row.bHide)
		{
			++KitHidden;
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: kit %s: hidden, another row's mesh standing in for it (z %.1f to %.1f)."), *Row.Box,
				Box.z0, Box.z1);
			continue;
		}
		const FBox Bounds = Row.Mesh->GetBoundingBox();
		const ftcore::MassingVec MeshMin{Bounds.Min.X / 100.0, Bounds.Min.Y / 100.0, Bounds.Min.Z / 100.0};
		const ftcore::MassingVec MeshMax{Bounds.Max.X / 100.0, Bounds.Max.Y / 100.0, Bounds.Max.Z / 100.0};
		ftcore::MassingKitPlace Place;
		if (!ftcore::massingKitPlacement(Box, Side, MeshMin, MeshMax, Row.bFit, Row.Turn, Row.Dz, Place))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: %s has no size to place (%.2f x %.2f x %.2f m)."), *Row.Box, *Row.Asset,
				MeshMax.x - MeshMin.x, MeshMax.y - MeshMin.y, MeshMax.z - MeshMin.z);
			World->DestroyWorld(false);
			return 1;
		}
		// The size check (ftcore::massingKitSizeCheck): a piece stretched unevenly to its box, largest scale factor over
		// the smallest past kMassingKitStretchMax, is named with its three factors; the run fails after the loop, before
		// the map is saved.
		const ftcore::MassingKitSize Size = ftcore::massingKitSizeCheck(Place);
		if (Size.fail)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: kit %s: %s scale %.3f, %.3f, %.3f: largest over smallest %.3f, past %.2f (%s; the %s axis)."),
				*Row.Box, *Row.Asset, Place.scale.x, Place.scale.y, Place.scale.z, Size.ratio, ftcore::kMassingKitStretchMax,
				UTF8_TO_TCHAR(ftcore::massingKitSizeReason(Size.issue)), Size.stretchAxis == 0 ? TEXT("x") : Size.stretchAxis == 1 ? TEXT("y") : TEXT("z"));
			++KitStretched;
		}
		// A second mesh on one box takes a suffix, as an actor's label is its id.
		const int32 OnBox = ++KitOnBox.FindOrAdd(Row.BoxAt);
		const FString Label = OnBox == 1 ? Row.Box : FString::Printf(TEXT("%s-%d"), *Row.Box, OnBox);
		const FTransform KitXf(FRotator(0.0, Place.yaw, 0.0), Cm(Place.at), FVector(Place.scale.x, Place.scale.y, Place.scale.z));
		FFTCellOptions KitOpts;
		KitOpts.Label = Label;
		Cells.Add(Row.Mesh, {}, KitXf, {}, EFTCellKind::NoCollide, KitOpts);
		if (Row.Mesh->GetPathName().Contains(kNightLampMesh))
		{
			LampsAt.Add(KitXf.GetLocation());
			if (bNightLamps)
			{
				NightLamp(LampParts, *Row.Mesh, KitXf);
				++NightLampsKit;
			}
		}
		const bool bCollider = ftcore::massingVisible(ftcore::massingRole(Box));
		KitNoCollider += bCollider ? 0 : 1;
		++KitPlaced;
		++KitPerAsset.FindOrAdd(Row.Asset);
		UE_LOG(LogForgottenThird, Display,
			TEXT("FTBuildMassingWorld: kit %s: %s, %.1f x %.1f x %.1f m in a box %.1f x %.1f m, z %.1f to %.1f; scale %.2f, %.2f, %.2f, yaw %.1f, "
				 "bottom at %.1f m%s."),
			*Label, *Row.Asset, MeshMax.x - MeshMin.x, MeshMax.y - MeshMin.y, MeshMax.z - MeshMin.z, Box.sx, Box.sy, Box.z0, Box.z1, Place.scale.x,
			Place.scale.y, Place.scale.z, Place.yaw, Place.at.z + MeshMin.z * Place.scale.z, bCollider ? TEXT("") : TEXT("; its box isn't built, so no collider"));
	}
	KitPerAsset.KeySort(TLess<FString>());
	for (const TPair<FString, int32>& Pair : KitPerAsset)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: kit %s stands in for %d boxes."), *Pair.Key, Pair.Value);
	}
	if (KitStretched > 0)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %d kit pieces stretched past %.2f (named above); the map is not saved."), KitStretched,
			ftcore::kMassingKitStretchMax);
		World->DestroyWorld(false);
		return 1;
	}

	// What the dressing and the street furniture stand on: the visible boxes, tops as built (nudged apart and up off the
	// ground), and the ground.
	std::vector<ftcore::MassingBox> Built = Boxes;
	for (size_t I = 0; I < Built.size(); ++I)
	{
		Built[I].z1 += Nudges[I];
	}
	const ftcore::MassingGround Ground{Field.Grid.GetData(), static_cast<size_t>(Field.SamplesX), static_cast<size_t>(Field.SamplesY), Field.Spacing,
		Field.OriginX, Field.OriginY};
	Cells.SetGround(Ground, Side); // walked pieces lying on the ground cast no shadow (FTCellInstancer.h)
	// The slots that glow at night wear the street lamps' head master (the window collection's Night).
	UMaterialInterface* const NightGlow = LoadObject<UMaterialInterface>(nullptr,
		*(FString(FTScene::NightLampMaterial) + TEXT(".") + FPackageName::GetShortName(FTScene::NightLampMaterial)), nullptr, LOAD_NoWarn | LOAD_Quiet);
	const TArray<FName> GlowSlots = {FName(TEXT("clock_face")), FName(TEXT("tower_lamp_glass")), FName(TEXT("lamp_glass"))};
	const auto LoadMesh = [](const FString& Path) -> UStaticMesh*
	{
		const FString Object = Path.Contains(TEXT(".")) ? Path : Path + TEXT(".") + FPackageName::GetShortName(Path);
		return LoadObject<UStaticMesh>(nullptr, *Object, nullptr, LOAD_NoWarn | LOAD_Quiet);
	};
	if (!ClockBox.IsEmpty())
	{
		TArray<FString> Paths;
		ClockMeshes.ParseIntoArray(Paths, TEXT(";"));
		double DialHeight = 25.4, DialOut = 4.085;
		if (!ClockDialText.IsEmpty())
		{
			FString H, O;
			if (!ClockDialText.Split(TEXT(","), &H, &O) || !LexTryParseString(DialHeight, *H) || !LexTryParseString(DialOut, *O))
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -ClockDial wants <height m>,<out m>: '%s'."), *ClockDialText);
				World->DestroyWorld(false);
				return 1;
			}
		}
		const ftcore::MassingBox* On = nullptr;
		for (const ftcore::MassingBox& Box : Boxes)
		{
			On = Box.id == TCHAR_TO_UTF8(*ClockBox) ? &Box : On;
		}
		UStaticMesh* const TowerMesh = Paths.Num() == 3 ? LoadMesh(Paths[0]) : nullptr;
		UStaticMesh* const HourMesh = Paths.Num() == 3 ? LoadMesh(Paths[1]) : nullptr;
		UStaticMesh* const MinuteMesh = Paths.Num() == 3 ? LoadMesh(Paths[2]) : nullptr;
		if (!On || !TowerMesh || !HourMesh || !MinuteMesh)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -ClockTower=%s: %s."), *ClockBox,
				!On ? TEXT("no such box") : TEXT("-ClockMeshes needs three static meshes that load: tower;hour hand;minute hand"));
			World->DestroyWorld(false);
			return 1;
		}
		const FVector At = Cm(ftcore::massingEnginePoint(Side, On->cx, On->cy, On->z0));
		AFTClockTower* Clock = World->SpawnActor<AFTClockTower>(At, FRotator(0.0, ClockTurn, 0.0), Spawn);
		if (!Clock)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: -ClockTower: couldn't spawn the clock tower."));
			World->DestroyWorld(false);
			return 1;
		}
		Clock->SetActorLabel(TEXT("ClockTower"));
		Clock->Setup(TowerMesh, HourMesh, MinuteMesh, DialHeight * 100.0, DialOut * 100.0, NightGlow, GlowSlots);
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: clock tower on %s at plan %.1f, %.1f, bottom %.2f m, yaw %.1f; dials at %.2f m, %.3f m out; "
			"night glow %s."), *ClockBox, On->cx, On->cy, On->z0, ClockTurn, DialHeight, DialOut, NightGlow ? TEXT("on") : TEXT("MISSING"));
	}
	if (!PiecesFile.IsEmpty())
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *PiecesFile))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: couldn't read '%s'."), *PiecesFile);
			World->DestroyWorld(false);
			return 1;
		}
		TArray<FString> Lines;
		Text.ParseIntoArrayLines(Lines);
		int32 Placed = 0;
		TArray<int32> Col;
		for (const FString& Raw : Lines)
		{
			const FString Line = Raw.TrimStartAndEnd();
			if (Line.IsEmpty() || Line.StartsWith(TEXT("#")))
			{
				continue;
			}
			TArray<FString> F;
			Line.ParseIntoArray(F, TEXT(","), false);
			for (FString& Cell : F)
			{
				Cell.TrimStartAndEndInline();
			}
			if (Col.IsEmpty())
			{
				for (const TCHAR* Name : {TEXT("asset"), TEXT("x"), TEXT("y"), TEXT("z"), TEXT("turn"), TEXT("kind")})
				{
					Col.Add(F.IndexOfByKey(Name));
				}
				if (Col.Contains(INDEX_NONE))
				{
					UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s needs the columns asset, x, y, z, turn, kind."), *PiecesFile);
					World->DestroyWorld(false);
					return 1;
				}
				continue;
			}
			const auto Get = [&](int32 C) { return F.IsValidIndex(Col[C]) ? F[Col[C]] : FString(); };
			double X = 0.0, Y = 0.0, Z = 0.0, Turn = 0.0;
			const FString ZText = Get(3), Kind = Get(5);
			UStaticMesh* const Mesh = LoadMesh(Get(0));
			const bool bNumbers = LexTryParseString(X, *Get(1)) && LexTryParseString(Y, *Get(2)) && (ZText.IsEmpty() || LexTryParseString(Z, *ZText)) &&
				(Get(4).IsEmpty() || LexTryParseString(Turn, *Get(4)));
			if (!Mesh || !bNumbers || !(Kind == TEXT("solid") || Kind == TEXT("walk") || Kind == TEXT("none")))
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: a piece needs a mesh that loads, numbers and kind solid, walk or none: '%s'."),
					*PiecesFile, *Line);
				World->DestroyWorld(false);
				return 1;
			}
			if (ZText.IsEmpty())
			{
				Z = ftcore::massingGroundAt(Ground.grid, Ground.samplesX, Ground.samplesY, Ground.spacing, Ground.originX, Ground.originY, X, Y);
			}
			TArray<UMaterialInterface*, TInlineAllocator<16>> Mats;
			const TArray<FStaticMaterial>& Slots = Mesh->GetStaticMaterials();
			for (const FStaticMaterial& Slot : Slots)
			{
				Mats.Add(NightGlow && GlowSlots.Contains(Slot.MaterialSlotName) ? NightGlow : nullptr);
			}
			FFTCellOptions PieceOpts;
			PieceOpts.Cull = EFTCellCull::Prop;
			PieceOpts.Label = FString::Printf(TEXT("PIECE-%d"), Placed + 1);
			Cells.Add(Mesh, Mats, FTransform(FRotator(0.0, Turn, 0.0), Cm(ftcore::massingEnginePoint(Side, X, Y, Z))), {},
				Kind == TEXT("solid") ? EFTCellKind::Solid : Kind == TEXT("walk") ? EFTCellKind::Walk : EFTCellKind::NoCollide, PieceOpts);
			++Placed;
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: pieces: %d placed from %s."), Placed, *FPaths::GetCleanFilename(PiecesFile));
	}
	// The room the dressing takes: the frontage and the props keep out of it.
	std::vector<ftcore::MassingFoot> Taken;
	// A box of dressing as the engine's cube, wearing its surface and colliding as the boxes do, tilted to its grade when it
	// has one (a kerb along a sloping street, a pad on sloping ground: ftcore::massingCubePose). It stays out of the boxes
	// table.
	// An instance of its cell: Kind says how it collides (Walk for what is walked on), Cull how far it is drawn.
	const auto LayCubeWearing = [&](const ftcore::MassingBox& Box, UMaterialInterface* Material, EFTCellKind Kind, EFTCellCull Cull)
	{
		UMaterialInterface* const CubeMats[1] = {Material};
		const double Height = FMath::Max(Box.z1 - Box.z0, ftcore::kMassingMinHeight);
		const ftcore::MassingCubePose Pose = ftcore::massingCubePose(Box, Height);
		FFTCellOptions CubeOpts;
		CubeOpts.Cull = Cull;
		CubeOpts.Label = Utf8(Box.id);
		Cells.Add(Cube, CubeMats,
			FTransform(FRotator(Pose.pitch, Pose.yaw, Pose.roll), Cm(ftcore::massingEnginePoint(Side, Box.cx, Box.cy, Box.z0 + Height * 0.5 + Pose.lift)),
				FVector(Pose.scale.x, Pose.scale.y, Pose.scale.z)),
			{}, Kind, CubeOpts);
	};
	const auto LayCube = [&](const ftcore::MassingBox& Box, EFTCellKind Kind, EFTCellCull Cull)
	{
		LayCubeWearing(Box, bSurfaces ? WearLook(LookSet, Box) : Finish[static_cast<int32>(ftcore::massingFinish(Box))], Kind, Cull);
	};
	// A dressing box that takes room from the props: a kerb, or a quay's rail, post or bollard.
	const auto Dress = [&](const ftcore::MassingBox& Box, EFTCellKind Kind, EFTCellCull Cull)
	{
		LayCube(Box, Kind, Cull);
		Taken.push_back(ftcore::massingBoxFoot(Box));
	};
	// A box of dressing that takes no room from the props: a frontage piece's paving pad, a roof's rail or clutter.
	const auto Lay = [&](const ftcore::MassingBox& Box, EFTCellKind Kind, EFTCellCull Cull)
	{
		LayCube(Box, Kind, Cull);
	};
	if (bStandIns)
	{
		for (const ftcore::MassingBox& Piece : StandIns)
		{
			LayCube(Piece, EFTCellKind::Solid, EFTCellCull::None);
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: stand-ins: %d crane and boat boxes built as %d frame pieces in place of solids."),
			StandInBoxes, static_cast<int32>(StandIns.size()));
	}
	// -HeroCorner: the lane's setts (walked on, the props kept off it), the eave, the lanterns and their strings, and the
	// strings' lamp slots. A surface or mesh that isn't built or imported yet is logged and left out.
	if (bHeroCorner)
	{
		// The corner's lane and the camera's foreground south of it: kept clear of parked cars, scooters and props (the
		// strip's run too, under its sub-level), never built.
		Taken.push_back(ftcore::massingBoxFoot(Hero.pave));
		Taken.push_back(ftcore::massingBoxFoot(Hero.nearClear));
	}
	if (bHeroContent)
	{
		const auto LoadSurface = [](const TCHAR* Id) -> UMaterialInterface*
		{
			const FString Package = FTScene::SurfaceInstancePackage(Id);
			return LoadObject<UMaterialInterface>(nullptr, *(Package + TEXT(".") + FPackageName::GetShortName(Package)), nullptr, LOAD_NoWarn | LOAD_Quiet);
		};
		UMaterialInterface* const Setts = LoadSurface(TEXT("solhaven_granite_sett"));
		UMaterialInterface* const Timber = LoadSurface(TEXT("solhaven_oak_plank"));
		LayCubeWearing(Hero.pave, Setts ? Setts : (bSurfaces ? WearLook(LookSet, Hero.pave) : Finish[static_cast<int32>(ftcore::massingFinish(Hero.pave))]),
			EFTCellKind::Walk, EFTCellCull::None);
		for (int32 R = 0; R < Hero.eaveCount; ++R)
		{
			const ftcore::MassingBox& Eave = Hero.eaves[R];
			LayCubeWearing(Eave, Timber ? Timber : (bSurfaces ? WearLook(LookSet, Eave) : Finish[static_cast<int32>(ftcore::massingFinish(Eave))]),
				EFTCellKind::Solid, EFTCellCull::None);
		}
		// The first bay's south end wall, board-and-batten in the eave's timber (from the lane's south end it was bare stucco).
		for (int32 C = 0; C < Hero.endCladCount; ++C)
		{
			const ftcore::MassingBox& Clad = Hero.endClad[C];
			LayCubeWearing(Clad, Timber ? Timber : (bSurfaces ? WearLook(LookSet, Clad) : Finish[static_cast<int32>(ftcore::massingFinish(Clad))]),
				EFTCellKind::Solid, EFTCellCull::None);
		}
		// The meshes (tools/hero_corner_props.py, FTImportProp -Dest=/Game/Props/HeroCorner): each one's origin is its hook
		// (a lantern's top), its foot (a post) or its facade end (a cable, running along +X). Their paper slots wear the
		// night glow. The glTF import puts each file's mesh under <Dest>/<file>/StaticMeshes/<mesh>; a mesh moved up to
		// <Dest>/<mesh> is taken too.
		const auto HeroMesh = [&](const TCHAR* Name) -> UStaticMesh*
		{
			const FString Root = FString(TEXT("/Game/Props/HeroCorner/")) + Name;
			UStaticMesh* Mesh = LoadMesh(Root + TEXT("/StaticMeshes/") + Name);
			if (!Mesh)
			{
				Mesh = LoadMesh(Root);
			}
			if (!Mesh)
			{
				UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld -HeroCorner: %s/StaticMeshes/%s isn't imported; left out."), *Root, Name);
			}
			return Mesh;
		};
		int32 HeroPieces = 0;
		// The lanterns' paper: the night lamp head master at the spec's amber and strength, so the paper's ribs and form
		// read at a metre (the street lamps' own heads keep the master's defaults).
		const ftcore::HeroCornerSpec& HeroSpec = HeroTune;
		UStaticMesh* const Large = HeroMesh(TEXT("SM_HC_LanternLarge"));
		UStaticMesh* const Small = HeroMesh(TEXT("SM_HC_LanternSmall"));
		// One paper instance per lantern mesh: the ribs' pitch and origin come from the mesh's own bounds (hero_corner_props.py
		// draws a lantern of height h from its hook's top at 0 down to its tassel at -1.1 h, 12 ribs over the paper from
		// -0.925 h to -0.125 h, so a rib every h / 15 from -0.925 h), the same for the large and the small.
		const auto MakePaper = [&](UStaticMesh* Mesh, const TCHAR* Name) -> UMaterialInterface*
		{
			if (!NightGlow)
			{
				return nullptr;
			}
			UMaterialInstanceConstant* Paper = NewObject<UMaterialInstanceConstant>(Package, Name, RF_Public);
			Paper->SetParentEditorOnly(NightGlow);
			Paper->SetVectorParameterValueEditorOnly(FMaterialParameterInfo(TEXT("LampBase")),
				FLinearColor(HeroSpec.lanternBase[0], HeroSpec.lanternBase[1], HeroSpec.lanternBase[2]));
			Paper->SetVectorParameterValueEditorOnly(FMaterialParameterInfo(TEXT("LampColor")),
				FLinearColor(HeroSpec.lanternColour[0], HeroSpec.lanternColour[1], HeroSpec.lanternColour[2]));
			Paper->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("LampStrength")), HeroSpec.lanternGlow);
			const FBox Box = Mesh ? Mesh->GetBoundingBox() : FBox(FVector(0.0), FVector(0.0));
			const double H = Box.GetSize().Z / 1.1; // the lantern's height (cm), tassel left out
			const float Pitch = static_cast<float>(HeroLanternRibPitch * 100.0 * H / 60.0);
			const float Origin = static_cast<float>(Box.Max.Z - 0.925 * H);
			Paper->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("LampEdge")), HeroLanternEdge);
			Paper->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("LampEdgePower")), HeroLanternEdgePow);
			Paper->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("LampRibs")), H > 1.0 ? HeroLanternRibs : 0.f);
			Paper->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("LampRibPitch")), FMath::Max(Pitch, 0.1f));
			Paper->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("LampRibOrigin")), Origin);
			Paper->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("LampRibWidth")), HeroLanternRibWidth);
			Paper->PostEditChange();
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld -HeroCorner: %s: glow %.2f, edge %.2f power %.2f, ribs %.2f every %.2f cm "
				"from %.1f cm (mesh %.1f cm tall), width %.2f."), Name, HeroSpec.lanternGlow, HeroLanternEdge, HeroLanternEdgePow,
				H > 1.0 ? HeroLanternRibs : 0.f, Pitch, Origin, H, HeroLanternRibWidth);
			return Paper;
		};
		UMaterialInterface* const LargePaper = MakePaper(Large, TEXT("MI_HC_LanternPaper"));
		UMaterialInterface* const SmallPaper = MakePaper(Small, TEXT("MI_HC_LanternPaperSmall"));
		UStaticMesh* const LargeMark = HeroMesh(TEXT("SM_HC_LanternLargeMark"));
		// -HeroLanternLumen=false leaves the lanterns out of ray tracing and the Lumen scene (the A/B for the wet streak
		// bar): by default they are emissive light sources, so a puddle's reflection ray finds one off screen.
		bool bLanternLumen = true;
		FParse::Bool(*Params, TEXT("HeroLanternLumen="), bLanternLumen);
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: hero lanterns %s."),
			bLanternLumen ? TEXT("emissive light sources (ray traced, Lumen cards)") : TEXT("out of ray tracing and the Lumen scene"));
		// A hero piece at a plan point, turned to an engine yaw; lanterns cast no shadow, the dressing does.
		const auto PlaceHero = [&](UStaticMesh* Mesh, const ftcore::HeroPoint& At, double EngineYaw, const TCHAR* Label, double Scale = 1.0,
			bool bShadow = false)
		{
			if (!Mesh)
			{
				return;
			}
			UMaterialInterface* const LanternGlow = Mesh == Small ? SmallPaper : LargePaper;
			TArray<UMaterialInterface*, TInlineAllocator<8>> Mats;
			for (const FStaticMaterial& Slot : Mesh->GetStaticMaterials())
			{
				const bool bPaper = Slot.MaterialSlotName.ToString().Contains(TEXT("paper"));
				Mats.Add(bPaper && LanternGlow ? LanternGlow : (NightGlow && GlowSlots.Contains(Slot.MaterialSlotName) ? NightGlow : nullptr));
			}
			FFTCellOptions Opts;
			Opts.Cull = EFTCellCull::Prop;
			Opts.bCastShadow = bShadow;
			Opts.bEmissive = bLanternLumen && (Mesh == Large || Mesh == Small || Mesh == LargeMark);
			Opts.Label = FString::Printf(TEXT("%s-%d"), Label, HeroPieces + 1);
			Cells.Add(Mesh, Mats, FTransform(FRotator(0.0, EngineYaw, 0.0), Cm(ftcore::massingEnginePoint(Side, At.x, At.y, At.z)),
				FVector(Scale)), {}, EFTCellKind::NoCollide, Opts);
			++HeroPieces;
		};
		UStaticMesh* const Post = HeroMesh(TEXT("SM_HC_StringPost"));
		// Step 2: one large lantern in three carries an invented mark (its own mesh, when imported).
		int32 LargeIndex = 0, MarkedLanterns = 0;
		for (size_t L = 0; L < Hero.lanternCount; ++L)
		{
			const ftcore::HeroLantern& Lantern = Hero.lanterns[L];
			UStaticMesh* Mesh = Lantern.large ? Large : Small;
			if (Lantern.large && ftcore::heroLanternMarked(LargeIndex++) && LargeMark)
			{
				Mesh = LargeMark;
				++MarkedLanterns;
			}
			PlaceHero(Mesh, Lantern.hook, 0.0, Lantern.large ? TEXT("HC-LANTERN") : TEXT("HC-STRINGLANTERN"), Lantern.scale);
		}
		// Step 2 (2026-11-16): the lane's dressing (ftcore::heroCornerDressing): signs, banners, clutter, the gate with its
		// lanterns, two scooters; the bicycle from the kit, the scooters from TQ-16. A piece whose mesh isn't imported is
		// left out (logged once each).
		UStaticMesh* const Bicycle = LoadMesh(TEXT("/Game/Props/BKIT/BICYCLE/StaticMeshes/BICYCLE"));
		UStaticMesh* const Scooter = LoadMesh(TEXT("/Game/Props/TQ-16/scooter_downpipe_TQ-16_e4_import/StaticMeshes/SM_TQ16_scooter"));
		TMap<int32, UStaticMesh*> DressMeshes;
		ftcore::HeroItem Dressing[ftcore::kHeroDressingMax];
		const int32 DressCount = ftcore::heroCornerDressing(HeroSpec, Hero, Dressing, ftcore::kHeroDressingMax);
		int32 Dressed = 0;
		for (int32 D = 0; D < DressCount; ++D)
		{
			const ftcore::HeroItem& Item = Dressing[D];
			UStaticMesh* Mesh = nullptr;
			switch (Item.piece)
			{
			case ftcore::HeroPiece::Bicycle: Mesh = Bicycle; break;
			case ftcore::HeroPiece::Scooter: Mesh = Scooter; break;
			case ftcore::HeroPiece::GateLantern: Mesh = Item.marked && LargeMark ? LargeMark : Large; break;
			default:
			{
				const int32 Key = static_cast<int32>(Item.piece);
				if (UStaticMesh** Found = DressMeshes.Find(Key))
				{
					Mesh = *Found;
				}
				else
				{
					Mesh = DressMeshes.Add(Key, HeroMesh(*(FString(TEXT("SM_HC_")) + UTF8_TO_TCHAR(ftcore::heroPieceName(Item.piece)))));
				}
			}
			}
			if (!Mesh)
			{
				continue;
			}
			const bool bLantern = Item.piece == ftcore::HeroPiece::GateLantern;
			PlaceHero(Mesh, Item.at, FTLots::HeroPropYaw(Item.faceX, Item.faceY, LotBuild.HeroPropTurn),
				*(FString(TEXT("HC-")) + UTF8_TO_TCHAR(ftcore::heroPieceName(Item.piece))), Item.scale, !bLantern);
			++Dressed;
		}
		// Step 3 (2026-11-17): the frontage clutter (Data/Field/hero_frontage.csv, ftcore::heroFrontageParse): drums, bins,
		// downpipes, awnings, sack piles, crates, buckets and a bench (SM_HC_*), AC units, a vending machine and planters
		// from the building kit. ftcore::heroFrontageCheck drops a row that would hit the dressing, a lantern, a lit
		// entrance or the lead's corridor. -HeroFrontage=false leaves them out.
		int32 FrontPlaced = 0, FrontRows = 0, FrontMissing = 0;
		bool bFrontage = true;
		FParse::Bool(*Params, TEXT("HeroFrontage="), bFrontage);
		FString FrontText;
		const FString FrontPath = FPaths::ProjectDir() / TEXT("Data/Field/hero_frontage.csv");
		if (bFrontage && FFileHelper::LoadFileToString(FrontText, *FrontPath))
		{
			const FTCHARToUTF8 FrontUtf8(*FrontText);
			ftcore::HeroItem Front[ftcore::kHeroFrontageMax];
			int BadLine = 0;
			FrontRows = ftcore::heroFrontageParse(std::string_view(FrontUtf8.Get(), FrontUtf8.Length()), HeroSpec, Front,
				ftcore::kHeroFrontageMax, &BadLine);
			if (FrontRows < 0)
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld -HeroCorner: %s line %d is malformed; no frontage laid."), *FrontPath, BadLine);
				FrontRows = 0;
			}
			bool Keep[ftcore::kHeroFrontageMax] = {};
			const ftcore::HeroFrontageCheck FrontCheck = ftcore::heroFrontageCheck(HeroSpec, Hero, Front, FrontRows, Dressing, DressCount, Keep);
			UStaticMesh* const AcUnit = LoadMesh(TEXT("/Game/Props/BKIT/AC_UNIT/StaticMeshes/AC_UNIT"));
			UStaticMesh* const Vending = LoadMesh(TEXT("/Game/Props/BKIT/VENDING/StaticMeshes/VENDING"));
			UStaticMesh* const Planter = LoadMesh(TEXT("/Game/Props/BKIT/PLANTERS/StaticMeshes/PLANTERS"));
			for (int32 F = 0; F < FrontRows; ++F)
			{
				const ftcore::HeroItem& Item = Front[F];
				if (!Keep[F])
				{
					continue;
				}
				UStaticMesh* Mesh = nullptr;
				switch (Item.piece)
				{
				case ftcore::HeroPiece::AcUnit: Mesh = AcUnit; break;
				case ftcore::HeroPiece::Vending: Mesh = Vending; break;
				case ftcore::HeroPiece::Planter: Mesh = Planter; break;
				default:
				{
					const int32 Key = static_cast<int32>(Item.piece);
					if (UStaticMesh** Found = DressMeshes.Find(Key))
					{
						Mesh = *Found;
					}
					else
					{
						Mesh = DressMeshes.Add(Key, HeroMesh(*(FString(TEXT("SM_HC_")) + UTF8_TO_TCHAR(ftcore::heroPieceName(Item.piece)))));
					}
				}
				}
				if (!Mesh)
				{
					++FrontMissing;
					continue;
				}
				PlaceHero(Mesh, Item.at, FTLots::HeroPropYaw(Item.faceX, Item.faceY, LotBuild.HeroPropTurn),
					*(FString(TEXT("HC-F-")) + UTF8_TO_TCHAR(ftcore::heroPieceName(Item.piece))), Item.scale, true);
				++FrontPlaced;
			}
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld -HeroCorner: frontage %d of %d rows placed, %d dropped (first row %d, "
				"hit %d), %d without a mesh; longest bare run %.2f m from y %.2f."), FrontPlaced, FrontRows, FrontCheck.dropped,
				FrontCheck.firstDropped, FrontCheck.clashWith, FrontMissing, FrontCheck.longestBare, FrontCheck.bareFrom);
		}
		else if (bFrontage)
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld -HeroCorner: %s not found; no frontage laid."), *FrontPath);
		}
		// The lit rooms' lamps (paper in its glow), figure and steam, laid out by FTLots::Place.
		USkeletalMesh* const Human = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/TestHuman/test_human/SkeletalMeshes/test_human.test_human"),
			nullptr, LOAD_NoWarn | LOAD_Quiet);
		UAnimSequence* const HumanIdle = LoadObject<UAnimSequence>(nullptr,
			TEXT("/Game/Characters/TestHuman/test_human/SkeletalMeshes/test_humanidle.test_humanidle"), nullptr, LOAD_NoWarn | LOAD_Quiet);
		UNiagaraSystem* const Steam = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Game/VFX/NS_eatery_steam.NS_eatery_steam"), nullptr, LOAD_NoWarn | LOAD_Quiet);
		// The cook in dark work clothes on every slot (an indigo charcoal, linear 0.035 to 0.05), so against the lit room it
		// reads as a figure in shadow, not the test human's pale shirt and skin.
		UMaterialInstanceConstant* CookCloth = nullptr;
		if (UMaterialInterface* const CookParent = LoadObject<UMaterialInterface>(nullptr,
				TEXT("/Game/Characters/Shared/Materials/M_FTCharacter.M_FTCharacter"), nullptr, LOAD_NoWarn | LOAD_Quiet))
		{
			CookCloth = NewObject<UMaterialInstanceConstant>(Package, TEXT("MI_HC_CookCloth"), RF_Public);
			CookCloth->SetParentEditorOnly(CookParent);
			CookCloth->SetVectorParameterValueEditorOnly(FMaterialParameterInfo(TEXT("BaseColor")), FLinearColor(0.035f, 0.036f, 0.05f));
			CookCloth->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("Roughness")), 0.85f);
			CookCloth->PostEditChange();
		}
		int32 RoomSpawns = 0;
		for (const FTLots::FBuild::FHeroSpawn& Item : LotBuild.HeroSpawns)
		{
			const FRotator Turn(0.0, Item.Yaw, 0.0);
			if (Item.Piece == ftcore::HeroPiece::Lantern && Small)
			{
				TArray<UMaterialInterface*, TInlineAllocator<8>> Mats;
				for (const FStaticMaterial& Slot : Small->GetStaticMaterials())
				{
					Mats.Add(Slot.MaterialSlotName.ToString().Contains(TEXT("paper")) ? SmallPaper : nullptr);
				}
				FFTCellOptions Opts;
				Opts.Cull = EFTCellCull::Prop;
				Opts.bCastShadow = false;
				Opts.Label = FString::Printf(TEXT("HC-ROOMLANTERN-%d"), RoomSpawns + 1);
				Cells.Add(Small, Mats, FTransform(Turn, Item.At), {}, EFTCellKind::NoCollide, Opts);
				++RoomSpawns;
			}
			else if (Item.Piece == ftcore::HeroPiece::Figure && Human)
			{
				// The eatery's cook: the test human in its idle (no working clip yet), turned three-quarter to its pot (its mesh
				// faces +Y at yaw 0, like the props), in dark clothes.
				ASkeletalMeshActor* Cook = World->SpawnActor<ASkeletalMeshActor>(Item.At, Turn, Spawn);
				if (USkeletalMeshComponent* Body = Cook ? Cook->GetSkeletalMeshComponent() : nullptr)
				{
					Cook->SetActorLabel(TEXT("HC-EateryCook"));
					Body->SetSkeletalMesh(Human);
					for (int32 M = 0; CookCloth && M < Body->GetNumMaterials(); ++M)
					{
						Body->SetMaterial(M, CookCloth);
					}
					if (HumanIdle)
					{
						Body->SetAnimationMode(EAnimationMode::AnimationSingleNode);
						Body->AnimationData.AnimToPlay = HumanIdle;
						Body->AnimationData.bSavedLooping = true;
						Body->AnimationData.bSavedPlaying = true;
					}
					++RoomSpawns;
				}
			}
			else if (Item.Piece == ftcore::HeroPiece::Steam && Steam)
			{
				ANiagaraActor* Puff = World->SpawnActor<ANiagaraActor>(Item.At, FRotator::ZeroRotator, Spawn);
				if (UNiagaraComponent* System = Puff ? Puff->GetNiagaraComponent() : nullptr)
				{
					Puff->SetActorLabel(TEXT("HC-EaterySteam"));
					System->SetAsset(Steam);
					System->SetAutoActivate(true);
					++RoomSpawns;
				}
			}
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld -HeroCorner: %d marked large lanterns (%s); %d of %d dressing pieces; %d of %d room "
			"spawns (cook %s in %s, steam %s)."), MarkedLanterns, LargeMark ? TEXT("SM_HC_LanternLargeMark") : TEXT("not imported"), Dressed, DressCount,
			RoomSpawns, LotBuild.HeroSpawns.Num(), Human ? TEXT("test human") : TEXT("missing"),
			CookCloth ? TEXT("MI_HC_CookCloth") : TEXT("its own materials (no M_FTCharacter)"), Steam ? TEXT("NS_eatery_steam") : TEXT("missing (FTBuildVfx)"));
		// The face ruling (2026-11-16): each lit front a wide soft warm key onto the lane, and one cool floor from the open
		// canal side, so a face's shadow side never reads 0 (ftcore::heroCornerAreaLights). Tagged rect lights, dark at build;
		// FTNight::WriteBayLights gives them their output, colour and specular by the lights' share.
		ftcore::HeroAreaLight AreaLights[ftcore::kHeroAreaLights];
		const int AreaCount = ftcore::heroCornerAreaLights(HeroSpec, AreaLights);
		int32 AreaSpawned = 0;
		// Shaping the fronts' key without a compile (E1, 11-16; the defaults build what E1 shot): -HeroKeyBarnDoor= cm of
		// barn door and -HeroKeyBarnAngle= degrees (a soft one-sided edge), -HeroKeyPitch= degrees down onto the lane,
		// -HeroKeyReach= x the reach, -HeroKeySize= x the source, -HeroKeyShadows=1 lets the fronts cast.
		float KeyBarnDoor = 0.f, KeyBarnAngle = 88.f, KeyPitch = 0.f, KeyReach = 1.f, KeySize = 1.f;
		int32 KeyShadows = 0;
		FParse::Value(FCommandLine::Get(), TEXT("HeroKeyBarnDoor="), KeyBarnDoor);
		FParse::Value(FCommandLine::Get(), TEXT("HeroKeyBarnAngle="), KeyBarnAngle);
		FParse::Value(FCommandLine::Get(), TEXT("HeroKeyPitch="), KeyPitch);
		FParse::Value(FCommandLine::Get(), TEXT("HeroKeyReach="), KeyReach);
		FParse::Value(FCommandLine::Get(), TEXT("HeroKeySize="), KeySize);
		FParse::Value(FCommandLine::Get(), TEXT("HeroKeyShadows="), KeyShadows);
		KeyBarnDoor = FMath::Clamp(KeyBarnDoor, 0.f, 100.f);
		KeyBarnAngle = FMath::Clamp(KeyBarnAngle, 0.f, 90.f);
		KeyPitch = FMath::Clamp(KeyPitch, 0.f, 80.f);
		KeyReach = FMath::Clamp(KeyReach, 0.1f, 4.f);
		KeySize = FMath::Clamp(KeySize, 0.1f, 4.f);
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld -HeroCorner: front keys barn door %.1f cm at %.1f deg, pitch %.1f deg down, reach x%.2f, "
			"size x%.2f, shadows %s."), KeyBarnDoor, KeyBarnAngle, KeyPitch, KeyReach, KeySize, KeyShadows ? TEXT("on") : TEXT("off"));
		for (int K = 0; K < AreaCount; ++K)
		{
			const ftcore::HeroAreaLight& A = AreaLights[K];
			const FVector At = Cm(ftcore::massingEnginePoint(Side, A.x, A.y, A.z));
			const FRotator Face(A.sky ? 0.0 : -static_cast<double>(KeyPitch), FMath::RadiansToDegrees(FMath::Atan2(-A.fy, A.fx)), 0.0);
			const float Size = A.sky ? 1.f : KeySize;
			ARectLight* Area = World->SpawnActor<ARectLight>(At, Face, Spawn);
			URectLightComponent* Light = Area ? Area->RectLightComponent.Get() : nullptr;
			if (!Light)
			{
				UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld -HeroCorner: couldn't spawn an area light at %s."), *At.ToString());
				continue;
			}
			Area->SetActorLabel(A.sky ? FString::Printf(TEXT("HC-SkyFloor-%d"), K + 1) : FString::Printf(TEXT("HC-FrontKey-Bay%d"), A.bay + 1));
			Area->Tags.Add(A.sky ? FTNight::HeroSkyTag : FTNight::HeroFrontTag);
			Light->SetMobility(EComponentMobility::Movable);
			Light->SetIntensityUnits(ELightUnits::Lumens);
			Light->SetIntensity(0.f);
			Light->SetVisibility(false);
			Light->SetSourceWidth(static_cast<float>(A.width * 100.0) * Size);
			Light->SetSourceHeight(static_cast<float>(A.height * 100.0) * Size);
			Light->SetBarnDoorLength(A.sky ? 0.f : KeyBarnDoor);
			Light->SetBarnDoorAngle(A.sky ? 88.f : KeyBarnAngle);
			// The front reaches across the lane; the floor reaches the shop faces, shadowed so it stays out of the rooms.
			Light->SetAttenuationRadius(static_cast<float>(A.reach * 100.0) * (A.sky ? 1.f : KeyReach));
			Light->SetCastShadows(A.sky || KeyShadows != 0);
			Light->SetVolumetricScatteringIntensity(0.f);
			++AreaSpawned;
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld -HeroCorner: %d of %d area lights (%d lit fronts, the cool floor in %d lengths), tagged %s / %s."),
			AreaSpawned, AreaCount, AreaCount - ftcore::kHeroSkyFloors, ftcore::kHeroSkyFloors, FTNight::HeroFrontTag, FTNight::HeroSkyTag);
		// The cables: a round rod (the engine's cylinder, its axis along the span) per span of the Core's polyline, so the
		// sag is the tested one and the section holds up at a metre.
		UMaterialInterface* const Steel = LoadSurface(TEXT("solhaven_painted_steel"));
		UMaterialInterface* const CableMats[1] = {Steel ? Steel : Finish[static_cast<int32>(ftcore::massingFinish(Hero.pave))]};
		UStaticMesh* const Rod = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"), nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Rod)
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld -HeroCorner: /Engine/BasicShapes/Cylinder didn't load; the cables are left out."));
		}
		const FBox RodBounds = Rod ? Rod->GetBoundingBox() : FBox(FVector(-50.0), FVector(50.0));
		const FVector RodSize = RodBounds.GetSize().ComponentMax(FVector(1.0));
		const FVector RodCentre = RodBounds.GetCenter();
		constexpr double kCableDiameterCm = 1.2;
		int32 CableSpans = 0;
		for (int32 S = 0; S < ftcore::kHeroStrings; ++S)
		{
			PlaceHero(Post, Hero.postFoot[S], 0.0, TEXT("HC-POST"));
			for (int32 K = 0; Rod && K + 1 < ftcore::kHeroCablePoints; ++K)
			{
				const ftcore::HeroPoint& A = Hero.cable[S][K];
				const ftcore::HeroPoint& B = Hero.cable[S][K + 1];
				const FVector From = Cm(ftcore::massingEnginePoint(Side, A.x, A.y, A.z));
				const FVector To = Cm(ftcore::massingEnginePoint(Side, B.x, B.y, B.z));
				const FVector Along = To - From;
				FFTCellOptions Opts;
				Opts.Cull = EFTCellCull::Prop;
				Opts.bCastShadow = false;
				Opts.Label = FString::Printf(TEXT("HC-CABLE-%d-%d"), S + 1, K + 1);
				// The rod's local Z along the span, a hair longer so the joints close; centred on the span's middle.
				const FRotator Rot = FRotationMatrix::MakeFromZ(Along).Rotator();
				const FVector Scale(kCableDiameterCm / RodSize.X, kCableDiameterCm / RodSize.Y, (Along.Size() + 0.5) / RodSize.Z);
				Cells.Add(Rod, CableMats, FTransform(Rot, 0.5 * (From + To) - Rot.RotateVector(RodCentre * Scale), Scale), {}, EFTCellKind::NoCollide,
					Opts);
				++CableSpans;
			}
		}
		HeroPieces += CableSpans;
		int32 HeroLamps = 0;
		if (bNightLamps && LampParts.Lights)
		{
			UFTNightLightData& Data = *LampParts.Lights->Data;
			while (Data.LampGain.Num() < Data.LampAt.Num())
			{
				Data.LampGain.Add(1.f);
			}
			// The Core's slots: under each string, under each lantern pair, over each lit bay's entrance, each at its gain.
			for (int32 K = 0; K < Hero.lampCount; ++K)
			{
				const ftcore::HeroLampSlot& Slot = Hero.lamps[K];
				Data.LampAt.Add(FVector3f(Cm(ftcore::massingEnginePoint(Side, Slot.at.x, Slot.at.y, Slot.at.z))));
				Data.LampGain.Add(Slot.gain * HeroLampScale);
				++HeroLamps;
			}
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld -HeroCorner: setts %s, eave %s, %d lantern/post/cable pieces, %d lamp slots "
			"(strings %.3f, pairs %.3f, entrances %.3f, all x%.2f)%s; glazed lanterns x%.2f, paper %.2f,%.2f,%.2f on %.2f,%.2f,%.2f at %.2f."),
			Setts ? TEXT("MI_Surface_solhaven_granite_sett") : TEXT("MISSING (the look's paving)"), Timber ? TEXT("oak plank") : TEXT("the look's"),
			HeroPieces, HeroLamps, HeroSpec.stringLampGain, HeroSpec.pairLampGain, HeroSpec.entranceLampGain, HeroLampScale,
			bNightLamps ? TEXT("") : TEXT(" (no -NightLamps, so none)"), HeroSpec.largeScale, HeroSpec.lanternColour[0], HeroSpec.lanternColour[1],
			HeroSpec.lanternColour[2], HeroSpec.lanternBase[0], HeroSpec.lanternBase[1], HeroSpec.lanternBase[2], HeroSpec.lanternGlow);
		// The corner's sight line west (E2, 11-16): far-bank fronts, the near quay's rope edge, moored boats, trees.
		FTHeroFarBank::Build(Cells, Side, nullptr, Timber, Steel, NightGlow, Large, Small, LargePaper, SmallPaper,
			(bNightLamps && LampParts.Lights) ? LampParts.Lights->Data.Get() : nullptr, HeroLampScale);
	}
	// Per box face (box * 4 + face), whether its middle fronts a street: the frontage reads it; the windows' shop fronts
	// follow it.
	std::vector<uint8_t> FrontFaces;
	int32 HeroLampsKept = 0;  // street lamps left out of the hero corner
	// A placed piece's mesh (a street prop, a quay's lamp or a frontage piece), labelled <rule id>-<n> if it falls back
	// to an actor: like the kit the mesh collides with nothing and leaves the navmesh alone, drawn to the props' distance (a
	// ground-layer frontage piece gets an invisible Blocker box of its own, below, which leaves it alone too); a lamp
	// takes its -NightLamps light point. False, with the reason logged, on inverted bounds.
	const auto PlaceMesh = [&](UStaticMesh* Mesh, const ftcore::MassingProp& Placed, double Turn, double Inset, const FString& Label,
		double Scale = 1.0, TArrayView<UMaterialInterface* const> Materials = {})
	{
		// -HeroCorner: inside the corner the light comes from the lanterns and the shops, so no street lamp stands there.
		if (bHeroCorner && Mesh->GetPathName().Contains(kNightLampMesh) && ftcore::heroCornerKeepsLampOut(ftcore::HeroCornerSpec{}, Placed.x, Placed.y))
		{
			++HeroLampsKept;
			return false;
		}
		const FBox Bounds(Mesh->GetBoundingBox().Min * Scale, Mesh->GetBoundingBox().Max * Scale);
		const ftcore::MassingVec MeshMin{Bounds.Min.X / 100.0, Bounds.Min.Y / 100.0, Bounds.Min.Z / 100.0};
		const ftcore::MassingVec MeshMax{Bounds.Max.X / 100.0, Bounds.Max.Y / 100.0, Bounds.Max.Z / 100.0};
		ftcore::MassingKitPlace Place;
		if (!ftcore::massingPropPlacement(Placed, Side, MeshMin, MeshMax, Turn, Inset, Place))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: %s: %s has inverted bounds."), *Label, *Mesh->GetPathName());
			return false;
		}
		const FTransform PieceXf(FRotator(0.0, Place.yaw, 0.0), Cm(Place.at), FVector(Scale));
		FFTCellOptions PieceOpts;
		PieceOpts.Cull = EFTCellCull::Prop;
		PieceOpts.Label = Label;
		Cells.Add(Mesh, Materials, PieceXf, {}, EFTCellKind::NoCollide, PieceOpts);
		if (Mesh->GetPathName().Contains(kNightLampMesh))
		{
			LampsAt.Add(PieceXf.GetLocation());
			if (bNightLamps)
			{
				NightLamp(LampParts, *Mesh, PieceXf);
				++NightLampsPlaced;
			}
		}
		return true;
	};

	// The kerbs: both edges of each carriageway with pavements, open where a carriageway crosses and where a box stands.
	if (bKerbs)
	{
		std::vector<ftcore::MassingBox> Kerbs;
		ftcore::MassingKerbCounts KerbCounts;
		ftcore::massingKerbs(KerbStreets, Ground, Built, Visible, kPropDryAbove, Kerbs, KerbCounts);
		// None across a -Roads carriageway or a lane of its graph (a mouth): those pieces go.
		std::vector<char> KerbGone(Kerbs.size(), 0);
		int32 KerbsInRoads = 0;
		for (size_t R = 0; R < RoadBuilds.size(); ++R)
		{
			ftcore::RoadGraph Lanes;
			if (R < RoadSpecs.size() && RoadSpecs[R].kind != "net")
			{
				ftcore::roadGraphFromRoad(RoadSpecs[R], RoadBuilds[R], Lanes);
			}
			for (const size_t I : ftcore::roadKerbsInCarriageway(RoadBuilds[R], Lanes.lanes.empty() ? nullptr : &Lanes, Kerbs))
			{
				KerbsInRoads += KerbGone[I] ? 0 : 1;
				KerbGone[I] = 1;
			}
		}
		for (size_t I = 0; I < Kerbs.size(); ++I)
		{
			if (!KerbGone[I])
			{
				Dress(Kerbs[I], EFTCellKind::Walk, EFTCellCull::None);
			}
		}
		if (KerbsInRoads > 0)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: kerbs: %d pieces left out in a -Roads carriageway or across its lanes."),
				KerbsInRoads);
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: kerbs: %d pieces in %d unbroken runs, %.0f m along %d streets with pavements of "
			"%s; left out %.0f m at crossings and bends, %.0f m where a box stands, %.0f m on the sea's side and %.0f m in pieces under %.1f m."),
			static_cast<int32>(KerbCounts.pieces), static_cast<int32>(KerbCounts.runs), KerbCounts.built, static_cast<int32>(KerbCounts.streets),
			*FPaths::GetCleanFilename(KerbStreetsFile),
			KerbCounts.crossing, KerbCounts.boxed, KerbCounts.wet, KerbCounts.shortPieces, ftcore::kMassingKerbShortest);
	}

	// -Roads: the carriageways, their furniture and lamps (TQ-04, as the props), and with -Vehicles the parked cars.
	FFTRoadsHost RoadHost;
	RoadHost.World = World;
	RoadHost.Spawn = &Spawn;
	RoadHost.Package = Package;
	RoadHost.Base = Base;
	RoadHost.Lawn = bSurfaces ? LookSet.Box[static_cast<int32>(ftcore::MassingLookSurface::Lawn)] : nullptr;
	RoadHost.Galv = bSurfaces ? LookSet.Box[static_cast<int32>(ftcore::MassingLookSurface::GalvSteel)] : nullptr;
	RoadHost.Cube = Cube;
	RoadHost.Side = Side;
	RoadHost.Taken = &Taken;
	RoadHost.Cells = &Cells;
	RoadHost.LampsAt = &LampsAt;
	RoadHost.PlaceLamp = [&](UStaticMesh* Mesh, const ftcore::MassingProp& Lamp, const FString& Label)
	{
		return PlaceMesh(Mesh, Lamp, 0.0, 0.7, Label);
	};
	if (!FTBuildRoads::Lay(RoadHost, RoadOptions, RoadSpecs, RoadBuilds))
	{
		World->DestroyWorld(false);
		return 1;
	}
	FTBuildDecals::Lay(Package, Cells, RoadSpecs, RoadBuilds, Side);
	if (bHeroCorner)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld -HeroCorner: %d street lamps left out of the corner (roads and lanes so far)."), HeroLampsKept);
	}

	// The quays: a rail, posts and bollards along each deck's seaward edges, and -QuayLamp's lamps, set with the props.
	std::vector<ftcore::MassingProp> QuayLamps;
	if (bQuay)
	{
		const bool bLamps = QuayLampAt < PropRules.size();
		const ftcore::MassingPropRule NoLamp{};
		std::vector<ftcore::MassingBox> Furniture;
		ftcore::MassingQuayCounts QuayCounts;
		ftcore::massingQuay(Ground, Built, Visible, kPropDryAbove, bLamps ? PropRules[QuayLampAt] : NoLamp, QuayLampAt, &Taken, Furniture, QuayLamps,
			QuayCounts);
		if (!bLamps)
		{
			QuayLamps.clear();
		}
		// -SeaSlip: the quay's rail, posts and bollards stand clear of the slip's mouth.
		const FTBuildRoads::FOptions SlipOptions = FTBuildRoads::ParseOptions(*Params);
		// -SeaFaces: the rail opened and the posts and bollards left out at each sea ladder (playtest item 2).
		{
			ftcore::SeaAccessTable SeaTable;
			std::vector<ftcore::SeaLadder> SeaLadderList;
			if (FTBuildRoads::SeaLadders(SlipOptions, SeaTable, SeaLadderList) && !SeaLadderList.empty())
			{
				ftcore::SeaRailCounts RailCounts;
				Furniture = ftcore::seaRailGaps(Furniture, SeaLadderList, 0.2, 0.5, RailCounts);
				UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: quay: the rail opened at %d sea ladders (%d bars cut, %d posts and bollards left out)."),
					static_cast<int32>(SeaLadderList.size()), static_cast<int32>(RailCounts.cut), static_cast<int32>(RailCounts.dropped));
			}
		}
		int32 SlipCleared = 0;
		for (const ftcore::MassingBox& Piece : Furniture)
		{
			if (SlipOptions.bSeaSlip)
			{
				const double Reach = 0.5 * FMath::Max(Piece.sx, Piece.sy);
				if (FMath::Abs(Piece.cx - SlipOptions.SeaSlip[0]) < 3.0 + Reach && FMath::Abs(Piece.cy - SlipOptions.SeaSlip[1]) < 0.5 * SlipOptions.SeaSlip[2] + 0.2 + Reach)
				{
					++SlipCleared;
					continue;
				}
			}
			Dress(Piece, EFTCellKind::Solid, EFTCellCull::Dressing);
		}
		if (SlipOptions.bSeaSlip)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: quay: %d rail, post and bollard pieces left out at the slip's mouth."), SlipCleared);
		}
		for (const ftcore::MassingProp& Lamp : QuayLamps)
		{
			Taken.push_back(ftcore::massingPropFoot(Lamp, PropRules[QuayLampAt]));
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: quay: %d decks, %d runs along %.0f m of seaward edge (%.0f m more a box stands "
			"on); %.0f m of rail, %d posts, %d bollards; lamps %s: %d (%d where a box stands, %d crowded)."),
			static_cast<int32>(QuayCounts.decks), static_cast<int32>(QuayCounts.runs), QuayCounts.seaward, QuayCounts.blocked, QuayCounts.railed,
			static_cast<int32>(QuayCounts.posts), static_cast<int32>(QuayCounts.bollards), bLamps ? *QuayLampId : TEXT("none (no -QuayLamp)"),
			static_cast<int32>(QuayLamps.size()), bLamps ? static_cast<int32>(QuayCounts.lampsBlocked) : 0,
			bLamps ? static_cast<int32>(QuayCounts.lampsCrowded) : 0);
	}

	// The frontage: pieces against the faces of the buildings left as boxes (no kit mesh stands in for them, and none is
	// sloped), by the kinds of the streets they front. FrontBlockers keeps the ground pieces' colliders for the navmesh check.
	std::vector<ftcore::MassingBox> FrontBlockers;
	if (!FrontRules.empty())
	{
		std::vector<bool> Hosts(Boxes.size(), false);
		for (size_t I = 0; I < Boxes.size(); ++I)
		{
			Hosts[I] = Visible[I] && !Replaced[I] && !Boxes[I].sloped &&
				ftcore::massingLookIsBuilding(ftcore::massingLookSurface(Boxes[I]));
		}
		std::vector<ftcore::MassingProp> Pieces;
		std::vector<ftcore::MassingFrontCounts> FrontCounts;
		ftcore::MassingFrontTotals FrontTotals;
		std::vector<ftcore::MassingBox> Pads;
		// The ground pieces and their colliders keep off the doors (-RoadDoors) and the narrow ways' mouths, so every door and
		// lane stays open (ftcore::massingFrontMouths: ways ftcore::kMassingFrontMouthNarrow wide or less).
		std::vector<ftcore::MassingFoot> FrontDoors, FrontMouths;
		if (!RoadOptions.DoorsFile.IsEmpty() && !LoadFrontDoors(RoadOptions.DoorsFile, FrontDoors))
		{
			World->DestroyWorld(false);
			return 1;
		}
		ftcore::massingFrontMouths(PropStreets, FrontMouths);
		// In navmesh terms: the blockers cut the navmesh and it stands back from them by the agent's radius, so each door,
		// mouth, goal (but a held one) and district spawn (the tour's waypoints) is kept clear by kNavKeepMargin past it.
		std::vector<ftcore::MassingFoot> FrontPoints;
		for (const FGoal& Goal : Goals)
		{
			if (Goal.HeldAt != INDEX_NONE)
			{
				continue;
			}
			FrontPoints.push_back(ftcore::MassingFoot{Goal.X, Goal.Y, 0.0, 0.0, 0.0});
			if (Goal.bSpawn)
			{
				FrontPoints.push_back(ftcore::MassingFoot{Goal.SpawnX, Goal.SpawnY, 0.0, 0.0, 0.0});
			}
		}
		for (const FDistrictPlace& Place : Places)
		{
			FrontPoints.push_back(ftcore::MassingFoot{Place.SpawnX, Place.SpawnY, 0.0, 0.0, 0.0});
		}
		std::vector<ftcore::MassingFoot> KeepDoors, KeepMouths, KeepPoints;
		ftcore::massingFeetGrown(FrontDoors, kNavKeepMargin, KeepDoors);
		ftcore::massingFeetGrown(FrontMouths, kNavKeepMargin, KeepMouths);
		ftcore::massingFeetGrown(FrontPoints, kNavKeepMargin, KeepPoints);
		std::vector<ftcore::MassingFoot> FrontKeep = KeepDoors;
		FrontKeep.insert(FrontKeep.end(), KeepMouths.begin(), KeepMouths.end());
		FrontKeep.insert(FrontKeep.end(), KeepPoints.begin(), KeepPoints.end());
		ftcore::massingFrontage(FrontRules, PropStreets, Ground, Built, Visible, Hosts, kPropDryAbove, &Taken, Pieces, FrontCounts, FrontTotals,
			&Pads, &FrontFaces, &FrontKeep);
		// The check apart from the walk: no collider within the margin of a door, a mouth, a goal or a spawn, else the build fails.
		const size_t OverDoors = ftcore::massingFrontCovers(Pieces, FrontRules, KeepDoors);
		const size_t OverMouths = ftcore::massingFrontCovers(Pieces, FrontRules, KeepMouths);
		const size_t OverPoints = ftcore::massingFrontCovers(Pieces, FrontRules, KeepPoints);
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: frontage: kept clear, by %.2f m (the agent's radius and a cell), of %d door feet, %d lane "
			"mouths and %d goals and spawns; colliders within it of a door %d, of a mouth %d, of a goal or spawn %d."), kNavKeepMargin,
			static_cast<int32>(FrontDoors.size()), static_cast<int32>(FrontMouths.size()), static_cast<int32>(FrontPoints.size()),
			static_cast<int32>(OverDoors), static_cast<int32>(OverMouths), static_cast<int32>(OverPoints));
		if (OverDoors + OverMouths + OverPoints > 0)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: frontage: %d colliders stand within %.2f m of a door, a lane mouth, a goal or a spawn."),
				static_cast<int32>(OverDoors + OverMouths + OverPoints), kNavKeepMargin);
			World->DestroyWorld(false);
			return 1;
		}
		// The arcades' clear way between the walls and the colliders, measured at every station no wall covers: two pawn
		// capsules (radius 34 cm) abreast, else the build fails.
		{
			constexpr double TwoAbreast = 4.0 * 0.34;
			std::vector<ftcore::MassingFoot> ArcadeWalls, ArcadeColliders;
			for (size_t I = 0; I < Boxes.size(); ++I)
			{
				if (Visible[I] && ftcore::massingLookIsBuilding(ftcore::massingLookSurface(Boxes[I])))
				{
					ArcadeWalls.push_back(ftcore::massingBoxFoot(Boxes[I]));
				}
			}
			for (const ftcore::MassingProp& Piece : Pieces)
			{
				ftcore::MassingBox PieceCollider;
				if (ftcore::massingFrontCollider(Piece, FrontRules[Piece.rule], PieceCollider))
				{
					ArcadeColliders.push_back(ftcore::massingBoxFoot(PieceCollider));
				}
			}
			int32 NarrowArcades = 0;
			for (const ftcore::MassingStreet& ArcadeWay : PropStreets)
			{
				if (ArcadeWay.kind != "market_arcade")
				{
					continue;
				}
				ftcore::MassingFrontClear ArcadeClear;
				ftcore::massingFrontClearWidth(ArcadeWay, ArcadeWalls, ArcadeColliders, ArcadeClear);
				UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: frontage: arcade %s (%.1f m): %d stations measured, least clear "
					"%.2f m at (%.1f, %.1f) (walls alone %.2f m); %d narrowed by a collider."), *Utf8(ArcadeWay.id), ArcadeWay.width,
					static_cast<int32>(ArcadeClear.measured), ArcadeClear.least, ArcadeClear.lx, ArcadeClear.ly, ArcadeClear.leastWalls,
					static_cast<int32>(ArcadeClear.stations));
				if (ArcadeClear.measured == 0 || ArcadeClear.least < TwoAbreast)
				{
					++NarrowArcades;
				}
			}
			if (NarrowArcades > 0)
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: frontage: %d arcades unmeasured or narrower than two pawns abreast (%.2f m)."),
					NarrowArcades, TwoAbreast);
				World->DestroyWorld(false);
				return 1;
			}
		}
		const size_t LanePads = ftcore::massingDropLanePads(Pads, PropStreets, LanePaveUpTo, kLookLanePadReach);
		if (LanePads > 0)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: -LanePave: %d paving pads on the lanes left out."), static_cast<int32>(LanePads));
		}
		for (const ftcore::MassingBox& Pad : Pads)
		{
			Lay(Pad, EFTCellKind::Walk, EFTCellCull::None);
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: frontage: %d paving pads under the ground pieces, laid to the ground's grade; %d "
			"left out over a step."), static_cast<int32>(Pads.size()), static_cast<int32>(FrontTotals.padsUneven));
		TArray<int32> PerFront;
		PerFront.SetNumZeroed(static_cast<int32>(FrontRules.size()));
		FTKitGlass::FOverrides KitGlass(Package, Params); // -KitGlassFrontage: kit modules on M_KitGlass
		int32 FrontColliders = 0;
		for (const ftcore::MassingProp& Piece : Pieces)
		{
			const ftcore::MassingFrontRule& Rule = FrontRules[Piece.rule];
			const int32 N = ++PerFront[static_cast<int32>(Piece.rule)];
			if (!PlaceMesh(FrontMeshes[static_cast<int32>(Piece.rule)], Piece, Rule.turn, Rule.out - Rule.depth,
					FString::Printf(TEXT("%s-%d"), *Utf8(Rule.id), N), Rule.scale, KitGlass.For(FrontMeshes[static_cast<int32>(Piece.rule)])))
			{
				World->DestroyWorld(false);
				return 1;
			}
			if (Rule.dz < ftcore::kMassingPropBody)
			{
				Taken.push_back(ftcore::massingFrontFoot(Piece, Rule));
			}
			// The mesh is dressing; a ground piece's part out of the face collides as an invisible box (ftcore::massingFrontCollider),
			// so the lead stops at its front: a Blocker, so the crowd's visibility traces pass it (walkers keep out by their bands,
			// not by it) and the traversal probe takes no climb on it (FTTraversalProbe). It cuts the navmesh, so what paths on
			// it (the tour pilot, -Goals, -Coverage) keeps to where the lead can go; CheckBlockerNav checks none is left inside.
			ftcore::MassingBox Collider;
			if (ftcore::massingFrontCollider(Piece, Rule, Collider))
			{
				Collider.id = Rule.id + "-" + std::to_string(N) + "-C";
				Lay(Collider, EFTCellKind::Blocker, EFTCellCull::None);
				FrontBlockers.push_back(Collider);
				++FrontColliders;
			}
		}
		KitGlass.Log();
		for (size_t R = 0; R < FrontRules.size(); ++R)
		{
			const ftcore::MassingFrontCounts& Count = FrontCounts[R];
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: frontage %s: %d placed on %d faces of %d tries (no wall %d, shallow %d, "
				"blocked %d, in a road %d, steep %d, wet %d, kept clear %d, crowded %d, over the cap %d)."),
				*Utf8(FrontRules[R].id), static_cast<int32>(Count.placed), static_cast<int32>(Count.faces), static_cast<int32>(Count.tried),
				static_cast<int32>(Count.noWall), static_cast<int32>(Count.shallow), static_cast<int32>(Count.blocked), static_cast<int32>(Count.inRoad),
				static_cast<int32>(Count.steep), static_cast<int32>(Count.wet), static_cast<int32>(Count.keptClear), static_cast<int32>(Count.crowded),
				static_cast<int32>(Count.capped));
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: frontage: %d pieces by %d rules on %d buildings' %d faces; %d faces dressed at "
			"the ground, %d of the %d that front a street; the meshes collide with nothing, %d ground pieces stand in invisible blockers (world-dynamic, cutting the navmesh: visibility, camera and traversal traces pass)."),
			static_cast<int32>(Pieces.size()), static_cast<int32>(FrontRules.size()), static_cast<int32>(FrontTotals.hosts),
			static_cast<int32>(FrontTotals.faces), static_cast<int32>(FrontTotals.dressed), static_cast<int32>(FrontTotals.streetDressed),
			static_cast<int32>(FrontTotals.streetFaces), FrontColliders);
	}

	// The street furniture: each rule's mesh along its streets, on the floor the lead walks, out of the dressing's room.
	if (!PropRules.empty())
	{
		std::vector<ftcore::MassingProp> Props;
		std::vector<ftcore::MassingPropCounts> PropCounts;
		ftcore::massingPlaceProps(PropStreets, PropRules, Field.Grid.GetData(), static_cast<size_t>(Field.SamplesX),
			static_cast<size_t>(Field.SamplesY), Field.Spacing, Field.OriginX, Field.OriginY, Built, Visible, kPropDryAbove, Props, PropCounts, &Taken);
		TArray<int32> PerRule;
		PerRule.SetNumZeroed(static_cast<int32>(PropRules.size()));
		int32 FarFromLine = 0;
		for (const ftcore::MassingProp& Placed : Props)
		{
			const ftcore::MassingPropRule& Rule = PropRules[Placed.rule];
			const FString Label = FString::Printf(TEXT("%s-%d"), *Utf8(Rule.id), ++PerRule[static_cast<int32>(Placed.rule)]);
			if (!PlaceMesh(PropMeshes[static_cast<int32>(Placed.rule)], Placed, Rule.turn, Rule.inset, Label))
			{
				World->DestroyWorld(false);
				return 1;
			}
			// A prop off every kerb and frontage line stands alone in the open.
			const double Gap = ftcore::massingPropLineGap(PropStreets, Built, Visible, Placed.x, Placed.y, Placed.z - Rule.dz);
			if (Gap > PropLine)
			{
				++FarFromLine;
				UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: props %s at %.1f, %.1f stands %.1f m from the nearest kerb or frontage."),
					*Label, Placed.x, Placed.y, Gap);
			}
		}
		// The quay's lamps go on under their rule's labels.
		for (const ftcore::MassingProp& Lamp : QuayLamps)
		{
			const ftcore::MassingPropRule& Rule = PropRules[Lamp.rule];
			if (!PlaceMesh(PropMeshes[static_cast<int32>(Lamp.rule)], Lamp, Rule.turn, Rule.inset,
					FString::Printf(TEXT("%s-%d"), *Utf8(Rule.id), ++PerRule[static_cast<int32>(Lamp.rule)])))
			{
				World->DestroyWorld(false);
				return 1;
			}
		}
		int32 PropTotal = 0;
		for (size_t R = 0; R < PropRules.size(); ++R)
		{
			const ftcore::MassingPropRule& Rule = PropRules[R];
			const ftcore::MassingPropCounts& Count = PropCounts[R];
			const FVector Size = PropMeshes[static_cast<int32>(R)]->GetBoundingBox().GetSize() / 100.0;
			PropTotal += static_cast<int32>(Count.placed);
			UE_LOG(LogForgottenThird, Display,
				TEXT("FTBuildMassingWorld: props %s: %s, %.2f x %.2f x %.2f m, foot %.2f x %.2f m; %d placed of %d spots (blocked %d, no wall %d, open "
					 "%d, in a road %d, steep %d, wet %d, crowded %d, over the cap %d)%s."),
				*Utf8(Rule.id), *Utf8(Rule.asset), Size.X, Size.Y, Size.Z, Rule.footX, Rule.footY, static_cast<int32>(Count.placed),
				static_cast<int32>(Count.spots), static_cast<int32>(Count.blocked), static_cast<int32>(Count.noWall), static_cast<int32>(Count.open),
				static_cast<int32>(Count.inRoad), static_cast<int32>(Count.steep), static_cast<int32>(Count.wet), static_cast<int32>(Count.crowded),
				static_cast<int32>(Count.capped),
				R == QuayLampAt ? *FString::Printf(TEXT("; %d more on the quays"), static_cast<int32>(QuayLamps.size())) : TEXT(""));
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: props: %d meshes by %d rules along %d streets of %s, and %d on the quays; none "
			"collides."), PropTotal, static_cast<int32>(PropRules.size()), static_cast<int32>(PropStreets.size()), *FPaths::GetCleanFilename(PropStreetsFile),
			static_cast<int32>(QuayLamps.size()));
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: props: %d stand over %.1f m from every kerb and frontage line."), FarFromLine,
			PropLine);
	}
	// -LaneLamps and the two-wheelers, after the props so they keep off them.
	if (!FTBuildRoads::Finish(RoadHost, RoadOptions, RoadSpecs, RoadBuilds, KerbStreetsFile, Ground))
	{
		World->DestroyWorld(false);
		return 1;
	}
	if (bNightLamps)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: night lamps: %d light points under the %s lamps' heads (%d placed, %d on kit "
			"boxes) in the night lights' data, no light actors: spots aimed down at run time, %.0f cd, %.0f K, reach %.0f m; %s."),
			NightLampsPlaced + NightLampsKit, kNightLampMesh, NightLampsPlaced, NightLampsKit, FTNightLight::LampCandela, FTNightLight::LampKelvin,
			FTNightLight::LampReach / 100.f,
			!LampParts.Lens ? TEXT("no lenses (the engine's cylinder didn't load)")
				: *FString::Printf(TEXT("a %.2f x %.2f m lens instance under each head, tagged %s%s"), kNightLampLensLong, kNightLampLensWide,
					FTScene::NightLampHeadTag, LampParts.Glow ? TEXT(", wearing the lamp material") : TEXT(" (no lamp material built: the night look puts it on)")));
	}

	// The windows' data: each windowed box's seed, the faces the frontage found fronting a street (their ground storey is
	// shops) and each face's street floor over the box's bottom.
	// -NightLamps with -Windows: a spill point out of each shopfront (ftcore::massingShopLights) in the night lights' data.
	int32 ShopLights = 0, ShopFaces = 0;
	std::vector<ftcore::MassingShopLight> ShopAt;
	// The hero corner's bays are kit lots (no box, no windows): each lit bay's one light is a pool shop slot inside its room
	// near the front, facing out (its fixtures are emissive panels, no light actors).
	if (bHeroContent && bNightLamps)
	{
		const ftcore::HeroCornerSpec& ShopSpec = HeroTune;
		ftcore::HeroShopSlot HeroShops[ftcore::kHeroShopSlots];
		const int HeroShopCount = ftcore::heroCornerShopSlots(ShopSpec, HeroShops);
		TArray<FString> Backs;
		for (int L = 0; L < HeroShopCount; ++L)
		{
			const ftcore::HeroShopSlot& S = HeroShops[L];
			NightShop(*LampParts.Lights->Data, Side, S.at, S.pitch, S.gain * HeroShopScale);
			if (S.back)
			{
				Backs.Add(FString::Printf(TEXT("bay %d at %.2f m in, %.2f m up, pitched %.0f, gain %.2f"), S.bay + 1, S.at.x - ShopSpec.laneX1,
					S.at.z - ShopSpec.ground, S.pitch, S.gain * HeroShopScale));
			}
		}
		ShopLights += HeroShopCount;
		ShopFaces += HeroShopCount;
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld -HeroCorner: %d shop slots, one inside each lit room, pitched %.0f, gain %.2f; "
			"back slots: %s."), HeroShopCount - Backs.Num(), ShopSpec.shopLightPitch, ShopSpec.shopLightGain * HeroShopScale,
			Backs.Num() ? *FString::Join(Backs, TEXT("; ")) : TEXT("none"));
	}
	if (bWindows)
	{
		int32 Windows = 0, StreetFaces = 0;
		int32 FacadeTypes[ftcore::kWindowTypes] = {};
		FTShopInteriors::FPlacer ShopRooms(Package, Params); // -ShopHoles: kerb bits and shop interiors
		for (size_t I = 0; I < Boxes.size(); ++I)
		{
			if (!Windowed[I].IsValid())
			{
				continue;
			}
			const ftcore::MassingWindowData Data =
				ftcore::massingWindowData(Built[I], Ground, FrontFaces.size() >= (I + 1) * 4 ? &FrontFaces[I * 4] : nullptr);
			const FFTCellHandle& Piece = Windowed[I];
			Cells.SetCustomData(Piece, FTScene::WindowDataSeed, static_cast<float>(Data.seed));
			Cells.SetCustomData(Piece, FTScene::WindowDataStreet, static_cast<float>(Data.streetBits));
			for (int32 F = 0; F < 4; ++F)
			{
				Cells.SetCustomData(Piece, FTScene::WindowDataBase + F, static_cast<float>(Data.base[F]));
				StreetFaces += (Data.streetBits >> F) & 1u;
			}
			if (bFacadeR5)
			{
				SetFacadeR5Data(Cells, Piece, Built[I], Data, FacadeTypes);
			}
			ShopRooms.Place(Cells, Piece, Built[I], Data, PropStreets, Sections.sharedUpTo, Side);
			++Windows;
			if (bNightLamps)
			{
				ShopAt.clear();
				ftcore::massingShopLights(Built[I], Data, ftcore::kMassingShopLightSpacing, ShopAt);
				int32 LastFace = -1;
				for (size_t L = 0; L < ShopAt.size(); ++L)
				{
					NightShop(*LampParts.Lights->Data, Side, ShopAt[L]);
					ShopFaces += ShopAt[L].faceIndex != LastFace ? 1 : 0;
					LastFace = ShopAt[L].faceIndex;
				}
				ShopLights += static_cast<int32>(ShopAt.size());
			}
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: windows: %d building boxes, %d faces fronting a street (shops at street level)%s; "
			"none on %d sloped boxes or the %d boxes kit meshes stand in for."), Windows, StreetFaces,
			FrontFaces.empty() ? TEXT(" (no -Frontage, so no street faces)") : TEXT(""), WindowSloped, WindowReplaced);
		ShopRooms.Log();
		if (bFacadeR5)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: r5 facades: %d apartment, %d walkway, %d shophouse, %d office."),
				FacadeTypes[1], FacadeTypes[2], FacadeTypes[3], FacadeTypes[4]);
		}
		if (bNightLamps)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: night shops: %d spill points on %d shopfront faces (one per %.0f m of face at "
				"most, %.1f m out, %.1f m over the street) in the night lights' data, no light actors: spots %.0f degrees down at run time, %.0f cd, "
				"%.0f K, reach %.0f m%s."), ShopLights, ShopFaces, ftcore::kMassingShopLightSpacing, ftcore::kMassingShopLightOut,
				ftcore::kMassingShopLightUp, -FTNightLight::ShopPitch, FTNightLight::ShopCandela, FTNightLight::ShopKelvin,
				FTNightLight::ShopReach / 100.f, FrontFaces.empty() ? TEXT("; none without -Frontage") : TEXT(""));
		}
	}
	else if (bNightLamps)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: night shops: none without -Windows (the shopfronts are the windows')."));
	}

	// The roofs: rails along the edges that drop away, tanks, air-conditioning units and aerials on the flat tops of the
	// buildings no kit mesh replaces.
	if (bRoofs)
	{
		// The terraces (an academy's steps, their tops the ground) are courts: rails, racks and lamp standards.
		std::vector<bool> RoofHosts(Boxes.size(), false), Courts(Boxes.size(), false);
		for (size_t I = 0; I < Boxes.size(); ++I)
		{
			const bool FlatTop = Visible[I] && !Replaced[I] && !Boxes[I].sloped;
			Courts[I] = FlatTop && Boxes[I].kind == "terrace";
			RoofHosts[I] = Courts[I] || (FlatTop && ftcore::massingLookIsBuilding(ftcore::massingLookSurface(Boxes[I])));
		}
		std::vector<ftcore::MassingBox> RoofPieces;
		ftcore::MassingRoofCounts RoofCounts;
		ftcore::MassingRoofStyle RoofStyle;
		RoofStyle.layouts = bRoofLayouts;
		FTRoofDress::ApplyStyle(RoofDressOptions, RoofStyle);
		ftcore::massingRoofs(Ground, Built, Visible, RoofHosts, RoofPieces, RoofCounts, &Courts, &RoofStyle);
		FTRoofDress::FHuts RoofHuts;
		RoofHuts.Begin(RoofDressOptions);
		for (const ftcore::MassingBox& Piece : RoofPieces)
		{
			if (!RoofHuts.Take(Piece, Side))
			{
				Lay(Piece, EFTCellKind::Solid, EFTCellCull::Dressing);
			}
		}
		RoofHuts.Finish(Cells);
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: roofs: %d boxes on %d tops (%d left bare): %.0f m of rail on %d posts, %d tanks, "
			"%d air-conditioning units, %d aerials."), static_cast<int32>(RoofPieces.size()), static_cast<int32>(RoofCounts.roofs),
			static_cast<int32>(RoofCounts.bare), RoofCounts.railed, static_cast<int32>(RoofCounts.posts), static_cast<int32>(RoofCounts.tanks),
			static_cast<int32>(RoofCounts.units), static_cast<int32>(RoofCounts.aerials));
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: roofs: %d terrace courts dressed with %d racks and %d lamp standards (rails above)."),
			static_cast<int32>(RoofCounts.courts), static_cast<int32>(RoofCounts.racks), static_cast<int32>(RoofCounts.standards));
		if (bRoofLayouts)
		{
			LogRoofLayouts(RoofCounts);
		}
	}

	// The hidden walls: they stop pawns but no traces on Visibility, and not the camera's arm. The navmesh reaches
	// kMassingNavWallMargin (20 m) past their outer faces (ftcore/NavDump.h), so a canary beyond a wall lies on the
	// navmesh and its walk shows the wall holding. Every goal is taken in too, the same margin round it, so a goal past the
	// square and the walls stands on the navmesh rather than past its end.
	ftcore::MassingNavBounds NavBox = ftcore::massingNavBounds(Side, Walls, ftcore::kMassingNavWallMargin);
	for (const FGoal& Goal : Goals)
	{
		ftcore::massingNavBoundsTakeIn(NavBox, Goal.X, Goal.Y, ftcore::kMassingNavWallMargin);
		if (Goal.bStart)
		{
			ftcore::massingNavBoundsTakeIn(NavBox, Goal.StartX, Goal.StartY, ftcore::kMassingNavWallMargin);
		}
	}
	const double NavMinX = NavBox.x0, NavMaxX = NavBox.x1, NavMinY = NavBox.y0, NavMaxY = NavBox.y1;
	for (const ftcore::MassingBox& Wall : Walls)
	{
		AStaticMeshActor* Blocker = Block(World, Spawn, Cube, nullptr, Utf8(Wall.id),
			Cm(ftcore::massingEnginePoint(Side, Wall.cx, Wall.cy, (Wall.z0 + Wall.z1) * 0.5)),
			FVector(Wall.sx, Wall.sy, FMath::Max(Wall.z1 - Wall.z0, ftcore::kMassingMinHeight)), ftcore::massingEngineYaw(Wall.rot));
		UStaticMeshComponent* Mesh = Blocker->GetStaticMeshComponent();
		Mesh->SetCollisionProfileName(TEXT("InvisibleWall"));
		Mesh->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
		Mesh->SetCastShadow(false);
		Blocker->SetActorHiddenInGame(true);
		Blocker->Tags.Add(kHiddenWallTag);
	}

	// The sea at the datum, from its west edge out past the horizon. Nothing collides with it.
	if (bSea)
	{
		AStaticMeshActor* Sea = Block(World, Spawn, Plane, bSurfaces ? LookSet.Water : SeaTint, TEXT("Sea"),
			Cm(ftcore::massingEnginePoint(Side, SeaWest + kSeaReach * 0.5, Side * 0.5, 0.0)), FVector(kSeaReach, 2.0 * kSeaReach, 1.0), 0.0);
		Sea->GetStaticMeshComponent()->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
		Sea->GetStaticMeshComponent()->SetCanEverAffectNavigation(false);
		AStaticMeshActor* Far = Block(World, Spawn, Plane, SeaTint, TEXT("SeaFar"),
			Cm(ftcore::massingEnginePoint(Side, SeaWest + kSeaFarReach * 0.5, Side * 0.5, -kSeaFarDrop)), FVector(kSeaFarReach, 2.0 * kSeaFarReach, 1.0), 0.0);
		Far->GetStaticMeshComponent()->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
		Far->GetStaticMeshComponent()->SetCanEverAffectNavigation(false);
		Far->GetStaticMeshComponent()->SetCastShadow(false);
	}
	// -SeaSlip: the bed under the swimming water off the slip wears sand, stones and weed (FTBuildLookMaterials -Canal),
	// on a skin 6 cm over the ground from the quay out past the buoy line.
	if (bSea && RoadOptions.bSeaSlip)
	{
		UMaterialInterface* BedLook = LoadObject<UMaterialInterface>(nullptr,
			*FString::Printf(TEXT("%s.%s"), FTScene::LookSeaBedMaterial, *FPackageName::GetShortName(FTScene::LookSeaBedMaterial)));
		const bool bPen = RoadOptions.SeaSlip[5] > RoadOptions.SeaSlip[4];
		const double BedY0 = (bPen ? RoadOptions.SeaSlip[4] : RoadOptions.SeaSlip[1] - 20.0) - 30.0;
		const double BedY1 = (bPen ? RoadOptions.SeaSlip[5] : RoadOptions.SeaSlip[1] + 20.0) + 30.0;
		const double BedX1 = (bPen ? RoadOptions.SeaSlip[6] : RoadOptions.SeaSlip[0] + 40.0) + 40.0;
		int32 BedCells = 0;
		UStaticMesh* Skin = BedLook ? SeaBedMesh(Package, Ground, Side, RoadOptions.SeaSlip[0] - 2.0, BedY0, BedX1, BedY1, 0.3, 0.06, BedLook, BedCells) : nullptr;
		if (Skin)
		{
			AStaticMeshActor* Bed = Block(World, Spawn, Skin, BedLook, TEXT("SeaBed"), FVector::ZeroVector, FVector::OneVector, 0.0);
			Bed->GetStaticMeshComponent()->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
			Bed->GetStaticMeshComponent()->SetCanEverAffectNavigation(false);
			Bed->GetStaticMeshComponent()->SetCastShadow(false);
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: sea bed: %d ground cells under the sea from x %.0f to %.0f, y %.0f to %.0f wear %s."), BedCells,
			RoadOptions.SeaSlip[0] - 2.0, BedX1, BedY0, BedY1, BedLook ? FTScene::LookSeaBedMaterial : TEXT("nothing (FTBuildLookMaterials -Canal builds the bed's look)"));
	}
	if (bSurfaces)
	{
		LogLook(LookSet, bSea);
	}

	// -Lawn: the greens' lawn sheets and their paths, following the ground. The sky, sun, haze, backdrop, stand-ins and
	// player start are the strip's: a -HeroCornerOnly sub-level takes none (a second sun would double the light).
	if (!bHeroOnly)
	{
		if (!FTLawn::Build(World, Spawn, Package, Hill, Side, bSurfaces ? LookSet.Box[static_cast<int32>(ftcore::MassingLookSurface::Lawn)] : nullptr,
				bSurfaces ? LookSet.Box[static_cast<int32>(ftcore::MassingLookSurface::PavingSlab)] : nullptr,
				bSurfaces ? LookSet.Box[static_cast<int32>(ftcore::MassingLookSurface::PoleConcrete)] : nullptr))
		{
			World->DestroyWorld(false);
			return 1;
		}
		FTScene::SpawnLook(World, Spawn, ftcore::SceneLook{}, kMassingSun);
		FTBackdrop::Haze(World);
		FTBackdrop::Dress(Package, Cells, Base, Hill, Side, Boxes, WindowLook[static_cast<int32>(ftcore::MassingLookSurface::BuildingC)]);
		if (!FTStandIns::Place(Package, Cells, Base, Hill, Side) || !FTStandIns::PlacePlants(Cells, Hill, Side))
		{
			return 1;
		}
	}
	// -HeroCornerOnly: no plinths (the strip's run lays them round its hidden bays).
	std::vector<ftcore::MassingBox> Plinths;
	// Playtest item 3: -FloatCheck lists the floating boxes (report only, before any plinth).
	if (!bHeroOnly && !FTPlinths::ReportFloats(Ground, Built, Visible, &FloatFix))
	{
		return 1;
	}
	// -FloatFix's added boxes: skirts, podium tops, under-boxes and end posts in the surface of the box each wears, the
	// podiums' terrace stone under them; walked on, and fed to the plinths and the check after.
	std::vector<ftcore::MassingBox> FixBuilt = Built;
	std::vector<bool> FixVisible = Visible;
	// -DeckPosts' timber posts wear the deck's oak with its grain stood up: solhaven_oak_post, the oak plank set transposed
	// (tools/make_transposed_surface.py), so the grain runs along V, up every side; the post stays upright, so the
	// master's foot grime and edge wear stay at its foot and arrises. Without that set (or without -Surfaces) they wear
	// the deck's own surface. A pile (kind "pile", over ftcore::FloatSpec::postMaxHeight) wears its own kind's look,
	// board-formed concrete; a brace the deck's, its grain along its length.
	UMaterialInterface* PostOak = nullptr;
	if (bSurfaces)
	{
		const FString PostOakPackage = FTScene::SurfaceInstancePackage(TEXT("solhaven_oak_post"));
		PostOak = LoadObject<UMaterialInterface>(nullptr, *(PostOakPackage + TEXT(".") + FPackageName::GetShortName(PostOakPackage)), nullptr,
			LOAD_NoWarn | LOAD_Quiet);
	}
	int32 TimberPosts = 0, OakPosts = 0, Piles = 0;
	for (size_t A = 0; A < FloatFix.Plan.added.size(); ++A)
	{
		ftcore::MassingBox Added = FloatFix.Plan.added[A];
		const size_t Wears = FloatFix.Plan.wears[A];
		if (Wears == ftcore::kFoundationTerrace || Wears >= Boxes.size())
		{
			Added.kind = "terrace";
			LayCube(Added, EFTCellKind::Walk, EFTCellCull::None);
		}
		else
		{
			// -DeckPosts: a deck's posts (PL-D, timber or piles) and braces (kind "brace") stand under it, never walked on.
			const bool bPile = Added.kind == "pile";
			const bool bTimberPost = !bPile && Added.id.rfind("PL-D-", 0) == 0;
			const bool bDeckSupport = bPile || bTimberPost || Added.kind == "brace";
			const ftcore::MassingBox& Looks = bPile ? Added : Boxes[Wears];
			UMaterialInterface* const Wear = (bTimberPost && PostOak)
				? PostOak
				: (bSurfaces ? WearLook(LookSet, Looks) : Finish[static_cast<int32>(ftcore::massingFinish(Looks))]);
			TimberPosts += bTimberPost ? 1 : 0;
			OakPosts += (bTimberPost && PostOak) ? 1 : 0;
			Piles += bPile ? 1 : 0;
			if (Added.sloped)
			{
				// A ramp's post, its top along the ramp's underside: its own mesh in the map (the mesh cache was warmed
				// before the fix pass).
				ftcore::MassingMesh Shape;
				const FVector Pivot = SlopedShape(Added, Side, Shape);
				const FString AddedId = Utf8(Added.id);
				UStaticMesh* const Mesh = SlopedMesh(Package, FString::Printf(TEXT("SM_Massing_%s"), *AddedId), RF_Public, Shape, Pivot, Wear);
				Block(World, Spawn, Mesh, nullptr, AddedId, Pivot, FVector::OneVector, 0.0);
			}
			else
			{
				LayCubeWearing(Added, Wear, bDeckSupport ? EFTCellKind::Solid : EFTCellKind::Walk, EFTCellCull::None);
			}
		}
		FixBuilt.push_back(Added);
		FixVisible.push_back(true);
	}
	if (TimberPosts + Piles > 0)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: deck posts: %d timber, %d on %s; %d piles on the look's board-formed concrete."),
			TimberPosts, OakPosts, PostOak ? *PostOak->GetName() : TEXT("nothing (the deck's surface)"), Piles);
		if (bSurfaces && OakPosts < TimberPosts)
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: deck posts: %d timber posts wear the deck's oak plank, its grain across them "
				"(no solhaven_oak_post: FTBuildSurfaces -Only=solhaven_oak_post)."), TimberPosts - OakPosts);
		}
	}
	if (!bHeroOnly && !FTPlinths::Plan(Ground, FixBuilt, FixVisible, Entry[0], Entry[1], Plinths))
	{
		return 1;
	}
	for (const ftcore::MassingBox& Plinth : Plinths)
	{
		LayCube(Plinth, EFTCellKind::Walk, EFTCellCull::None);
		FixBuilt.push_back(Plinth);
		FixVisible.push_back(true);
	}
	if (!bHeroOnly && !FTPlinths::ReportFixed(Ground, FixBuilt, FixVisible, FloatFix))
	{
		return 1;
	}

	double EntryYaw = 0.0;
	if (bLook)
	{
		const ftcore::MassingVec To = ftcore::massingEnginePoint(Side, Look[0], Look[1], Entry[2]);
		const ftcore::MassingVec From = ftcore::massingEnginePoint(Side, Entry[0], Entry[1], Entry[2]);
		EntryYaw = FMath::RadiansToDegrees(FMath::Atan2(To.y - From.y, To.x - From.x));
	}
	if (!bHeroOnly)
	{
		APlayerStart* Start = World->SpawnActor<APlayerStart>(EntryAt + FVector(0.0, 0.0, 100.0), FRotator(0.0, EntryYaw, 0.0), Spawn);
		Start->SetActorLabel(TEXT("PlayerStart"));
	}

	// With -World, the director that plays the world's story steps and tours here, with the districts where the plan
	// puts them.
	bool bMiniMapFailed = false;
	// The swim cells' centres and their rows' ids, for the check after the navmesh build.
	TArray<FSwimCellProbe> SwimCellProbes;
	std::vector<ftcore::WaterBody> PlanBodies; // the water bodies in the plan frame (WriteWaterRows), for the swim-in judge
	TArray<FString> SwimCellRows;
	// The director only with -World (its districts, story and tours); the water below runs either way, on
	// the director or, with no -World, on a water holder (FTWaterHolder.h) that plays nothing.
	AFTExploreDirector* Director = nullptr;
	if (!Places.IsEmpty())
	{
		Director = World->SpawnActor<AFTExploreDirector>(FVector(0.0, 0.0, 200.0), FRotator::ZeroRotator, Spawn);
		Director->WorldId = WorldId;
		for (const FDistrictPlace& Place : Places)
		{
			const ftcore::MassingVec Centre = ftcore::massingEnginePoint(Side, Place.CentreX, Place.CentreY, Place.Floor);
			Director->DistrictFloors.Add(static_cast<float>(Centre.z * 100.0));
			Director->DistrictCentres.Add(FVector2D(Centre.x * 100.0, Centre.y * 100.0));
			Director->DistrictSpawns.Add(Cm(ftcore::massingEnginePoint(Side, Place.SpawnX, Place.SpawnY, Place.SpawnFloor)));
		}
		// The tour's stops, in the table's order, and what the tour judges them by: the sea's level and the plan's square.
		for (const ftcore::TourStop& Stop : TourStops)
		{
			Director->TourStopIds.Add(Utf8(Stop.id));
			Director->TourStopKinds.Add(static_cast<uint8>(Stop.kind));
			Director->TourStopTargets.Add(Cm(ftcore::massingEnginePoint(Side, Stop.x, Stop.y, Stop.z)));
			Director->TourStopHasStart.Add(Stop.hasStart);
			Director->TourStopStarts.Add(
				Stop.hasStart ? Cm(ftcore::massingEnginePoint(Side, Stop.startX, Stop.startY, Stop.startZ)) : FVector::ZeroVector);
			Director->TourStopEdges.Add(static_cast<uint8>(Stop.edge));
			Director->TourStopStills.Add(Stop.still);
		}
		Director->bHasSeaLevel = bSea;
		Director->SeaLevel = 0.f; // the sea plane stands at the datum
	}
	bool bCanalRows = false;
	for (const ftcore::RoadBuild& RoadBuilt : RoadBuilds)
	{
		bCanalRows = bCanalRows || !RoadBuilt.waters.empty();
	}
	AFTWaterHolder* WaterHolder = nullptr;
	if (!Director && ftcore::massingHasWater(Boxes.data(), Boxes.size(), bSea, bCanalRows))
	{
		WaterHolder = World->SpawnActor<AFTWaterHolder>(FVector(0.0, 0.0, 200.0), FRotator::ZeroRotator, Spawn);
		WaterHolder->SetActorLabel(TEXT("WaterHolder"));
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: water: no -World: the water goes on a water holder (no director, no "
			"districts)."));
	}
	else if (!Director)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: water: no -World and no water to write (no grey water row, canal row "
			"or sea)."));
	}
	if (Director || WaterHolder)
	{
		WriteWaterRows(Params, Side, SeaWest, bSea, RoadBuilds, Field, Boxes, Director, WaterHolder, SwimCellProbes, SwimCellRows, PlanBodies);
	}
	if (Director)
	{
		Director->PlanSide = static_cast<float>(Side);
		Director->SetActorLabel(TEXT("ExploreDirector"));

		// The HUD minimap, baked from the very tables this map is built from (-Roads, -Streets, -Boxes, -StandInTowers,
		// -RoadDoors, -Height, -Sea, -Side; -MiniMapArea to crop), so the two can't drift. -NoMiniMap leaves it out.
		// The file names are the ones this build read above, not parsed a second time, so the two can't differ.
		FTMiniMapSource::FOptions MiniMapOptions;
		FTMiniMapSource::ParseOptions(*Params, TEXT(""), MiniMapOptions); // -StandInTowers and -MiniMapArea
		MiniMapOptions.Roads = RoadOptions.RoadsFile;
		MiniMapOptions.Streets = StreetsFile;
		MiniMapOptions.Boxes = BoxesFile;
		MiniMapOptions.Doors = RoadOptions.DoorsFile;
		MiniMapOptions.Height = HeightFile;
		MiniMapOptions.Side = Side;
		MiniMapOptions.SeaFromX = bSea ? SeaWest : -1.0e9;
		if (FParse::Param(*Params, TEXT("NoMiniMap")))
		{
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: minimap left out (-NoMiniMap)."));
		}
		else if (MiniMapOptions.Roads.IsEmpty() && MiniMapOptions.Streets.IsEmpty())
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: no minimap: it needs -Roads= or -Streets= (or say -NoMiniMap)."));
		}
		else
		{
			ftcore::MiniMapModel MiniMap;
			FString MiniMapError, MiniMapSkipped;
			if (FTMiniMapSource::Build(MiniMapOptions, MiniMap, MiniMapError, &MiniMapSkipped))
			{
				std::vector<std::uint8_t> Blob;
				ftcore::saveMiniMap(MiniMap, Blob);
				Director->MiniMapBlob.SetNumUninitialized(static_cast<int32>(Blob.size()));
				FMemory::Memcpy(Director->MiniMapBlob.GetData(), Blob.data(), Blob.size());
				UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: minimap from %s: roads=%d buildings=%d doors=%d blob=%d bytes%s%s"),
					*FTMiniMapSource::Describe(MiniMapOptions), static_cast<int32>(MiniMap.roads.size()),
					static_cast<int32>(MiniMap.buildings.size()), static_cast<int32>(MiniMap.doors.size()), Director->MiniMapBlob.Num(),
					MiniMapSkipped.IsEmpty() ? TEXT("") : TEXT("; left off: "), *MiniMapSkipped);
			}
			else
			{
				bMiniMapFailed = true;
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: minimap: %s"), *MiniMapError);
			}
		}
	}

	// The cells' instances, every component made at once (their collision is what the navmesh reads next), and the
	// lamps' lenses.
	Cells.Flush();
	const int32 LampLenses = FinishNightLamps(LampParts);
	if (bNightLamps)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: night lights: %d lamp points, %d shop points, %d lens instances."),
			LampParts.Lights->Data->LampAt.Num(), LampParts.Lights->Data->ShopAt.Num(), LampLenses);
	}

	// Whatever is still building (the sloped meshes' collision, the ground's) finishes before the navmesh reads it.
	FAssetCompilingManager::Get().FinishAllCompilation();

	// -ReadBack: the Landscape as built, its heightmap and its collision, against the field.
	const bool bReadBackHeld = ReadBackFile.IsEmpty() || ReadBack(*Land, *LandInfo, ReadField, ReadWindow, Side);

	int32 Reached = 0;
	int32 SpawnsReached = 0;
	int32 CoverageFails = 0;
	int32 BlockerNavFails = 0; // CheckBlockerNav's: fails the run with or without -Strict
	if (bNav && (Goals.Num() > 0 || Places.Num() > 0))
	{
		const ftcore::MassingNavSpan NavSpan =
			ftcore::massingNavSpan(ftcore::massingHeightFromValue(Lowest), ftcore::massingHeightFromValue(Highest));
		const double Low = NavSpan.low;
		const double High = NavSpan.high;
		const ftcore::MassingVec Centre =
			ftcore::massingEnginePoint(Side, (NavMinX + NavMaxX) * 0.5, (NavMinY + NavMaxY) * 0.5, (Low + High) * 0.5);
		ANavMeshBoundsVolume* Bounds =
			NavBounds(World, Spawn, Cm(Centre), FVector(NavMaxX - NavMinX, NavMaxY - NavMinY, High - Low) * 100.0);
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: nav bounds plan x %.1f to %.1f, y %.1f to %.1f (%d walls, %.0f m past their faces)."),
			NavMinX, NavMaxX, NavMinY, NavMaxY, static_cast<int32>(Walls.size()), ftcore::kMassingNavWallMargin);
		TArray<ANavMeshBoundsVolume*, TInlineAllocator<8>> HighBounds;
		HighNavBounds(World, Spawn, Side, NavSpan, Goals, Places, HighBounds);
		FNavigationSystem::AddNavigationSystemToWorld(*World, FNavigationSystemRunMode::EditorMode);
		UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
		if (!Nav)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: no navigation system in the new world."));
			World->DestroyWorld(false);
			return 1;
		}
		// A commandlet's editor world keeps the async-load lock, and the bounds wait for a tick.
		Nav->RemoveNavigationBuildLock(ENavigationBuildLock::AsyncLoadLock, UNavigationSystemV1::ELockRemovalRebuildAction::NoRebuild);
		Nav->OnNavigationBoundsUpdated(Bounds);
		for (ANavMeshBoundsVolume* HighBox : HighBounds)
		{
			Nav->OnNavigationBoundsUpdated(HighBox);
		}
		Nav->Tick(0.f);
		const double BuildStart = FPlatformTime::Seconds();
		Nav->Build();
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: navmesh built in %.0f s."), FPlatformTime::Seconds() - BuildStart);
		const ANavigationData* NavData = Nav->GetDefaultNavDataInstance(FNavigationSystem::DontCreate);
		LogNavAgent(NavData, TEXT("build"));
		LogWaterOnNav(World, Nav, NavData, SwimCellProbes, SwimCellRows);
		// The frontage blockers cut the navmesh: none has walkable navmesh inside it.
		if (NavData && !FrontRules.empty())
		{
			BlockerNavFails = CheckBlockerNav(*Nav, *NavData, Side, FrontBlockers);
		}
		FNavLocation From;
		if (!NavData || !Nav->ProjectPointToNavigation(EntryAt, From, kNavProjectExtent, NavData))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: the entry (%.1f, %.1f, %.1f) is not on the navmesh."), Entry[0], Entry[1],
				Entry[2]);
		}
		else
		{
			const FSharedConstNavQueryFilter Filter = ReachFilter(*NavData, ReachNodes);
			// Any off-mesh link may run one way, and then no reverse answer is read.
			const int32 MeshLinks = OffMeshLinkCount(*NavData);
			const bool bOneWayLinks = MeshLinks != 0;
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: reach: the navmesh has %d off-mesh links%s."), MeshLinks,
				bOneWayLinks ? TEXT(" (or is not Recast): a goal asked back from itself stays undecided") : TEXT("; every walk runs both ways"));
			FReachTally GoalTally, SpawnTally;
			for (const FGoal& Goal : Goals)
			{
				// A held goal is listed apart (logged with the table), never walked or counted.
				if (Goal.HeldAt == INDEX_NONE)
				{
					WalkGoal(*Nav, *NavData, Filter, From, Side, Goal, GoalTally, bOneWayLinks);
				}
			}
			for (int32 D = 0; D < Places.Num(); ++D)
			{
				const FDistrictPlace& Place = Places[D];
				WalkFromEntry(*Nav, *NavData, Filter, From, Side, FString::Printf(TEXT("district %d's spawn"), D), Place.SpawnX, Place.SpawnY,
					Place.SpawnFloor, SpawnTally, bOneWayLinks);
			}
			Reached = GoalTally.Reached;
			SpawnsReached = SpawnTally.Reached;
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: reach (search budget %u nodes): %s; %s%s."), ReachNodes,
				*ReachLine(TEXT("goals"), GoalTally, Counted), *ReachLine(TEXT("district spawns"), SpawnTally, Places.Num()), *FootingLine);
			// The reverse's summary, a line of its own after the reach line.
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: reach both ways: %s; %s."), *AskedLine(TEXT("goals"), GoalTally),
				*AskedLine(TEXT("district spawns"), SpawnTally));
		}
		// -NavDump: the polys in its box, after the reach (it judges nothing).
		if (bNavDump)
		{
			const ARecastNavMesh* Recast = Cast<ARecastNavMesh>(NavData);
			if (!Recast)
			{
				UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: -NavDump: the navigation data isn't a navmesh, so nothing is printed."));
			}
			else
			{
				FNavLocation DumpFrom;
				const bool bFrom = Nav->ProjectPointToNavigation(EntryAt, DumpFrom, kNavProjectExtent, NavData);
				// The reach check's budget, without ReachFilter's log line (so that line stays one a build).
				FSharedNavQueryFilter DumpFilter = NavData->GetDefaultQueryFilter()->GetCopy();
				DumpFilter->SetMaxSearchNodes(ReachNodes);
				LogNavDump(*Nav, *Recast, DumpFilter, bFrom ? &DumpFrom : nullptr, Side, NavDumpBox);
			}
		}
		// -Coverage: the navmesh's islands against the table, from the entry.
		if (!CoverageFile.IsEmpty())
		{
			const ARecastNavMesh* Recast = Cast<ARecastNavMesh>(NavData);
			if (!Recast)
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: coverage: the navigation data isn't a navmesh."));
				CoverageFails = 1;
			}
			else
			{
				CoverageFails = CheckCoverage(*Nav, *Recast, Side, EntryAt, CoveragePoints, CoverageProbes, Solids, bSea, 0.0, TEXT("-Sea"));
			}
		}
		LogSwimInDoors(Nav, NavData, EntryAt, Side, bSea, GreyRoomRows, GreyRoomsBuilt, Goals, Field, PlanBodies, Boxes, Walls, RoadBuilds);
	}
	else if (!CoverageFile.IsEmpty())
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildMassingWorld: coverage: no navmesh (-NoNav), so not checked."));
	}
	if (!bNav || (Goals.Num() == 0 && Places.Num() == 0))
	{
		LogSwimInDoors(nullptr, nullptr, EntryAt, Side, bSea, GreyRoomRows, GreyRoomsBuilt, Goals, Field, PlanBodies, Boxes, Walls, RoadBuilds);
	}

	int32 Actors = 0;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		++Actors;
	}
	{
		const FFTCellInstancer::FStats& CellStats = Cells.Stats();
		const auto PerKind = [&CellStats](EFTCellKind Kind) { return CellStats.PerKind[static_cast<int32>(Kind)]; };
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: Instancer: %d cells, %d components, %d instances (solid %d, walk %d, dressing %d); "
			"actors %d"), CellStats.Cells, CellStats.Components, CellStats.Instances, PerKind(EFTCellKind::Solid) + PerKind(EFTCellKind::Hidden) + PerKind(EFTCellKind::Blocker),
			PerKind(EFTCellKind::Walk), PerKind(EFTCellKind::NoCollide), Actors);
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: Instancer: of the solid, %d hidden colliders under kit meshes, %d frontage blockers; %d pieces fell back to "
			"actors (their materials don't draw instanced); %d sloped boxes stay actors."), PerKind(EFTCellKind::Hidden), PerKind(EFTCellKind::Blocker), CellStats.FallbackActors,
			Sloped);
	}
	if (!FTMaterialCheck::Run(World)) // -MaterialCheck: no null or default material on anything drawn, or no map
	{
		return 1;
	}
	if (!KitRows.IsEmpty())
	{
		UE_LOG(LogForgottenThird, Display,
			TEXT("FTBuildMassingWorld: kit: %d meshes placed on %d boxes, %d of the meshes with no collider; %d boxes only hidden; %d built boxes left as boxes."),
			KitPlaced, KitOnBox.Num(), KitNoCollider, KitHidden, BoxesLeft);
	}
	const FString ApartLine = Apart.IsEmpty() ? FString() : FString::Printf(TEXT(" (listed apart, not counted: %s)"), *Apart);
	const FString SpawnLine =
		Places.IsEmpty() ? FString() : FString::Printf(TEXT(", district spawns reached %d of %d"), SpawnsReached, Places.Num());
	const FString PlacedLine = GoalPlacements + SpawnPlacements == 0
		? FString()
		: FString::Printf(TEXT("; temporary placements: %d goals, %d spawns"), GoalPlacements, Places.IsEmpty() ? 0 : SpawnPlacements);
	UE_LOG(LogForgottenThird, Display,
		TEXT("FTBuildMassingWorld: %d rows: %d named and %d kit built (%d sloped meshes, %d tops nudged, %d of them off the ground), %d not built; "
			 "%d hidden walls; ground %d x %d samples (%.1f to %.1f m); %d actors; goals reached %d of %d%s%s%s%s."),
		static_cast<int32>(Boxes.size()), Named, Kit, Sloped, Nudged, Raised, Skipped, static_cast<int32>(Walls.size()), Samples, Samples,
		ftcore::massingHeightFromValue(Lowest), ftcore::massingHeightFromValue(Highest), Actors, Reached, Counted, *ApartLine, *SpawnLine,
		*PlacedLine, bNav ? TEXT("") : TEXT(" (no navmesh)"));

	// -HeroSubLevel: the corner's sub-level streams in with the strip, always loaded (loaded before BeginPlay, so the lamp
	// pool gathers both levels' night lights). A sub-level not built yet is simply missing until its run saves it.
	if (bHeroSubLevel)
	{
		ULevelStreamingAlwaysLoaded* Streaming = NewObject<ULevelStreamingAlwaysLoaded>(World, NAME_None, RF_NoFlags);
		Streaming->SetWorldAssetByPackageName(FName(*HeroSubLevelPath));
		World->AddStreamingLevel(Streaming);
		const bool bThere = FPackageName::DoesPackageExist(HeroSubLevelPath);
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld -HeroSubLevel: %s streams in always loaded%s."), *HeroSubLevelPath,
			bThere ? TEXT("") : TEXT(" (not built yet: run -HeroCornerOnly)"));
	}

	FAssetCompilingManager::Get().FinishAllCompilation();
	FAssetRegistryModule::AssetCreated(World);
	Package->MarkPackageDirty();
	FSavePackageArgs Save;
	Save.TopLevelFlags = RF_Public | RF_Standalone;
	Save.SaveFlags = SAVE_NoError;
	const bool bSaved = UPackage::SavePackage(Package, World, *File, Save);
	// Read after the save, from the world that was saved, so asking for the dump can't change the map.
	int32 DumpRows = 0;
	const FString DumpText = bSaved && !DumpFile.IsEmpty() ? ActorDump(World, DumpRows) : FString();
	World->DestroyWorld(false);
	if (!bSaved)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: couldn't save %s."), *File);
		return 1;
	}
	OldMap.Commit();
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: saved %s."), *File);
	if (!DumpFile.IsEmpty())
	{
		if (!FFileHelper::SaveStringToFile(DumpText, *DumpFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld: couldn't write the dump to %s."), *DumpFile);
			return 1;
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildMassingWorld: dumped %d actors to %s."), DumpRows, *DumpFile);
	}
	const bool bShort = bNav && (Reached < Counted || SpawnsReached < Places.Num() || FootingHeld < Places.Num() || CoverageFails > 0);
	return BlockerNavFails > 0 || (bStrict && (bShort || !bReadBackHeld || bMiniMapFailed)) ? 1 : 0;
#else
	UE_LOG(LogForgottenThird, Error, TEXT("FTBuildMassingWorld needs an editor build."));
	return 1;
#endif
}
