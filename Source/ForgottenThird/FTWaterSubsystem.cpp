#include "FTWaterSubsystem.h"
#include "FTWaterSurfaceDraw.h"

#include "FTCharacterFillSubsystem.h"
#include "FTExploreDirector.h"
#include "FTLookSubsystem.h"
#include "FTRainSubsystem.h"
#include "FTText.h"
#include "FTWorldClockSubsystem.h"
#include "FTSceneLook.h"
#include "FTVfxComponent.h"
#include "ForgottenThird.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/StaticMesh.h"
#include "HAL/PlatformTime.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/PackageName.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"

#include "ftcore/Vfx.h"
#include "ftcore/WaterDraw.h"

#include <string>

namespace
{
// The eye counts as in the water from this far over the surface (m): the near plane's lower edge and a frame's
// travel; the material cuts at the line itself.
constexpr float kWaterViewMargin = 0.5f;

TAutoConsoleVariable<int32> CVarWaterSurface(TEXT("ft.Water.Surface"), 0,
	TEXT("1: the wade, swim and eye read the tide and waves of Data/Water/water.json (ftcore::WaterSurfaceModel); 0: each body flat at its level."),
	ECVF_Default);
TAutoConsoleVariable<float> CVarWaterCanalSkyLow(TEXT("r.FT.Water.CanalSkyLow"), ftcore::kWaterCanalSkyLow,
	TEXT("The canal's sky reflection, 0..1, on a tier with no screen-space and no Lumen reflections (Low; ftcore::waterCanalSky): the engine adds the open sky there with nothing to hide it, so a walled canal reads cream. 1 turns this off."),
	ECVF_Default);
// On by default: at Low the rings cost under 0.3 ms after drift in two of three interleaved pairs (water block 1).
TAutoConsoleVariable<int32> CVarWaterRainRings(TEXT("r.FT.Water.RainRings"), 1,
	TEXT("1 (the default) lays rain rings on the sea's and the canals' surfaces, as many as the rain is hard (the water collection's RainRings; ftcore::waterRainRings). 0: the water's surfaces take no rain."),
	ECVF_Default);
// The sea's underwater fog: the ceiling on its lamp-lit Lum by full day (the noon maximum measured in game and a margin);
// by night the ceiling is 0, so the fog takes no lamp light. 0 or under: no ceiling (the control).
TAutoConsoleVariable<float> CVarWaterLumCeilGain(TEXT("r.FT.Water.LumCeilGain"), 0.f,
	TEXT("The sea's underwater fog's Lum ceiling by full day; times the world clock's daylight (ftcore::WaterBodies::lumCeiling), only with ft.Water.Surface 1 and the eye in a sea. 0 or under: none."),
	ECVF_Default);

// The floaters: an instance counts as afloat within this far of its sea's level (m; a buoy's top mark stands 1 m up).
constexpr float kFloatLevelReachM = 1.5f;
// The roads build's cylinder (FTBuildRoads), which the floaters are laid as.
const TCHAR* const kFloatMeshPath = TEXT("/Engine/BasicShapes/Cylinder.Cylinder");
// The floaters' cost is logged as a mean over this many ticks (not in shipping).
constexpr int32 kFloatTimedFrames = 600;

// The tier's reflections as the single-layer water sees them, from the engine's own switches (looked up once).
ftcore::WaterReflectTier ReadReflectTier()
{
	static IConsoleVariable* const WaterReflection = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Water.SingleLayer.Reflection"));
	static IConsoleVariable* const SsrQuality = IConsoleManager::Get().FindConsoleVariable(TEXT("r.SSR.Quality"));
	static IConsoleVariable* const LumenAllow = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.Reflections.Allow"));
	static IConsoleVariable* const Method = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ReflectionMethod"));
	ftcore::WaterReflectTier Tier;
	Tier.waterReflection = WaterReflection ? WaterReflection->GetInt() : 1;
	// A switch not found reads as reflections on, so the canal is left as it is.
	Tier.ssrQuality = SsrQuality ? SsrQuality->GetInt() : 1;
	Tier.lumenReflections = (!LumenAllow || LumenAllow->GetInt() != 0) && (!Method || Method->GetInt() == 1);
	return Tier;
}
// The lead's half width where the surface meets it (cm): the surfaces draw the churn and the contact line around it.
constexpr double kLeadWaterlineCm = 24.0;
// The underwater view by the body's kind (linear colours): the water's own colour near the surface and far down, and
// what a metre of it takes from each of red, green and blue. A canal is green and closes in within some fifteen metres; open
// water is the blue its surface shows from above and is seen far through.
struct FWaterView
{
	FLinearColor Tint;
	FLinearColor Deep;
	FLinearColor Extinct;
};
const FWaterView kCanalView{FLinearColor(0.24f, 0.38f, 0.27f), FLinearColor(0.035f, 0.11f, 0.11f), FLinearColor(0.30f, 0.13f, 0.17f)};
const FWaterView kLakeView{FLinearColor(0.17f, 0.35f, 0.33f), FLinearColor(0.025f, 0.10f, 0.14f), FLinearColor(0.25f, 0.10f, 0.11f)};
const FWaterView kSeaView{FLinearColor(0.18f, 0.50f, 0.68f), FLinearColor(0.022f, 0.11f, 0.27f), FLinearColor(0.20f, 0.06f, 0.05f)};
} // namespace

FFTWaterBodyRow FFTWaterBodyRow::From(const ftcore::WaterBody& Body)
{
	FFTWaterBodyRow Row;
	Row.Kind = static_cast<uint8>(Body.kind);
	Row.Shape = static_cast<uint8>(Body.shape);
	Row.bWaves = Body.waves;
	Row.Level = Body.level;
	Row.Bed = Body.bed;
	Row.Flow = FVector2D(Body.flow.x, Body.flow.y);
	Row.Centre = FVector2D(Body.centre.x, Body.centre.y);
	Row.Half = FVector2D(Body.half.x, Body.half.y);
	Row.CosYaw = Body.cosYaw;
	Row.SinYaw = Body.sinYaw;
	Row.BuoyLine = Body.buoyLine;
	Row.ShelfBed = Body.shelfBed;
	Row.Shelf = Body.shelf;
	Row.Batter = Body.batter;
	Row.Lip = Body.lip;
	for (std::size_t I = 0; I < Body.pointCount; ++I)
	{
		Row.Points.Add(FVector2D(Body.points[I].x, Body.points[I].y));
	}
	Row.bSwimDeep = Body.swimDeep;
	Row.bHasDiveArea = Body.hasDiveArea;
	Row.DiveMin = FVector2D(Body.diveMin.x, Body.diveMin.y);
	Row.DiveMax = FVector2D(Body.diveMax.x, Body.diveMax.y);
	return Row;
}

ftcore::WaterBody FFTWaterBodyRow::ToBody() const
{
	ftcore::WaterBody Body;
	Body.kind = static_cast<ftcore::WaterKind>(FMath::Min<uint8>(Kind, static_cast<uint8>(ftcore::WaterKind::Sea)));
	Body.shape = static_cast<ftcore::WaterShape>(FMath::Min<uint8>(Shape, static_cast<uint8>(ftcore::WaterShape::HalfPlane)));
	Body.waves = bWaves;
	Body.level = Level;
	Body.bed = Bed;
	Body.flow = {static_cast<float>(Flow.X), static_cast<float>(Flow.Y)};
	Body.centre = {static_cast<float>(Centre.X), static_cast<float>(Centre.Y)};
	Body.half = {static_cast<float>(Half.X), static_cast<float>(Half.Y)};
	Body.cosYaw = CosYaw;
	Body.sinYaw = SinYaw;
	Body.buoyLine = BuoyLine;
	Body.shelfBed = ShelfBed;
	Body.shelf = Shelf;
	Body.batter = Batter;
	Body.lip = Lip;
	const int32 Count = FMath::Min(Points.Num(), static_cast<int32>(ftcore::kWaterMaxPoints));
	Body.pointCount = static_cast<std::uint8_t>(Count);
	for (int32 I = 0; I < Count; ++I)
	{
		Body.points[static_cast<std::size_t>(I)] = {static_cast<float>(Points[I].X), static_cast<float>(Points[I].Y)};
	}
	Body.swimDeep = bSwimDeep;
	Body.hasDiveArea = bHasDiveArea;
	Body.diveMin = {static_cast<float>(DiveMin.X), static_cast<float>(DiveMin.Y)};
	Body.diveMax = {static_cast<float>(DiveMax.X), static_cast<float>(DiveMax.Y)};
	return Body;
}

FFTWaterExitRow FFTWaterExitRow::From(const ftcore::WaterExit& Exit)
{
	FFTWaterExitRow Row;
	Row.Kind = static_cast<uint8>(Exit.kind);
	Row.Foot = FVector2D(Exit.foot.x, Exit.foot.y);
	Row.Top = FVector2D(Exit.top.x, Exit.top.y);
	Row.TopZ = Exit.topZ;
	Row.Out = FVector2D(Exit.out.x, Exit.out.y);
	return Row;
}

ftcore::WaterExit FFTWaterExitRow::ToExit() const
{
	ftcore::WaterExit Exit;
	Exit.kind = Kind == static_cast<uint8>(ftcore::WaterExitKind::Steps) ? ftcore::WaterExitKind::Steps : ftcore::WaterExitKind::Ladder;
	Exit.foot = {static_cast<float>(Foot.X), static_cast<float>(Foot.Y)};
	Exit.top = {static_cast<float>(Top.X), static_cast<float>(Top.Y)};
	Exit.topZ = TopZ;
	Exit.out = {static_cast<float>(Out.X), static_cast<float>(Out.Y)};
	return Exit;
}

bool UFTWaterSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && (World->WorldType == EWorldType::Game || World->WorldType == EWorldType::PIE);
}

void UFTWaterSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	Water = ftcore::WaterBodies{};
	for (TActorIterator<AFTExploreDirector> It(&InWorld); It; ++It)
	{
		for (const FFTWaterExitRow& Row : It->WaterExits)
		{
			Water.addExit(Row.ToExit());
		}
		for (const FFTWaterBodyRow& Row : It->WaterBodies)
		{
			if (!Water.add(Row.ToBody()))
			{
				UE_LOG(LogForgottenThird, Warning, TEXT("Water: a body of %s was refused (no footprint, or more than %d)."), *It->GetName(),
					static_cast<int32>(ftcore::kWaterMaxBodies));
			}
		}
	}
	bHasBodies = Water.count() > 0;
	if (bHasBodies)
	{
		int32 Seas = 0;
		for (std::size_t I = 0; I < Water.count(); ++I)
		{
			Seas += Water.body(I).kind == ftcore::WaterKind::Sea ? 1 : 0;
		}
		UE_LOG(LogForgottenThird, Display, TEXT("Water: %d bodies (%d sea): wade to %.1f m, deep wade to %.1f m, swim over it."),
			static_cast<int32>(Water.count()), Seas, ftcore::kWaterWadeDepth, ftcore::kWaterSwimDepth);
		int32 Ladders = 0;
		for (std::size_t I = 0; I < Water.exitCount(); ++I)
		{
			Ladders += Water.exit(I).kind == ftcore::WaterExitKind::Ladder ? 1 : 0;
		}
		for (std::size_t I = 0; I < Water.count(); ++I)
		{
			const ftcore::WaterBody& Body = Water.body(I);
			if (Body.batter > 0.f)
			{
				UE_LOG(LogForgottenThird, Display, TEXT("Water: body %d (%s): %.2f m at its walls on a %.1f m shelf, %.2f m past its lip, %.2f m in the middle."),
					static_cast<int32>(I), ANSI_TO_TCHAR(ftcore::waterKindName(Body.kind)), Body.level - Body.shelfBed, Body.shelf,
					Body.level - Body.shelfBed + Body.lip, Body.level - Body.bed);
			}
		}
		UE_LOG(LogForgottenThird, Display, TEXT("Water: %d ways out (%d ladders, %d flights of steps); a jump at any other wall is the fallback."),
			static_cast<int32>(Water.exitCount()), Ladders, static_cast<int32>(Water.exitCount()) - Ladders);
		// The tide and the waves (Data/Water/water.json; its defaults when it is missing or refused).
		const FString File = FPaths::ProjectDir() / TEXT("Data/Water/water.json");
		TArray<uint8> Bytes;
		std::string Error;
		if (!IFileManager::Get().FileExists(*File) || !FFileHelper::LoadFileToArray(Bytes, *File) ||
			!ftcore::parseWaterSpec(FT::BytesAsText(Bytes), Surface.spec, &Error))
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("Water: Data/Water/water.json missing or refused (%s); the built-in tide and waves."), *FT::ToFString(Error).TrimEnd());
		}
		UpdateSurface(true);
		// A level streamed in later may bring the floaters: looked for again on the next tick the model is on, until found.
		LevelAddedHandle = FWorldDelegates::LevelAddedToWorld.AddWeakLambda(this, [this](ULevel*, UWorld* Into)
		{
			if (Into == GetWorld() && FloatGroups.Num() == 0)
			{
				bFloatSearch = true;
			}
		});
		// What the surfaces read (rings, the lead, the sun under water) and the splash; each is done without if missing.
		const FString Path = FTScene::LookWaterCollection;
		SurfaceParams = LoadObject<UMaterialParameterCollection>(nullptr, *(Path + TEXT(".") + FPackageName::GetShortName(Path)), nullptr, LOAD_NoWarn | LOAD_Quiet);
		SplashSystem = LoadObject<UNiagaraSystem>(nullptr, *UFTVfxComponent::SystemPath(TEXT("water_splash")), nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!SurfaceParams)
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("Water: %s is missing (FTBuildLookMaterials -Water builds it); no rings, wake or light shafts."),
				FTScene::LookWaterCollection);
		}
		if (!SplashSystem)
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("Water: no water_splash effect (FTBuildVfx -Only=water_splash builds it)."));
		}
	}
}

void UFTWaterSubsystem::Deinitialize()
{
	FWorldDelegates::LevelAddedToWorld.Remove(LevelAddedHandle);
	LevelAddedHandle.Reset();
	Super::Deinitialize();
}

float UFTWaterSubsystem::WaterTime() const
{
	const UWorld* World = GetWorld();
	return World ? static_cast<float>(World->GetTimeSeconds()) : 0.f;
}

TStatId UFTWaterSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UFTWaterSubsystem, STATGROUP_Tickables);
}

void UFTWaterSubsystem::ApplyTune()
{
#if UE_BUILD_SHIPPING
	// A tuning switch for stills: not in a shipping build.
	return;
#else
	// -WaterTune=<Name>=<value>,...: each name is tried on the water collection, then on the underwater view.
	FString Tune;
	if (!FParse::Value(FCommandLine::Get(), TEXT("WaterTune="), Tune, false) || Tune.IsEmpty())
	{
		return;
	}
	UWorld* World = GetWorld();
	UMaterialParameterCollectionInstance* Params = World && SurfaceParams ? World->GetParameterCollectionInstance(SurfaceParams) : nullptr;
	TArray<FString> Pairs;
	Tune.ParseIntoArray(Pairs, TEXT(","));
	for (const FString& Pair : Pairs)
	{
		FString Name, Value;
		if (!Pair.Split(TEXT("="), &Name, &Value) || !Value.IsNumeric())
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("Water: -WaterTune: \"%s\" is not <Name>=<number>."), *Pair);
			continue;
		}
		const float Number = FCString::Atof(*Value);
		const bool bSurface = Params && Params->SetScalarParameterValue(FName(*Name), Number);
		if (Underwater)
		{
			Underwater->SetScalarParameterValue(FName(*Name), Number);
		}
		UE_LOG(LogForgottenThird, Display, TEXT("Water: tune %s = %g (%s)."), *Name, Number,
			bSurface ? TEXT("the water collection") : Underwater ? TEXT("the underwater view") : TEXT("kept for the underwater view"));
	}
#endif
}

void UFTWaterSubsystem::UpdateSurface(bool bForce)
{
	UWorld* World = GetWorld();
	const bool bOn = CVarWaterSurface.GetValueOnGameThread() != 0;
	if (bOn != bSurfaceOn)
	{
		bSurfaceOn = bOn;
		Water.setSurface(bOn ? &Surface : nullptr);
		UE_LOG(LogForgottenThird, Display, TEXT("Water: the surface model is %s."), bOn ? TEXT("on (tide and waves)") : TEXT("off (flat at each level)"));
		bForce = true;
	}
	if (!World)
	{
		return;
	}
	// Off: the bodies read flat at their levels (setSurface(nullptr)) and nothing else is done; the next flip on forces
	// the sets and the waves through.
	if (!bSurfaceOn)
	{
		if (Draw)
		{
			Draw->SetShown(false);
		}
		return;
	}
	if (const UFTWorldClockSubsystem* Clock = World->GetSubsystem<UFTWorldClockSubsystem>())
	{
		Surface.totalHours = static_cast<double>(Clock->GetClock().day) * 24.0 + Clock->GetClock().hours;
	}
	const UFTLookSubsystem* LookSys = World->GetSubsystem<UFTLookSubsystem>();
	static const ftcore::SceneLook kNoLook{};
	const ftcore::SceneLook& Look = LookSys ? LookSys->GetLook() : kNoLook;
	const UFTRainSubsystem* Rain = World->GetSubsystem<UFTRainSubsystem>();
	const float Storm = Rain ? FMath::Clamp(Rain->GetIntensity(), 0.f, 1.f) : 0.f;
	// The sets are rebuilt when the weather moves enough to show (a few times a minute at most in a turning storm).
	if (bForce || FMath::Abs(Storm - SurfaceStorm) > 0.02f || FMath::Abs(Look.windMps - SurfaceWind) > 0.1f ||
		FMath::Abs(Look.seaSwellM - SurfaceSwell) > 0.02f)
	{
		Surface.sets = ftcore::waterWaveSets(Look, Storm, Surface.spec.waves);
		SurfaceStorm = Storm;
		SurfaceWind = Look.windMps;
		SurfaceSwell = Look.seaSwellM;
		bForce = true;
	}
	// The tiles: built the first time the model is on, its waves pushed when the sets move, its tide when it moves.
	if (!Draw)
	{
		Draw = NewObject<UFTWaterSurfaceDraw>(this);
		if (Draw->Build(*World, Water, Surface.spec.waves))
		{
			bForce = true;
		}
		// A body whose flat plane stays (or every body, with no tiles) is read flat too, so the swim matches the picture.
		// A bit per body only: none past the bodies' count.
		const std::size_t BodyCount = Water.count();
		const uint32 BodyBits = BodyCount >= 32 ? 0xFFFFFFFFu : (1u << BodyCount) - 1u;
		Water.setSurfaceFlat(~Draw->DrawnBodies() & BodyBits);
	}
	if (bForce)
	{
		Draw->PushWaves(Surface);
	}
	else
	{
		Draw->PushTide(Surface);
	}
	Draw->SetShown(true);
}

void UFTWaterSubsystem::TickFloaters()
{
	if (!bSurfaceOn)
	{
		if (bFloatsRiding)
		{
			ShowFloaters(false);
		}
		return;
	}
	if (bFloatSearch && FloatGroups.Num() == 0)
	{
		bFloatSearch = false;
		FindFloaters();
	}
	if (FloatGroups.Num() == 0)
	{
		return;
	}
	if (!bFloatsRiding)
	{
		ShowFloaters(true);
	}
	RideFloaters();
}

bool UFTWaterSubsystem::FindFloaters()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	static const FName RoadTag(TEXT("FTRoad"));
	// Once, when the model is first on (and after a level streams in until found): allocating here is fine.
	TArray<FFloatGroup> Groups;
	TArray<FFloatPoint> Points;
	TMap<UMaterialInterface*, int32> PerMaterial;
	int32 Mixed = 0;
	double MinX = TNumericLimits<double>::Max(), MinY = TNumericLimits<double>::Max();
	double MaxX = TNumericLimits<double>::Lowest(), MaxY = TNumericLimits<double>::Lowest();
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		It->ForEachComponent<UInstancedStaticMeshComponent>(false, [&](UInstancedStaticMeshComponent* Comp)
		{
			if (!Comp || Comp->IsA<UHierarchicalInstancedStaticMeshComponent>() || !Comp->ComponentHasTag(RoadTag) ||
				Comp->GetCollisionEnabled() != ECollisionEnabled::NoCollision || !Comp->GetStaticMesh() ||
				Comp->GetStaticMesh()->GetPathName() != kFloatMeshPath || Comp->GetInstanceCount() == 0)
			{
				return;
			}
			int32 StartCull = 0, EndCull = 0;
			Comp->GetCullDistances(StartCull, EndCull);
			if (EndCull != 0)
			{
				return;
			}
			const int32 Count = Comp->GetInstanceCount();
			FFloatGroup Group;
			Group.Built = Comp;
			Group.bBuiltVisible = Comp->GetVisibleFlag();
			Group.Base.Reserve(Count);
			Group.Point.Reserve(Count);
			int32 Afloat = 0;
			for (int32 I = 0; I < Count; ++I)
			{
				FTransform At;
				if (!Comp->GetInstanceTransform(I, At, true))
				{
					continue;
				}
				const FVector L = At.GetLocation();
				const ftcore::Vec2 P{static_cast<float>(L.X * 0.01), static_cast<float>(L.Y * 0.01)};
				const int32 Body = Water.bodyAt(P);
				if (Body < 0 || Water.body(static_cast<std::size_t>(Body)).kind != ftcore::WaterKind::Sea ||
					!(FMath::Abs(static_cast<float>(L.Z * 0.01) - Water.body(static_cast<std::size_t>(Body)).level) <= kFloatLevelReachM))
				{
					continue;
				}
				++Afloat;
				// A buoy's pieces stand on one place: one point for them all (to the centimetre).
				int32 Found = INDEX_NONE;
				for (int32 K = 0; K < Points.Num(); ++K)
				{
					if (Points[K].Body == Body && FMath::Abs(Points[K].P.x - P.x) < 0.01f && FMath::Abs(Points[K].P.y - P.y) < 0.01f)
					{
						Found = K;
						break;
					}
				}
				if (Found == INDEX_NONE)
				{
					FFloatPoint Point;
					Point.P = P;
					Point.Body = Body;
					Found = Points.Add(Point);
				}
				Group.Base.Add(At);
				Group.Point.Add(Found);
				MinX = FMath::Min(MinX, L.X);
				MaxX = FMath::Max(MaxX, L.X);
				MinY = FMath::Min(MinY, L.Y);
				MaxY = FMath::Max(MaxY, L.Y);
			}
			if (Afloat == 0)
			{
				return;
			}
			if (Afloat != Count)
			{
				// Floaters and other pieces in one component: the built one can't be hidden without the rest.
				Mixed += Count - Afloat;
				return;
			}
			PerMaterial.FindOrAdd(Comp->GetMaterial(0)) += Count;
			Group.Work = Group.Base;
			Groups.Add(MoveTemp(Group));
		});
	}
	if (Groups.Num() == 0 && Mixed == 0)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("Water: no floaters in the sea; nothing rides."));
		return false;
	}
	int32 Pieces = 0;
	for (const FFloatGroup& Group : Groups)
	{
		Pieces += Group.Base.Num();
	}
	// The pen the build lays from these extents (the side lines along x from 4 m off the quay, the outer line along y).
	const double OutM = Groups.Num() > 0 ? FMath::RoundToDouble(MaxX - MinX) * 0.01 : 0.0;
	const double AlongM = Groups.Num() > 0 ? FMath::RoundToDouble(MaxY - MinY) * 0.01 : 0.0;
	const ftcore::WaterPenCount Pen = ftcore::waterPenCount(OutM, AlongM);
	TArray<int32> Counts;
	PerMaterial.GenerateValueArray(Counts);
	Counts.Sort(TGreater<int32>());
	bool bMatch = Mixed == 0 && Pen.pieces > 0 && static_cast<std::size_t>(Pieces) == Pen.pieces && Counts.Num() <= static_cast<int32>(Pen.perTint.size());
	for (int32 K = 0; bMatch && K < static_cast<int32>(Pen.perTint.size()); ++K)
	{
		bMatch = static_cast<std::size_t>(K < Counts.Num() ? Counts[K] : 0) == Pen.perTint[K];
	}
	FString Per;
	for (const int32 C : Counts)
	{
		Per += FString::Printf(TEXT("%s%d"), Per.IsEmpty() ? TEXT("") : TEXT("/"), C);
	}
	FString Want;
	for (const std::size_t C : Pen.perTint)
	{
		if (C > 0)
		{
			Want += FString::Printf(TEXT("%s%d"), Want.IsEmpty() ? TEXT("") : TEXT("/"), static_cast<int32>(C));
		}
	}
	if (!bMatch)
	{
		UE_LOG(LogForgottenThird, Warning,
			TEXT("Water: the floaters found don't match the pen the build lays (%d pieces in %d components, per material %s, %d in mixed components; a %.2f x %.2f m pen lays %d, per material %s): left as built."),
			Pieces, Groups.Num(), *Per, Mixed, OutM, AlongM, static_cast<int32>(Pen.pieces), *Want);
		return false;
	}
	FloatGroups = MoveTemp(Groups);
	FloatPoints = MoveTemp(Points);
	UE_LOG(LogForgottenThird, Display, TEXT("Water: %d floaters (%d places, %d components, per material %s) match a %.2f x %.2f m pen: they ride the surface."),
		Pieces, FloatPoints.Num(), FloatGroups.Num(), *Per, OutM, AlongM);
	return true;
}

void UFTWaterSubsystem::ShowFloaters(bool bRiding)
{
	bFloatsRiding = bRiding;
	for (FFloatGroup& Group : FloatGroups)
	{
		UInstancedStaticMeshComponent* Built = Group.Built.Get();
		if (!Built)
		{
			continue;
		}
		UInstancedStaticMeshComponent* Riding = Group.Riding.Get();
		if (bRiding && !Riding)
		{
			// The movable copy on the built one's holder: its mesh, materials, shadow, traced and lit as it is.
			AActor* Holder = Built->GetOwner();
			Riding = Holder ? NewObject<UInstancedStaticMeshComponent>(Holder, NAME_None, RF_Transient) : nullptr;
			if (!Riding)
			{
				continue;
			}
			Riding->SetMobility(EComponentMobility::Movable);
			Riding->SetStaticMesh(Built->GetStaticMesh());
			for (int32 Slot = 0; Slot < Built->GetNumMaterials(); ++Slot)
			{
				Riding->SetMaterial(Slot, Built->GetMaterial(Slot));
			}
			Riding->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Riding->SetCanEverAffectNavigation(false);
			Riding->SetCastShadow(Built->CastShadow);
			Riding->bCastDynamicShadow = Built->bCastDynamicShadow;
			Riding->SetVisibleInRayTracing(Built->bVisibleInRayTracing);
			Riding->bAffectDistanceFieldLighting = Built->bAffectDistanceFieldLighting;
			Riding->bAffectDynamicIndirectLighting = Built->bAffectDynamicIndirectLighting;
			Riding->bReceivesDecals = Built->bReceivesDecals;
			Riding->LightingChannels = Built->LightingChannels;
			// The same per-instance random, in the same instance order.
			Riding->InstancingRandomSeed = Built->InstancingRandomSeed;
			if (USceneComponent* Root = Holder->GetRootComponent())
			{
				Riding->SetupAttachment(Root);
			}
			Riding->RegisterComponent();
			Holder->AddInstanceComponent(Riding);
			Riding->AddInstances(Group.Base, false, true, false);
			if (Built->NumCustomDataFloats > 0)
			{
				Riding->SetNumCustomDataFloats(Built->NumCustomDataFloats);
				const int32 N = Built->NumCustomDataFloats;
				for (int32 I = 0; I < Group.Base.Num() && (I + 1) * N <= Built->PerInstanceSMCustomData.Num(); ++I)
				{
					Riding->SetCustomData(I, TArrayView<const float>(Built->PerInstanceSMCustomData.GetData() + I * N, N));
				}
			}
			Group.Riding = Riding;
		}
		if (Riding)
		{
			Riding->SetVisibility(bRiding);
		}
		// The built one is never changed, only hidden while the copy rides: off again, it shows exactly as built.
		Built->SetVisibility(bRiding ? false : Group.bBuiltVisible);
	}
	UE_LOG(LogForgottenThird, Display, TEXT("Water: the floaters %s."), bRiding ? TEXT("ride the surface") : TEXT("stand as built"));
}

void UFTWaterSubsystem::RideFloaters()
{
#if !UE_BUILD_SHIPPING
	const uint64 Start = FPlatformTime::Cycles64();
#endif
	const float T = WaterTime();
	for (FFloatPoint& Point : FloatPoints)
	{
		Point.LiftCm = Water.floatLiftM(static_cast<std::size_t>(Point.Body), Point.P, T) * 100.f;
	}
	for (FFloatGroup& Group : FloatGroups)
	{
		UInstancedStaticMeshComponent* Riding = Group.Riding.Get();
		if (!Riding)
		{
			continue;
		}
		for (int32 I = 0; I < Group.Base.Num(); ++I)
		{
			FVector At = Group.Base[I].GetLocation();
			At.Z += FloatPoints[Group.Point[I]].LiftCm;
			Group.Work[I].SetLocation(At);
		}
		Riding->BatchUpdateInstancesTransforms(0, TArrayView<const FTransform>(Group.Work), true, true, true);
	}
#if !UE_BUILD_SHIPPING
	FloatCycles += FPlatformTime::Cycles64() - Start;
	if (++FloatFrames >= kFloatTimedFrames)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("Water: the floaters cost %.4f ms a tick on the game thread (mean of %d; %d places)."),
			FPlatformTime::ToMilliseconds64(FloatCycles) / FloatFrames, FloatFrames, FloatPoints.Num());
		FloatCycles = 0;
		FloatFrames = 0;
	}
#endif
}

void UFTWaterSubsystem::Splash(const FVector& WhereCm, float Strength)
{
	UWorld* World = GetWorld();
	if (!SplashSystem || !World || !(Strength > 0.f))
	{
		return;
	}
	if (UNiagaraComponent* Effect = UNiagaraFunctionLibrary::SpawnSystemAtLocation(World, SplashSystem, WhereCm, FRotator::ZeroRotator, FVector::OneVector, true, true,
			ENCPoolMethod::AutoRelease))
	{
		static const FName SpeedScale(UTF8_TO_TCHAR(ftcore::kVfxUserSpeedScale));
		static const FName ShapeScale(UTF8_TO_TCHAR(ftcore::kVfxUserShapeScale));
		Effect->SetVariableFloat(SpeedScale, FMath::Lerp(0.55f, 1.25f, Strength));
		Effect->SetVariableVec3(ShapeScale, FVector(FMath::Lerp(0.7f, 1.3f, Strength)));
	}
}

void UFTWaterSubsystem::Cue(const ftcore::WaterCueEvent& Event, bool bFromLead)
{
	const float Want = ftcore::waterCueStir(Rings, Event, bFromLead);
	if (Want > 0.f)
	{
		const ftcore::Vec2 P{Event.at[0], Event.at[1]};
		float SurfaceM = Event.at[2];
		Water.surfaceHeight(P, WaterTime(), SurfaceM);
		Splash(FVector(Event.at[0] * 100.0, Event.at[1] * 100.0, SurfaceM * 100.0 + 2.0), Want);
	}
}

void UFTWaterSubsystem::Touch(const ftcore::WaterToucher& In)
{
	if (Touchers < kMaxTouchers)
	{
		Touched[Touchers++] = In;
	}
}

void UFTWaterSubsystem::Tick(float DeltaTime)
{
	UpdateSurface(false);
	TickFloaters();
	PushSurface(DeltaTime);
	Touchers = 0; // the field reads them in PushSurface; the bodies send them again next tick
	UWorld* World = GetWorld();
	const APlayerController* Player = World ? World->GetFirstPlayerController() : nullptr;
	if (!Player || !Player->PlayerCameraManager)
	{
		return;
	}
	const FVector Eye = Player->PlayerCameraManager->GetCameraLocation();
	const ftcore::Vec2 At{static_cast<float>(Eye.X * 0.01), static_cast<float>(Eye.Y * 0.01)};
	const float EyeZ = static_cast<float>(Eye.Z * 0.01);
	const ftcore::WaterCamera Cam = Water.camera(At, EyeZ, WaterTime(), kWaterViewMargin);
	SetView(Cam.under, Cam.surface * 100.f, Cam.body);
	const bool bNowUnder = Cam.under && Cam.depth > 0.f;
	Depth = bNowUnder ? Cam.depth : 0.f;
	if (bNowUnder != bUnder)
	{
		bUnder = bNowUnder;
		const FName Kind(Cam.body >= 0 ? ANSI_TO_TCHAR(ftcore::waterKindName(Water.body(static_cast<std::size_t>(Cam.body)).kind)) : TEXT("none"));
		UE_LOG(LogForgottenThird, Display, TEXT("Water: the view %s (%s, %.2f m under)."), bUnder ? TEXT("went under the surface") : TEXT("came out of the water"),
			*Kind.ToString(), Depth);
		OnCameraWater.Broadcast(bUnder, Depth, Kind);
	}
}

void UFTWaterSubsystem::SetView(bool bWet, float SurfaceCm, int32 Body)
{
	if (bWet && !Volume && !bMaterialMissing)
	{
		UMaterialInterface* Parent = LoadObject<UMaterialInterface>(nullptr, FTScene::LookUnderwaterMaterial);
		UWorld* World = GetWorld();
		if (!Parent || !World)
		{
			bMaterialMissing = true;
			UE_LOG(LogForgottenThird, Warning, TEXT("Water: %s is missing (FTBuildLookMaterials -Underwater builds it); no underwater view."),
				FTScene::LookUnderwaterMaterial);
			return;
		}
		Underwater = UMaterialInstanceDynamic::Create(Parent, this);
		Volume = World->SpawnActor<APostProcessVolume>();
		if (Volume)
		{
			Volume->bUnbound = true;
			Volume->Priority = 100.f;
			Volume->BlendWeight = 1.f;
			Volume->bEnabled = false;
			Volume->Settings.WeightedBlendables.Array.Add(FWeightedBlendable(1.f, Underwater.Get()));
		}
		ApplyTune();
	}
	if (!Volume)
	{
		return;
	}
	if (bWet && Underwater)
	{
		// The water's own colour by its kind: a canal is green and soon closes in; open water is blue and seen far through.
		const ftcore::WaterKind Kind = Body >= 0 ? Water.body(static_cast<std::size_t>(Body)).kind : ftcore::WaterKind::Canal;
		const FWaterView& View = Kind == ftcore::WaterKind::Sea ? kSeaView : Kind == ftcore::WaterKind::Canal ? kCanalView : kLakeView;
		Underwater->SetScalarParameterValue(TEXT("WaterZ"), SurfaceCm);
		Underwater->SetScalarParameterValue(TEXT("BedZ"), Body >= 0 ? Water.body(static_cast<std::size_t>(Body)).bed * 100.f : SurfaceCm - 300.f);
		Underwater->SetVectorParameterValue(TEXT("Tint"), View.Tint);
		Underwater->SetVectorParameterValue(TEXT("DeepTint"), View.Deep);
		Underwater->SetVectorParameterValue(TEXT("Extinct"), View.Extinct);
		// The sea's fog takes no more lamp light than the day allows (none at night); never binds off the sea, with the
		// model off or with no gain. A world with no running clock reads full day.
		const UWorld* World = GetWorld();
		const UFTWorldClockSubsystem* Clock = World ? World->GetSubsystem<UFTWorldClockSubsystem>() : nullptr;
		const float Daylight = Clock && Clock->IsRunning() ? Clock->GetDaylight() : 1.f;
		const float Ceil = Water.lumCeiling(Body, Daylight, CVarWaterLumCeilGain.GetValueOnGameThread());
		Underwater->SetScalarParameterValue(TEXT("LumCeil"), Ceil);
		const bool bBinds = Ceil < ftcore::kWaterNoLumCeiling;
		if (!bLumCeilLogged || (LumCeilLogged < 0.f) != !bBinds || (bBinds && FMath::Abs(Ceil - LumCeilLogged) > 0.01f))
		{
			bLumCeilLogged = true;
			LumCeilLogged = bBinds ? Ceil : -1.f;
			UE_LOG(LogForgottenThird, Display, TEXT("Water: the sea fog's Lum ceiling is %s (daylight %.3f, gain %g)."),
				bBinds ? *FString::Printf(TEXT("%.4f"), Ceil) : TEXT("off"), Daylight, CVarWaterLumCeilGain.GetValueOnGameThread());
		}
	}
	if (static_cast<bool>(Volume->bEnabled) != bWet)
	{
		Volume->bEnabled = bWet;
	}
}

void UFTWaterSubsystem::PushSurface(float DeltaTime)
{
	Rings.advance(DeltaTime);
	UWorld* World = GetWorld();
	UMaterialParameterCollectionInstance* Params = World && SurfaceParams ? World->GetParameterCollectionInstance(SurfaceParams) : nullptr;
	if (!Params)
	{
		return;
	}
	// The canal's sky (ftcore::waterCanalSky): written when the tier or r.FT.Water.CanalSkyLow moves it, before
	// -WaterTune so a tune of CanalSky stands until they do.
	static const FName CanalSkyName(TEXT("CanalSky"));
	const ftcore::WaterReflectTier Tier = ReadReflectTier();
	const float CanalSky = ftcore::waterCanalSky(Tier, CVarWaterCanalSkyLow.GetValueOnGameThread());
	if (CanalSky != CanalSkyWritten)
	{
		CanalSkyWritten = CanalSky;
		const bool bSet = Params->SetScalarParameterValue(CanalSkyName, CanalSky);
		UE_LOG(LogForgottenThird, Display, TEXT("Water: the canal's sky at %.3f (%s)%s."), CanalSky,
			ftcore::waterSkyOnly(Tier) ? TEXT("a tier that reflects only the sky") : TEXT("reflections traced"),
			bSet ? TEXT("") : TEXT("; the water collection has no CanalSky (FTBuildLookMaterials -Water builds it)"));
	}
	// Rain on the water (ftcore::waterRainRings): the rain's intensity in steps while r.FT.Water.RainRings is 1 and the
	// view is above the water, else 0 (so the masters' rain block costs nothing under water); written when a step moves,
	// logged when it starts or stops.
	static const FName RainRingsName(TEXT("RainRings"));
	const UFTRainSubsystem* RainSys = World->GetSubsystem<UFTRainSubsystem>();
	const float RainRings = ftcore::waterRainRings(CVarWaterRainRings.GetValueOnGameThread() != 0, bUnder, RainSys ? RainSys->GetIntensity() : 0.f);
	if (RainRings != RainRingsWritten)
	{
		const bool bLog = RainRingsWritten < 0.f || (RainRings > 0.f) != (RainRingsWritten > 0.f);
		RainRingsWritten = RainRings;
		const bool bSet = Params->SetScalarParameterValue(RainRingsName, RainRings);
		if (bLog || !bSet)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("Water: rain rings at %.3f%s."), RainRings,
				bSet ? TEXT("") : TEXT("; the water collection has no RainRings (FTBuildLookMaterials -Water builds it)"));
		}
	}
	if (!bTuned)
	{
		bTuned = true;
		ApplyTune();
	}
	static const FName RingNames[ftcore::kWaterRippleCount] = {TEXT("Ring0"), TEXT("Ring1"), TEXT("Ring2"), TEXT("Ring3"), TEXT("Ring4"), TEXT("Ring5"),
		TEXT("Ring6"), TEXT("Ring7")};
	static const FName LeadName(TEXT("Lead"));
	static const FName WakeName(TEXT("Wake"));
	static const FName SunName(TEXT("Sun"));
	// The rings: place (cm), radius (cm), amplitude. Once more after the last one dies, to clear it.
	const bool bAny = Rings.live() > 0;
	if (bAny || bRingsShown)
	{
		for (std::size_t I = 0; I < ftcore::kWaterRippleCount; ++I)
		{
			const ftcore::WaterRing Ring = Rings.ring(I);
			Params->SetVectorParameterValue(RingNames[I], FLinearColor(Ring.p.x * 100.f, Ring.p.y * 100.f, Ring.radius * 100.f, Ring.amplitude));
		}
		bRingsShown = bAny;
	}
	Params->SetVectorParameterValue(LeadName, FLinearColor(static_cast<float>(LeadAt.X), static_cast<float>(LeadAt.Y), static_cast<float>(LeadAt.Z), 0.f));
	Params->SetVectorParameterValue(WakeName, FLinearColor(static_cast<float>(WakeWay.X), static_cast<float>(WakeWay.Y), WakeSpeed, WakeAmount));
	// The sun as the water bends it (Snell, 1.333): the way to it from under the surface, and how much of it there is.
	if (!Sun.IsValid() && (SunSought -= DeltaTime) <= 0.f)
	{
		SunSought = 2.f;
		for (TActorIterator<ADirectionalLight> It(World); It; ++It)
		{
			if (!It->ActorHasTag(UFTCharacterFillSubsystem::LightTag)) // the characters' fill is no sun
			{
				Sun = *It;
				break;
			}
		}
	}
	FLinearColor SunUnder(0.f, 0.f, 1.f, 0.f);
	if (const ADirectionalLight* Light = Sun.Get())
	{
		const FVector To = -Light->GetActorForwardVector();
		if (To.Z > 0.02)
		{
			const FVector2D Flat(To.X / 1.333, To.Y / 1.333);
			SunUnder = FLinearColor(static_cast<float>(Flat.X), static_cast<float>(Flat.Y), static_cast<float>(FMath::Sqrt(FMath::Max(1.0 - Flat.SizeSquared(), 0.01))),
				static_cast<float>(FMath::Clamp(To.Z * 5.0, 0.0, 1.0)));
		}
	}
	Params->SetVectorParameterValue(SunName, SunUnder);
}

void UFTWaterSubsystem::LeadWater(AActor& Lead, const ftcore::WaterState& State, const FVector& At, const FVector& Velocity, float Height,
	float DeltaSeconds)
{
	const bool bIn = State.mode != ftcore::WaterMode::Dry && State.immersion > 0.f;
	const ftcore::Vec2 P{static_cast<float>(At.X * 0.01), static_cast<float>(At.Y * 0.01)};
	const ftcore::Vec2 V{static_cast<float>(Velocity.X * 0.01), static_cast<float>(Velocity.Y * 0.01)};
	// The fall's speed is the fastest seen since the lead was last dry: by the tick the water is felt the bed may have stopped it.
	const float FallNow = FMath::Max(static_cast<float>(-Velocity.Z * 0.01), 0.f);
	const float Fall = FMath::Max(LeadFall, FallNow);
	const ftcore::WaterStirEvents Event = Stir.step(Rings, State, P, V, Fall, DeltaSeconds);
	LeadFall = bIn ? 0.f : FallNow;
	const ftcore::WaterKind BodyKind = State.body >= 0 ? Water.body(static_cast<std::size_t>(State.body)).kind : ftcore::WaterKind::Pool;
	Wet.step(bIn ? State.immersion : 0.f, Height * 0.01f, DeltaSeconds, 1.f, ftcore::waterSilt(BodyKind));
	const FName Kind(State.body >= 0 ? ANSI_TO_TCHAR(ftcore::waterKindName(BodyKind)) : TEXT("none"));
	if (Event.entered)
	{
		// The splash: bigger and faster for a harder fall.
		Splash(FVector(At.X, At.Y, State.surface * 100.0 + 2.0), Event.splash);
		UE_LOG(LogForgottenThird, Display, TEXT("Water: splash %.2f (fall %.1f m/s) into the %s at (%.0f, %.0f) cm."), Event.splash, Fall, *Kind.ToString(), At.X, At.Y);
		OnLeadSplash.Broadcast(Event.splash, Fall, Kind);
	}
	if (Event.left)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("Water: the lead is out, wet to %.2f m over its feet, silt %.2f; dry in about %.0f s."), Wet.line, Wet.silt,
			ftcore::kWaterDryTime);
		OnLeadWaterExit.Broadcast(Wet.line, LeadKind);
	}
	const uint8 Mode = static_cast<uint8>(State.mode);
	if (Event.moving != bLeadMoving || (Event.moving && Mode != LeadMode))
	{
		const FName ModeName(ANSI_TO_TCHAR(ftcore::waterModeName(State.mode)));
		UE_LOG(LogForgottenThird, Display, TEXT("Water: the lead %s in the water (%s, %.2f m/s)."), Event.moving ? TEXT("is moving") : TEXT("stopped"),
			*ModeName.ToString(), Event.speed);
		OnLeadWaterMove.Broadcast(Event.moving, Event.speed, ModeName);
	}
	bLeadMoving = Event.moving;
	LeadMode = Mode;
	LeadSpeed = Event.speed;
	if (bIn)
	{
		LeadKind = Kind;
	}
	// For the surfaces: where the lead stands in the water, and its wake (the way eased, so a turn bends the V over).
	LeadAt = FVector(At.X, At.Y, bIn ? kLeadWaterlineCm : 0.0);
	const float WakeWant = bIn ? FMath::Clamp((Event.speed - ftcore::kWaterWakeSpeed) / 0.7f, 0.f, 1.f) : 0.f;
	WakeAmount = FMath::FInterpTo(WakeAmount, WakeWant, DeltaSeconds, WakeWant > WakeAmount ? 4.f : 2.f);
	if (bIn && Event.speed > ftcore::kWaterWakeSpeed)
	{
		const FVector2D Way = FVector2D(V.x, V.y).GetSafeNormal();
		WakeWay = FMath::Lerp(WakeWay, Way, FMath::Clamp(6.f * DeltaSeconds, 0.f, 1.f)).GetSafeNormal();
		if (WakeWay.IsNearlyZero())
		{
			WakeWay = Way;
		}
		WakeSpeed = FMath::FInterpTo(WakeSpeed, Event.speed * 100.f, DeltaSeconds, 4.f);
	}
}