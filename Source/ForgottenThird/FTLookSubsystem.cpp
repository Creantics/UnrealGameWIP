#include "FTLookSubsystem.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FTGreyNightSubsystem.h"
#include "FTLookGrade.h"
#include "FTSceneLook.h"
#include "FTText.h"
#include "FTWorldClockSubsystem.h"
#include "ForgottenThird.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "SceneViewExtension.h"

#include "ftcore/DayShade.h"
#include "ftcore/LookTable.h"
#include "ftcore/StillCam.h"

#include <string>
#include <vector>

namespace
{
// How long to wait for the level's look actors before giving up (the arena spawns its own a moment after the world
// begins).
constexpr float kLookWaitSeconds = 10.f;

TAutoConsoleVariable<int32> CVarLook(TEXT("r.FT.Look"), 1,
	TEXT("The per-world photoreal look: 1 applies the world's look from Data/Look/looks.json when a map starts, 0 keeps the shared look (as -LookOff)."),
	ECVF_Default);

const ftcore::LookTable& LookTable()
{
	return FTLook::Table();
}
} // namespace

// Data/Look/looks.json, read once. Empty when it's missing or refused (the problems logged).
const ftcore::LookTable& FTLook::Table()
{
	static ftcore::LookTable Table;
	static bool bLoaded = false;
	if (bLoaded)
	{
		return Table;
	}
	bLoaded = true;
	const FString File = FPaths::ProjectDir() / TEXT("Data/Look/looks.json");
	if (!IFileManager::Get().FileExists(*File))
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Look: Data/Look/looks.json is missing; every world keeps the shared look."));
		return Table;
	}
	TArray<uint8> Bytes;
	std::string Error;
	std::vector<std::string> Warnings;
	if (!FFileHelper::LoadFileToArray(Bytes, *File) || !ftcore::importLookTable(FT::BytesAsText(Bytes), Table, &Error, &Warnings))
	{
		Table = ftcore::LookTable{};
		UE_LOG(LogForgottenThird, Error, TEXT("Data/Look/looks.json refused: %s"), *FT::ToFString(Error).TrimEnd());
		return Table;
	}
	for (const std::string& Warning : Warnings)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Data/Look/looks.json: %s"), *FT::ToFString(Warning));
	}
	return Table;
}

namespace
{
void SetRenderSettings(const std::vector<ftcore::LookTable::RenderSetting>& Settings, const TCHAR* From);

// The tier variables' values before the run's first tier, so a map off renderTiers.maps gets them back.
struct FTierBaseline
{
	FString Name;
	FString Value;
};
TArray<FTierBaseline> GTierBaseline;
bool GTierCaptured = false;
bool GTierSet = false;

void CaptureTierBaseline()
{
	const ftcore::LookTable& T = FTLook::Table();
	if (GTierCaptured || T.renderTiers.empty())
	{
		return;
	}
	GTierCaptured = true;
	for (const ftcore::LookTable::RenderSetting& Setting : T.renderTiers[0].settings)
	{
		const FString Name = FT::ToFString(Setting.name);
		if (const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(*Name))
		{
			GTierBaseline.Add({Name, Variable->GetString()});
		}
	}
}

// Back to the values before any tier (nothing when no tier was set this run).
void RestoreTierBaseline(const FString& Map)
{
	if (!GTierSet)
	{
		return;
	}
	GTierSet = false;
	for (const FTierBaseline& Base : GTierBaseline)
	{
		if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(*Base.Name))
		{
			const FString Before = Variable->GetString();
			Variable->Set(*Base.Value, ECVF_SetByGameSetting);
			UE_LOG(LogForgottenThird, Display, TEXT("Look: %s %s -> %s (map %s takes no tier)."), *Base.Name, *Before,
				*Variable->GetString(), *Map);
		}
	}
}
}

bool FTLook::ApplyRenderTier(const FString& Tier)
{
	const ftcore::LookTable::RenderTier* Found = Table().findTier(FT::ToUtf8(Tier));
	if (!Found)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Look: no render tier '%s' in Data/Look/looks.json."), *Tier);
		return false;
	}
	CaptureTierBaseline();
	SetRenderSettings(Found->settings, *FString::Printf(TEXT("tier %s"), *FT::ToFString(Found->name)));
	GTierSet = true;
	return true;
}

bool FTLook::ApplyRenderTierFor(const TCHAR* Use)
{
	FString Tier;
	if (!FParse::Value(FCommandLine::Get(), TEXT("LookTier="), Tier) || Tier.IsEmpty())
	{
		const ftcore::LookTable& T = Table();
		Tier = FT::ToFString(FCString::Stricmp(Use, TEXT("cutscene")) == 0 ? T.cutsceneTier : T.playTier);
	}
	if (Tier.IsEmpty())
	{
		return false; // looks.json has no tiers
	}
	UE_LOG(LogForgottenThird, Display, TEXT("Look: render tier %s for %s."), *Tier, Use);
	return ApplyRenderTier(Tier);
}

namespace
{

// Each console variable set at the game-setting priority, under the project's ini and the command line (-dpcvars=),
// which keep theirs.
void SetRenderSettings(const std::vector<ftcore::LookTable::RenderSetting>& Settings, const TCHAR* From)
{
	for (const ftcore::LookTable::RenderSetting& Setting : Settings)
	{
		const FString Name = FT::ToFString(Setting.name);
		IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(*Name);
		if (!Variable)
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("Look: no console variable %s; its render setting (%s) is skipped."), *Name, From);
			continue;
		}
		const FString Before = Variable->GetString();
		Variable->Set(*FString::SanitizeFloat(Setting.value), ECVF_SetByGameSetting);
		UE_LOG(LogForgottenThird, Display, TEXT("Look: %s %s -> %s (%s)."), *Name, *Before, *Variable->GetString(), From);
	}
}

// Data/Look/looks.json's render settings once per run; the play tier on a map renderTiers.maps names (or on any map
// with -LookTier=, a review's), and on every other map the values from before any tier, so an arena, cutscene or demo
// map renders as it did before the tiers.
void ApplyRenderSettings(const UWorld& World)
{
	static bool bApplied = false;
	if (!bApplied)
	{
		bApplied = true;
		SetRenderSettings(LookTable().render, TEXT("render"));
	}
	const FString Map = World.GetMapName();
	const FTCHARToUTF8 MapUtf8(*Map);
	FString Forced;
	const bool bForced = FParse::Value(FCommandLine::Get(), TEXT("LookTier="), Forced) && !Forced.IsEmpty();
	if (bForced || LookTable().tiersOnMap(std::string_view(MapUtf8.Get(), static_cast<size_t>(MapUtf8.Length()))))
	{
		FTLook::ApplyRenderTierFor(TEXT("play"));
	}
	else
	{
		RestoreTierBaseline(Map);
	}
}

// ft.LookTier <low|standard|high>: sets a render tier from looks.json.
void LookTierCommand(const TArray<FString>& Args)
{
	if (Args.Num() == 0 || !FTLook::ApplyRenderTier(Args[0]))
	{
		UE_LOG(LogForgottenThird, Display, TEXT("ft.LookTier <tier>: one of looks.json's renderTiers (play %s, cutscene %s)."),
			*FT::ToFString(LookTable().playTier), *FT::ToFString(LookTable().cutsceneTier));
	}
}

FAutoConsoleCommand GLookTierCommand(TEXT("ft.LookTier"),
	TEXT("Sets a render tier from Data/Look/looks.json's renderTiers: ft.LookTier low|standard|high."),
	FConsoleCommandWithArgsDelegate::CreateStatic(&LookTierCommand));

// ft.Look <world|off>: switches the look of the world the console is in.
void LookCommand(const TArray<FString>& Args, UWorld* World)
{
	UFTLookSubsystem* Look = World ? World->GetSubsystem<UFTLookSubsystem>() : nullptr;
	if (!Look)
	{
		return;
	}
	if (Args.Num() == 0)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("ft.Look: %s"), Look->GetWorldLook().IsEmpty() ? TEXT("off") : *Look->GetWorldLook());
		return;
	}
	if (!Look->SetWorldLook(Args[0]))
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("ft.Look: no world '%s' in Data/Look/looks.json (solhaven|lattice|unwritten|off)."), *Args[0]);
	}
}

FAutoConsoleCommandWithWorldAndArgs GLookCommand(TEXT("ft.Look"),
	TEXT("Sets the photoreal look: ft.Look solhaven|lattice|unwritten|off. With no argument, prints the one on."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&LookCommand));

}

bool UFTLookSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && (World->WorldType == EWorldType::Game || World->WorldType == EWorldType::PIE) && Super::ShouldCreateSubsystem(Outer);
}

void UFTLookSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	UWorld* World = GetWorld();
	FTDemoBootNoteWorld(World); // this world's boot row (-Look=), not the last one's (see ForgottenThird.h)
	Grade = FSceneViewExtensions::NewExtension<FFTLookGradeExtension>(World);
	if (!FParse::Param(FCommandLine::Get(), TEXT("LookOff")) && CVarLook.GetValueOnGameThread() != 0)
	{
		ApplyRenderSettings(*World);
	}

	// -Look=<world> picks it (the command line's, else the map's demo boot row's); otherwise the map's name does. -LookOff
	// (or r.FT.Look 0) keeps the shared look.
	FString Want;
	if (FParse::Param(FCommandLine::Get(), TEXT("LookOff")) || CVarLook.GetValueOnGameThread() == 0)
	{
		Want = TEXT("off");
	}
	else if (!FParse::Value(FTLookSwitches(), TEXT("Look="), Want))
	{
		const FTCHARToUTF8 Map(*World->GetMapName());
		const std::string_view Found = ftcore::lookWorldForMap(std::string_view(Map.Get(), static_cast<size_t>(Map.Length())));
		Want = Found.empty() ? TEXT("off") : FT::ToFString(std::string(Found));
	}
	// -Weather=dry: a rain look (its full overcast) gives way to its world's clear look.
	if (FTWeatherDry())
	{
		const std::string Asked = FT::ToUtf8(Want);
		const FString Dry = FT::ToFString(std::string(ftcore::dryLookFor(Asked)));
		if (Dry != Want)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("Look: -Weather=dry wears %s in place of %s."), *Dry, *Want);
			Want = Dry;
		}
	}
	if (!SetWorldLook(Want))
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Look: -Look=%s is not a world in Data/Look/looks.json; keeping the shared look."), *Want);
	}
}

void UFTLookSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	// The world sets up its parameter collections after its subsystems, swapping a fresh instance (at the collection's
	// defaults) for the one Initialize wrote into: write the look's parameters again now that the world's are final.
	bParametersPending = true;
	bWaiting = true;
	bBegun = true;
	Tick(0.f);
}

void UFTLookSubsystem::Deinitialize()
{
	// The registry holds extensions weakly: dropping ours unregisters it.
	Grade.Reset();
	Super::Deinitialize();
}

bool UFTLookSubsystem::SetWorldLook(const FString& World)
{
	ftcore::SceneLook Look;
	FString Id;
	if (!World.Equals(TEXT("off"), ESearchCase::IgnoreCase) && !World.Equals(TEXT("none"), ESearchCase::IgnoreCase) && !World.IsEmpty())
	{
		const FTCHARToUTF8 Utf8(*World);
		const ftcore::SceneLook* Found = LookTable().find(std::string_view(Utf8.Get(), static_cast<size_t>(Utf8.Length())));
		if (!Found)
		{
			return false;
		}
		Look = *Found;
		Id = World.ToLower();
	}
	// A grey map's night pieces go with the look they came with; the new look's are laid once it is written (Tick).
	if (UWorld* Here = GetWorld())
	{
		if (UFTGreyNightSubsystem* GreyNight = Here->GetSubsystem<UFTGreyNightSubsystem>())
		{
			GreyNight->Clear();
		}
	}
	bGreyNightPending = true;
	WorldId = Id;
	Row = Look;
	// The held wind and cover latch now when the clock's day amount is known, else on its first one (SetDayLook).
	bDayLatched = bDayKnown;
	bDayHeld = bDayKnown && DayAmount > 0.f;
	Wanted = (FTDayLook::Enabled() && !Id.IsEmpty()) ? ftcore::dayLookScene(Row, FTDayLook::Spec(), DayAmount, bDayHeld) : Row;
	PushGrade();
	bParametersPending = true;
	// The scene's actors may not be there yet; Tick keeps trying.
	bWaiting = true;
	Waited = 0.f;
	Tick(0.f);
	return true;
}

void UFTLookSubsystem::SetDayLook(float Amount)
{
	DayAmount = Amount;
	bDayKnown = true;
	if (!FTDayLook::Enabled() || WorldId.IsEmpty())
	{
		return;
	}
	if (!bDayLatched)
	{
		bDayLatched = true;
		bDayHeld = DayAmount > 0.f;
	}
	const ftcore::SceneLook Next = ftcore::dayLookScene(Row, FTDayLook::Spec(), DayAmount, bDayHeld);
	if (Next == Wanted)
	{
		return;
	}
	Wanted = Next;
	PushGrade();
	if (bWaiting)
	{
		// A switch is still settling: Tick writes the new blend with it.
		bParametersPending = true;
		return;
	}
	ParametersWritten = FTScene::ApplyLookParameters(GetWorld(), Wanted);
	const int32 Written = FTScene::ApplyLook(GetWorld(), Wanted, Applied);
	if (Written >= 0)
	{
		Applied = Wanted;
	}
	if (Written < 0 || ParametersWritten < 0)
	{
		// The scene lost its look volume or collection: Tick keeps trying, as after a switch.
		bParametersPending = ParametersWritten < 0;
		bWaiting = true;
		Waited = 0.f;
	}
}

namespace
{
// The look volume's auto exposure range as play sees it (the unbound volume at priority 0), after any still shade.
FString LookExposureReadBack(UWorld* World)
{
	if (World)
	{
		for (TActorIterator<APostProcessVolume> It(World); It; ++It)
		{
			if (It->bUnbound && It->Priority == 0.f)
			{
				const FPostProcessSettings& S = It->Settings;
				return FString::Printf(TEXT("exposure EV100 %.2f..%.2f (%s), read back from the look volume"), S.AutoExposureMinBrightness,
					S.AutoExposureMaxBrightness, S.AutoExposureMinBrightness == S.AutoExposureMaxBrightness ? TEXT("pinned") : TEXT("not pinned"));
			}
		}
	}
	return TEXT("exposure: no look volume to read back");
}

// The height fog's own inscattering colour, opacity cap and volumetric reach as play sees them (the first height fog, the
// one ApplyLook writes), after any still shade.
FString LookFogReadBack(UWorld* World)
{
	if (World)
	{
		for (TActorIterator<AExponentialHeightFog> It(World); It; ++It)
		{
			if (const UExponentialHeightFogComponent* Fog = It->GetComponent())
			{
				const FLinearColor& In = Fog->FogInscatteringLuminance;
				return FString::Printf(TEXT("height fog inscatter %.3f %.3f %.3f, max opacity %.2f, volumetric reach %.0f m, read back from the fog"),
					In.R, In.G, In.B, Fog->FogMaxOpacity, Fog->VolumetricFogDistance / 100.f);
			}
		}
	}
	return TEXT("height fog: none to read back");
}
} // namespace

void UFTLookSubsystem::Tick(float DeltaTime)
{
	if (!bWaiting)
	{
		return;
	}
	// The materials' parameters need only the world's collection instance, not the look actors.
	if (bParametersPending)
	{
		ParametersWritten = FTScene::ApplyLookParameters(GetWorld(), Wanted);
		bParametersPending = ParametersWritten < 0;
	}
	if (Wanted != Applied)
	{
		const int32 Written = FTScene::ApplyLook(GetWorld(), Wanted, Applied);
		if (Written >= 0)
		{
			Applied = Wanted;
			ApplyStillDayShade();
			UE_LOG(LogForgottenThird, Display, TEXT("Look: %s (%d settings written; grade %s; %s)."),
				WorldId.IsEmpty() ? TEXT("shared look") : *WorldId, Written, Grade.IsValid() && Grade->IsGrading() ? TEXT("on") : TEXT("off"),
				bParametersPending ? TEXT("material parameters waiting")
					: ParametersWritten == 0 ? TEXT("no material parameter collection built")
					: *FString::Printf(TEXT("%d material parameters written"), ParametersWritten));
			// A look with an hour reads its exposure range back here (a flat dome does on its dome line).
			if (Wanted.hasTimeOfDay())
			{
				UE_LOG(LogForgottenThird, Display, TEXT("Look: %s %s."), WorldId.IsEmpty() ? TEXT("shared look") : *WorldId,
					*LookExposureReadBack(GetWorld()));
			}
			// Every look reads its height fog back, so a fog value a look swaps in counts only when its own start logs it.
			UE_LOG(LogForgottenThird, Display, TEXT("Look: %s %s."), WorldId.IsEmpty() ? TEXT("shared look") : *WorldId,
				*LookFogReadBack(GetWorld()));
		}
	}
	if (Wanted == Applied && !bParametersPending)
	{
		bWaiting = false;
		ApplyGreyNight();
		ApplySkyDome();
		ApplyNightFill();
		return;
	}
	Waited += DeltaTime;
	if (Waited > kLookWaitSeconds)
	{
		bWaiting = false;
		if (Wanted != Applied)
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("Look: no level post-process volume after %.0f s; %s's light and camera finish not applied (the grade still is)."),
				kLookWaitSeconds, *WorldId);
		}
		if (bParametersPending)
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("Look: the world has no instance of %s after %.0f s; the look's material parameters stay at their defaults."),
				FTScene::LookCollection, kLookWaitSeconds);
		}
		bParametersPending = false;
		ApplyGreyNight();
		ApplySkyDome();
		ApplyNightFill();
	}
}

void UFTLookSubsystem::ApplyGreyNight()
{
	// Once the world has begun play (its boxes' components are registered), after the look's own values are written.
	UWorld* World = GetWorld();
	if (!bGreyNightPending || !bBegun || !World)
	{
		return;
	}
	bGreyNightPending = false;
	if (UFTGreyNightSubsystem* GreyNight = World->GetSubsystem<UFTGreyNightSubsystem>())
	{
		GreyNight->Apply(WorldId);
	}
}

void UFTLookSubsystem::ApplySkyDome()
{
	if (UWorld* World = GetWorld(); World && bBegun)
	{
		FTScene::SetSkyDome(World, Wanted, WorldId);
	}
}

void UFTLookSubsystem::ApplyNightFill()
{
	UWorld* World = GetWorld();
	if (!World || !bBegun)
	{
		return;
	}
	const FTCHARToUTF8 Map(*World->GetMapName());
	const std::string_view MapWorld = ftcore::lookWorldForMap(std::string_view(Map.Get(), static_cast<size_t>(Map.Length())));
	float Hour = -1.f;
	const bool bFixedHour = FParse::Value(FTLookSwitches(), TEXT("TimeOfDay="), Hour);
	const bool bApplies = ftcore::nightFillApplies(Wanted, MapWorld, bFixedHour);
	const float MoonLux = bApplies ? Wanted.moonLux : 0.f;
	const bool bFloor = bApplies && ftcore::nightFillFloor(Wanted);
	const bool bWantsFill = bApplies && ftcore::nightFillSet(Wanted);
	const FString Id = WorldId.IsEmpty() ? FString(TEXT("shared look")) : WorldId;

	// The moon: a directional light on a plain actor, not an ADirectionalLight, so no lookup of the sun that walks those
	// actors (the water's, the clock's, a still's day sun) takes it for one, and the wave's sun read-back wants the
	// atmosphere's sun. (-ExploreNight's review check walks every directional component and would dim it.) Out of the sky
	// (no disc, no part in the atmosphere), with its own shadows and colour. Put in the first time a look wants one; at 0
	// and hidden, never removed, once a later look drops it.
	UDirectionalLightComponent* MoonLight = Moon.Get();
	if (!MoonLight && MoonLux > 0.f)
	{
		FActorSpawnParameters Spawn;
		Spawn.ObjectFlags |= RF_Transient;
		Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		if (AActor* Actor = World->SpawnActor<AActor>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn))
		{
			MoonLight = NewObject<UDirectionalLightComponent>(Actor, TEXT("Moon"), RF_Transient);
			MoonLight->SetMobility(EComponentMobility::Movable);
			MoonLight->SetAtmosphereSunLight(false);
			MoonLight->SetCastShadows(true);
			MoonLight->SetUseTemperature(true);
			Actor->SetRootComponent(MoonLight);
			Actor->AddInstanceComponent(MoonLight);
			MoonLight->RegisterComponent();
			Actor->Tags.Add(MoonTag);
#if WITH_EDITOR
			Actor->SetActorLabel(MoonTag);
#endif
			Moon = MoonLight;
		}
	}
	if (MoonLight)
	{
		MoonLight->SetIntensity(MoonLux);
		MoonLight->SetTemperature(Wanted.moonKelvin);
		MoonLight->SetWorldRotation(FRotator(Wanted.moonPitchDeg, Wanted.moonYawDeg, 0.f));
		MoonLight->SetVisibility(MoonLux > 0.f);
	}

	// The sky floor: the engine draws the sky light's lower half in LowerHemisphereColor while bLowerHemisphereIsBlack is
	// set (its default). Written only when the look sets a floor, with what the sky light carried kept and given back once a
	// later look sets none; a look that never sets one leaves the sky light as it is.
	USkyLightComponent* Sky = nullptr;
	for (TActorIterator<ASkyLight> It(World); It && !Sky; ++It)
	{
		Sky = It->GetLightComponent();
	}
	if (Sky && bFloor)
	{
		if (FloorSky.Get() != Sky)
		{
			FloorSky = Sky;
			bFloorWasSolid = Sky->bLowerHemisphereIsBlack;
			FloorWas = Sky->LowerHemisphereColor;
		}
		if (!Sky->bLowerHemisphereIsBlack)
		{
			Sky->bLowerHemisphereIsBlack = true;
			Sky->MarkRenderStateDirty();
		}
		Sky->SetLowerHemisphereColor(FLinearColor(Wanted.skyFloorR, Wanted.skyFloorG, Wanted.skyFloorB));
	}
	else if (Sky && FloorSky.Get() == Sky)
	{
		Sky->SetLowerHemisphereColor(FloorWas);
		if (Sky->bLowerHemisphereIsBlack != bFloorWasSolid)
		{
			Sky->bLowerHemisphereIsBlack = bFloorWasSolid;
			Sky->MarkRenderStateDirty();
		}
		FloorSky.Reset();
	}

	// Read back from the scene, not from the look.
	const bool bMoonOn = MoonLight && MoonLight->IsVisible() && MoonLight->Intensity > 0.f;
	const bool bFloorOn = Sky && FloorSky.Get() == Sky && Sky->bLowerHemisphereIsBlack;
	if (bWantsFill)
	{
		const FRotator At = MoonLight ? MoonLight->GetComponentRotation() : FRotator::ZeroRotator;
		const FString MoonRead = bMoonOn
			? FString::Printf(TEXT("moon %.3f lux %.0f K at pitch %.1f yaw %.1f"), MoonLight->Intensity, MoonLight->Temperature, At.Pitch,
				FRotator::ClampAxis(At.Yaw))
			: FString(MoonLux > 0.f ? TEXT("moon NOT SPAWNED") : TEXT("moon none"));
		const FString FloorRead = bFloorOn
			? FString::Printf(TEXT("sky floor %.3f %.3f %.3f"), Sky->LowerHemisphereColor.R, Sky->LowerHemisphereColor.G,
				Sky->LowerHemisphereColor.B)
			: FString(bFloor ? TEXT("sky floor NOT SET (no sky light)") : TEXT("sky floor none"));
		if ((MoonLux > 0.f && !bMoonOn) || (bFloor && !bFloorOn))
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("Look: %s night fill: %s, %s (no clock in play)."), *Id, *MoonRead, *FloorRead);
		}
		else
		{
			UE_LOG(LogForgottenThird, Display, TEXT("Look: %s night fill: %s, %s (no clock in play)."), *Id, *MoonRead, *FloorRead);
		}
		return;
	}
	const TCHAR* Reason = bApplies ? TEXT("the look sets none")
		: ftcore::worldClockRunsInPlay(Wanted, MapWorld) ? TEXT("the clock runs in play") : TEXT("-TimeOfDay");
	if (MoonLight && (MoonLight->IsVisible() || MoonLight->Intensity > 0.f))
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Look: %s night fill: none (%s), but the moon is STILL LIT."), *Id, Reason);
	}
	else
	{
		UE_LOG(LogForgottenThird, Display, TEXT("Look: %s night fill: none (%s)."), *Id, Reason);
	}
}

void UFTLookSubsystem::ApplyStillDayShade()
{
	// A running clock writes the day's shadow floor itself; this is for a day world-eye still, which runs none.
	UWorld* World = GetWorld();
	const float Asked = WorldId.IsEmpty() ? -1.f : FTDayShade::StillAmount();
	// Only where play runs a world clock (a Solhaven map under a look with an hour): anywhere else play draws no day
	// shade, so the still shows what play draws.
	const FTCHARToUTF8 Map(World ? *World->GetMapName() : TEXT(""));
	const std::string_view MapWorld = ftcore::lookWorldForMap(std::string_view(Map.Get(), static_cast<size_t>(Map.Length())));
	const float Amount = ftcore::stillDayShadeAmount(Wanted, MapWorld, Asked);
	if (Asked >= 0.f && Amount < 0.f)
	{
		if (!Wanted.hasTimeOfDay())
		{
			UE_LOG(LogForgottenThird, Display, TEXT("Look: no day shade for the still (the %s look has no time of day)."), *WorldId);
		}
		else
		{
			UE_LOG(LogForgottenThird, Display, TEXT("Look: no day shade for the still (the %s world runs no clock in play)."),
				MapWorld.empty() ? TEXT("map's") : *FT::ToFString(std::string(MapWorld)));
		}
	}
	if (!World || Amount < 0.f)
	{
		return;
	}
	const ftcore::DayShadeFrame Shade = ftcore::dayShadeFrame(FTDayShade::Look(), FTDayShade::BaseFor(Wanted), Amount);
	// The look's own sky light (the one ApplyLook writes), scaled.
	for (TActorIterator<ASkyLight> It(World); It; ++It)
	{
		if (USkyLightComponent* SkyLight = It->GetLightComponent())
		{
			SkyLight->SetIntensity(Wanted.skyLight * Shade.skyScale);
			break;
		}
	}
	int32 Fogs = 0;
	for (TActorIterator<AExponentialHeightFog> It(World); It; ++It)
	{
		if (UExponentialHeightFogComponent* Fog = It->GetComponent())
		{
			FTDayShade::WriteFog(*Fog, Shade);
			++Fogs;
		}
	}
	const bool bPost = FTDayShade::WritePost(*World, Shade);
	UE_LOG(LogForgottenThird, Display, TEXT("Look: day shade %.2f for the still (sky light %.2f, shadow contrast %.2f, highlight contrast %.2f, diffuse boost %.2f, toe %.2f, exposure floor EV %.2f%s; fog cap %.2f and sky share %.2f %.2f %.2f on %d fogs)."),
		Amount, Wanted.skyLight * Shade.skyScale, Shade.shadowContrast, Shade.highlightContrast, Shade.diffuseBoost, Shade.filmToe,
		Shade.minEV100, bPost ? TEXT("") : TEXT("; no look volume"), Shade.fogMaxOpacity, Shade.fogSky[0], Shade.fogSky[1], Shade.fogSky[2], Fogs);
}

TStatId UFTLookSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UFTLookSubsystem, STATGROUP_Tickables);
}

void UFTLookSubsystem::SetFightAccent(float HueDegrees, float WidthDegrees, float Chroma)
{
	Accent.hueDeg = HueDegrees;
	Accent.widthDeg = WidthDegrees;
	Accent.chroma = Chroma;
	PushGrade();
}

void UFTLookSubsystem::ClearFightAccent()
{
	Accent = ftcore::FightAccent{};
	PushGrade();
}

void UFTLookSubsystem::PushGrade()
{
	if (!Grade.IsValid())
	{
		return;
	}
	const ftcore::GradeConstants Packed = ftcore::gradeConstants(Wanted, Accent);
	FFTLookGradeConstants Constants;
	for (int32 Index = 0; Index < 5; ++Index)
	{
		for (int32 Lane = 0; Lane < 4; ++Lane)
		{
			Constants.C[Index][Lane] = Packed.c[Index][Lane];
		}
	}
	Constants.bActive = !ftcore::gradeIsIdentity(Packed);
	Grade->SetConstants(Constants);
}
