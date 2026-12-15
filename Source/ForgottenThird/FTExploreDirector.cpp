#include "FTExploreDirector.h"

#include "AI/Navigation/NavQueryFilter.h"
#include "Camera/PlayerCameraManager.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/CapsuleComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "EngineUtils.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/HitResult.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/SpringArmComponent.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationData.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "TimerManager.h"

#include "ForgottenThird.h"
#include "FTArenaHost.h"
#include "FTCutsceneDirector.h"
#include "FTExploreCharacter.h"
#include "FTExploreSpot.h"
#include "FTFieldGuard.h"
#include "FTGameInstance.h"
#include "FTLocomotionAnimInstance.h"
#include "FTMapLinkSubsystem.h"
#include "FTPartyVan.h"
#include "FTPartyFollower.h"
#include "FTStepHost.h"
#include "FTStorySubsystem.h"
#include "FTStyleController.h"
#include "ftcore/ArenaRewards.h"
#include "ftcore/SceneStart.h"
#include "ftcore/LeadWet.h"
#include "FTText.h"

#include "ftcore/BattleDemo.h"
#include "ftcore/ExploreDemo.h"
#include "ftcore/FieldGoals.h"
#include "ftcore/PathFollow.h"
#include "ftcore/StoryDatabase.h"

#include <string>
#include <string_view>
#include <vector>

namespace
{
constexpr float kEncounterDelay = 1.2f;
// A field step at a scene's start: its one marker this far ahead of the start (metres).
constexpr float kStartGoalAhead = 3.f;
// The farthest the scene's next place may be from a field step's start to be its goal (row 2.13): an unattended walk
// of a few hundred metres would outrun the proof's caps, so a farther place is logged and the marker stays near.
constexpr float kNextPlaceReach = 120.f; // m
constexpr float kPieceSeatedGiveUp = 60.f; // s an unattended run waits, after a ride's end, for the lead to get out
// The autopilot gives up when it hasn't got 10 cm closer to its target for this long, or has walked slower than
// kPilotStallSpeed for this long. On a pinned world tour's full navmesh path, getting kPilotPathGain closer along the path
// that is left also counts as closer, so a lead walking a detour runs on, under kTourLegCapSeconds.
constexpr float kPilotStuckSeconds = 15.f;
constexpr float kPilotStallSpeed = 1.f; // m/s
constexpr float kPilotPathGain = 0.5f;  // m
// A pinned world tour gives a leg up after this long (s of game time) whatever its path, so a lead that keeps finding a
// shorter way along a path that circles is still caught. The longest leg of a clean tour took 167 s.
constexpr double kTourLegCapSeconds = 300.0;
// The pilot's last navmesh answer (PilotPathState), for the log.
const TCHAR* const kPilotPathStates[] = {TEXT("never asked"), TEXT("no path"), TEXT("a partial path"), TEXT("a full path")};
// Turning to face a spot (TickFace): how long (s) the movement before it may linger.
constexpr float kFaceGrace = 0.15f;
// -WorldAutoPlay: a district counts as reached this close to its plaza's centre (metres); the
// tour's pilot targets get ids from here up, apart from the demo spots' and the field goal's.
constexpr float kTourReach = 4.f;
constexpr int32 kTourTargetBase = 300;
// The unattended walk at a field patrol's guard (TickPatrol): its pilot target, apart from the field goal's and the tours'.
constexpr int32 kPatrolPilotTarget = 250;
// The tour's stop legs (TickTourStop): pilot targets from here up; the walk's path search budget (the engine's default
// is 2048; the map builder's reach check keeps 32768); how far round an edge stop's target the navmesh's nearest point
// is looked for (cm), and how close the walk comes to it (m) before the push.
// The budget is Detour's most: its node pool indexes nodes with a 16-bit dtNodeIndex whose all-ones value is
// DT_NULL_IDX (DetourNode.h), and dtNodePool::getNode casts the node count to it unchecked, so a pool of more than
// 65535 nodes wraps its indices on a long search instead of running out.
constexpr int32 kTourStopTargetBase = 500;
constexpr uint32 kTourSearchNodes = 65535;
const FVector kEdgeNavExtent(2000.0, 2000.0, 1000.0);
constexpr float kEdgeWalkReach = 1.f;
// After a set-down the lead settles at least this long and until it stands on the ground, at most the second (s of
// game time).
constexpr double kStopSettleSeconds = 1.0;
constexpr double kStopSettleMaxSeconds = 3.0;
// An edge stop's push and a push stop's (s of game time); a push stop holds when the lead comes no closer than
// kPushHeldMetres to its target. The push steers at the target until the lead is within kPushAimMetres of it, then
// holds that way.
constexpr double kEdgePushSeconds = 3.0;
constexpr double kPushSeconds = 8.0;
constexpr float kPushHeldMetres = 3.f;
constexpr float kPushAimMetres = 0.25f;
// An edge leg's judging (JudgeEdgeStop): the ground past a hidden wall is looked for this far past where the sweep met
// it, and along the probe at this step (cm); each down-trace runs from 2 m over the feet to 100 m under them. A fall
// of more than kStopFellCm on the push is noted.
constexpr double kEdgeWallPastCm = 150.0;
constexpr double kEdgeGroundStepCm = 50.0;
constexpr double kEdgeGroundAboveCm = 200.0;
constexpr double kEdgeGroundBelowCm = 10000.0;
constexpr double kStopFellCm = 50.0;
// A tour leg is wet when the lead's feet go this far under the sea's level (cm).
constexpr double kTourWetBand = 5.0;
// A still is looked for on disk this often, for this long (real seconds).
constexpr double kStillCheckSeconds = 0.25;
constexpr double kStillWaitSeconds = 5.0;
enum class ETourStopPhase : uint8 { Begin, Settle, Walk, Push, Still };
// An edge's letter to its tally (W, S, N, E), -1 for none.
int32 EdgeIndex(uint8 Letter)
{
	switch (Letter)
	{
	case 'W': return 0;
	case 'S': return 1;
	case 'N': return 2;
	case 'E': return 3;
	default: return -1;
	}
}
const TCHAR kEdgeLetters[4] = {TEXT('W'), TEXT('S'), TEXT('N'), TEXT('E')};
// Out of the square across each edge, in the engine frame (plan north is engine -Y).
constexpr double kEdgeOutX[4] = {-1.0, 0.0, 0.0, 1.0};
constexpr double kEdgeOutY[4] = {0.0, 1.0, -1.0, 0.0};
// The overworld's pilot targets (a hop's gates, the tour's gates) get ids from here up.
constexpr int32 kOverTargetBase = 400;
// A follower nearer the camera than this share of the lead's distance is hidden: it would loom over the lead.
constexpr double kFollowerCameraShare = 0.8;
// Each follower turns to face where the lead turned on the spot this long (s) after the one before it.
constexpr float kFollowerFaceDelay = 0.3f;

#if !UE_BUILD_SHIPPING
// ft.PartyWet (dev, never in a shipped build): "<follower>,<wetness>" forces one follower's weather value (its place among
// the followers from 0, or -1 every follower) for a wet-beside-dry still; empty or unreadable text is off
// (ftcore::leadwet::parsePartyWet). Read once when it changes, never per frame.
ftcore::leadwet::PartyWetForce GPartyWetForce;
void OnPartyWetChanged(IConsoleVariable* Var)
{
	const FString Text = Var ? Var->GetString() : FString();
	const FTCHARToUTF8 Utf8(*Text);
	GPartyWetForce = ftcore::leadwet::parsePartyWet(reinterpret_cast<const char*>(Utf8.Get()));
	UE_LOG(LogForgottenThird, Display, TEXT("ft.PartyWet \"%s\": %s."), *Text,
		GPartyWetForce.on ? *FString::Printf(TEXT("follower %d forced to %.2f"), GPartyWetForce.slot, GPartyWetForce.wetness) : TEXT("off"));
}
TAutoConsoleVariable<FString> CVarPartyWet(TEXT("ft.PartyWet"), TEXT(""),
	TEXT("Dev: \"<follower>,<wetness>\" forces a follower's wet switch (-1: every follower); empty is off."),
	FConsoleVariableDelegate::CreateStatic(&OnPartyWetChanged));
const ftcore::leadwet::PartyWetForce& ForcedPartyWet() { return GPartyWetForce; }
#else
const ftcore::leadwet::PartyWetForce& ForcedPartyWet()
{
	static constexpr ftcore::leadwet::PartyWetForce Off{};
	return Off;
}
#endif

const TCHAR* const kObjectiveNames[ftcore::demo::kObjCount] = {
	TEXT("Talk to Duy"),
	TEXT("Find the light shards"),
	TEXT("Open the old gate"),
	TEXT("Win the ambush"),
};

const TCHAR* KindPrompt(ftcore::InteractKind Kind)
{
	switch (Kind)
	{
	case ftcore::InteractKind::Talk:
		return TEXT("E  Talk to Duy");
	case ftcore::InteractKind::Pickup:
		return TEXT("E  Pick up the light shard");
	case ftcore::InteractKind::Gate:
		return TEXT("E  Open the gate");
	default:
		return TEXT("");
	}
}

// Stream 1 adds UFTGameInstance::IsAlphaFast(); until then read the flag here.
bool IsAlphaFast()
{
	static const bool bFast = FParse::Param(FCommandLine::Get(), TEXT("AlphaFast"));
	return bFast;
}

ftcore::Vec2 ToGround(const FVector& V)
{
	// Unreal centimetres to the demo's metres.
	return {static_cast<float>(V.X / 100.0), static_cast<float>(V.Y / 100.0)};
}

// An edge stop's walk aim (TickTourStop): the point (cm) nearest Target among the polys of one island (Islands, corners
// in engine metres) whose corners' box meets Target +- Extent (cm), as the navmesh's nearest-point query looks within
// that box, but on the one island; false for none there. A scan of every gathered poly, once per edge stop; it
// allocates nothing, and a poly whose box (with a metre's slack in z for the detail mesh) is no nearer than the best so
// far isn't asked.
bool NearestOnIsland(const FFTNavIslands& Islands, const ARecastNavMesh& Recast, uint32 Island, const FVector& Target, const FVector& Extent,
	FVector& Out)
{
	const FVector Lo = (Target - Extent) / 100.0;
	const FVector Hi = (Target + Extent) / 100.0;
	const FVector TargetM = Target / 100.0;
	const size_t Count = FMath::Min(Islands.Polys.size(), Islands.Set.islandOf.size());
	double Best = TNumericLimits<double>::Max(); // squared cm
	bool bFound = false;
	for (size_t i = 0; i < Count && i < static_cast<size_t>(Islands.Refs.Num()); ++i)
	{
		const ftcore::NavPolyRef& Ref = Islands.Polys[i];
		if (Islands.Set.islandOf[i] != Island || Ref.count == 0 || static_cast<size_t>(Ref.first) + Ref.count > Islands.Corners.size())
		{
			continue;
		}
		FBox Box(ForceInit);
		for (uint32 k = 0; k < Ref.count; ++k)
		{
			const ftcore::MassingVec& C = Islands.Corners[Ref.first + k];
			Box += FVector(C.x, C.y, C.z);
		}
		if (Box.Min.X > Hi.X || Box.Max.X < Lo.X || Box.Min.Y > Hi.Y || Box.Max.Y < Lo.Y || Box.Min.Z > Hi.Z || Box.Max.Z < Lo.Z)
		{
			continue;
		}
		if (Box.ExpandBy(FVector(0.0, 0.0, 1.0)).ComputeSquaredDistanceToPoint(TargetM) * 1e4 >= Best)
		{
			continue;
		}
		FVector On;
		if (!Recast.GetClosestPointOnPoly(Islands.Refs[static_cast<int32>(i)], Target, On))
		{
			continue;
		}
		const double D = FVector::DistSquared(On, Target);
		if (D < Best)
		{
			Best = D;
			Out = On;
			bFound = true;
		}
	}
	return bFound;
}

// After a teleport the camera boom would ease its lag in from where the pawn stood before, sweeping the
// view across the map, and a cutscene starting there would blend in from that sweep. Settle it on the new
// spot; the boom's lag tuning is untouched.
void SnapExploreBoomLag(const AActor& Pawn)
{
	if (USpringArmComponent* Boom = Pawn.FindComponentByClass<USpringArmComponent>())
	{
		const FVector ArmOrigin = Boom->GetComponentLocation() + Boom->TargetOffset;
		Boom->PreviousArmOrigin = ArmOrigin;
		Boom->PreviousDesiredLoc = ArmOrigin;
	}
}
}

AFTExploreDirector::AFTExploreDirector()
{
	PrimaryActorTick.bCanEverTick = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Exploration = ftcore::demo::makeExploration();
	Guards = ftcore::demo::makeGuards();
}

double AFTExploreDirector::Now() const
{
	return FPlatformTime::Seconds();
}

void AFTExploreDirector::BeginPlay()
{
	Super::BeginPlay();
	PilotPath.Reserve(64);
	bAutoPlay = bAutoPlay || FParse::Param(FCommandLine::Get(), TEXT("ExploreAutoPlay"));
	bQuitOnComplete = bQuitOnComplete || FParse::Param(FCommandLine::Get(), TEXT("ExploreQuitOnComplete"));

	Exploration = ftcore::demo::makeExploration();
	Guards = ftcore::demo::makeGuards();
	StartTime = Now();
	FindSpots();
	CacheText();
	RestoreFromCarry();
	BeginWorld();
	BeginOverworld();
	if (UWorld* HostWorld = GetWorld(); HostWorld && !Overworld && !bOverworld)
	{
		// The arena host before the walk: a patrol at the map's first field step fights through it (FindPatrol).
		FActorSpawnParameters HostSpawn;
		HostSpawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ArenaHost = HostWorld->SpawnActor<AFTArenaHost>(GetActorLocation(), FRotator::ZeroRotator, HostSpawn);
		if (ArenaHost)
		{
			ArenaHost->HostSteps(this);
		}
	}
	BeginStoryWalk();
	for (int32 I = 0; I < static_cast<int32>(Exploration.objectiveCount()); ++I)
	{
		UpdateObjectiveText(I);
	}
	if (bAutoPlay)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("ExploreDemo: autoplay on."));
	}
	UWorld* World = GetWorld();
	if (World && !Overworld && !bOverworld)
	{
		// The beat's next field step, its CG steps and its arena fights can play on this map (FTStepHost.h).
		if (UFTStepHostSubsystem* Hosts = World->GetSubsystem<UFTStepHostSubsystem>())
		{
			Hosts->Register(EFTStepHost::Field, FFTStartStepHere::CreateUObject(this, &AFTExploreDirector::StartStepHere));
		}
		FActorSpawnParameters Spawn;
		Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		CutsceneDirector = World->SpawnActor<AFTCutsceneDirector>(GetActorLocation(), FRotator::ZeroRotator, Spawn);
		if (CutsceneDirector)
		{
			CutsceneDirector->HostSteps(true, true);
		}
		const UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
		const FFTStoryCarry* Step = (GI && GI->StoryCarry.bValid && !GI->StoryCarry.bDone) ? &GI->StoryCarry : nullptr;
		const bool bArenaStep = Step && Step->Screen == ftcore::GameplayScreen::Battle && Step->Combat == ftcore::CombatKind::Arena;
		if (Step && (Step->Screen == ftcore::GameplayScreen::Cutscene || bArenaStep))
		{
			// Opened for a CG step or an arena fight (FTStepHost.h): the lead starts at the scene's district
			// spawn and the step's host begins once it stands there (Tick).
			bStepCarry = true;
			PendingHost = bArenaStep ? EFTStepHost::Arena : EFTStepHost::Cutscene;
			if (Layout)
			{
				PlaceInDistrict(GI->StoryCarry, bArenaStep ? TEXT("arena step") : TEXT("CG step"));
			}
		}
		else if (!Step && FParse::Param(FCommandLine::Get(), TEXT("ArenaHere")))
		{
			PendingHost = EFTStepHost::Arena;
		}
		else if (!Step && FParse::Param(FCommandLine::Get(), TEXT("OptionalFights")))
		{
			bOptionalRun = true;
			bOptionalMarkRun = FParse::Param(FCommandLine::Get(), TEXT("OptionalInPlay")); // each fight begun at its mark, as in play
			OptionalWait = 2.f; // the map settles before the first arena
		}
	}
	// Back from the last fight: everything may be done already.
	CheckComplete();
}

void AFTExploreDirector::EndPlay(const EEndPlayReason::Type Reason)
{
	if (UFTStepHostSubsystem* Hosts = GetWorld() ? GetWorld()->GetSubsystem<UFTStepHostSubsystem>() : nullptr)
	{
		Hosts->Unregister(EFTStepHost::Field, this);
	}
	if (ArenaHost)
	{
		ArenaHost->Destroy();
		ArenaHost = nullptr;
	}
	if (AFTExploreCharacter* Lead = StartFloorLead.Get())
	{
		Lead->OnCharacterMovementUpdated.RemoveDynamic(this, &AFTExploreDirector::OnStartSetDownMoved);
		Lead->SetStartCheckHold(false);
	}
	Super::EndPlay(Reason);
}

void AFTExploreDirector::OnStartSetDownMoved(float DeltaSeconds, FVector OldLocation, FVector OldVelocity)
{
	// Counted here, checked at the director's next tick (Tick), so the check sees the lead after one whole movement update.
	StartFloorWait.moved();
}

void AFTExploreDirector::FindSpots()
{
	if (!WorldId.IsEmpty() || bOverworld)
	{
		return; // a big world's map has no demo spots
	}
	const int32 Count = static_cast<int32>(Exploration.count());
	bool bHaveAll = Spots.Num() == Count;
	for (int32 I = 0; bHaveAll && I < Count; ++I)
	{
		bHaveAll = Spots[I] && Spots[I]->SpotId == I;
	}
	if (bHaveAll)
	{
		return;
	}
	Spots.Reset();
	Spots.SetNum(Count);
	for (TActorIterator<AFTExploreSpot> It(GetWorld()); It; ++It)
	{
		if (Spots.IsValidIndex(It->SpotId))
		{
			Spots[It->SpotId] = *It;
		}
	}
	for (int32 I = 0; I < Count; ++I)
	{
		if (!Spots[I])
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("ExploreDemo: no spot actor for spot %d."), I);
		}
	}
}

AFTExploreSpot* AFTExploreDirector::GetSpot(int32 Id) const
{
	return Spots.IsValidIndex(Id) ? Spots[Id].Get() : nullptr;
}

bool AFTExploreDirector::GetFocusLocation(FVector& Out) const
{
	const AFTExploreSpot* Spot = GetSpot(Focus);
	if (!Spot)
	{
		return false;
	}
	Out = Spot->GetActorLocation();
	return true;
}

void AFTExploreDirector::CacheText()
{
	const int32 Objectives = static_cast<int32>(Exploration.objectiveCount());
	ObjectiveText.SetNum(Objectives);
	const int32 Count = static_cast<int32>(Exploration.count());
	PromptText.SetNum(Count);
	LockedText.SetNum(Count);
	for (int32 Id = 0; Id < Count; ++Id)
	{
		const ftcore::Interactable& It = Exploration.item(Id);
		PromptText[Id] = KindPrompt(It.kind);
		// Locked: name the first objective it waits on.
		LockedText[Id].Reset();
		for (int32 O = 0; O < Objectives; ++O)
		{
			if ((It.needs >> O) & 1u)
			{
				LockedText[Id] = FString::Printf(TEXT("Locked: %s first"), kObjectiveNames[O]);
				break;
			}
		}
	}
}

void AFTExploreDirector::UpdateObjectiveText(int32 Objective)
{
	if (!ObjectiveText.IsValidIndex(Objective))
	{
		return;
	}
	const int32 Required = Exploration.required(Objective);
	if (Required > 1)
	{
		ObjectiveText[Objective] = FString::Printf(TEXT("%s  %d/%d"), kObjectiveNames[Objective], Exploration.progress(Objective), Required);
	}
	else
	{
		ObjectiveText[Objective] = kObjectiveNames[Objective];
	}
}

const FString& AFTExploreDirector::GetObjectiveText(int32 Objective) const
{
	static const FString Empty;
	return ObjectiveText.IsValidIndex(Objective) ? ObjectiveText[Objective] : Empty;
}

const FString& AFTExploreDirector::GetPrompt() const
{
	static const FString Empty;
	static const FString BackToStory(TEXT("E  Back to the story"));
	static const FString UseMarker(TEXT("E  Use the marker"));
	if (bStoryWalk)
	{
		if (bStoryReturning || !ftcore::demo::fieldStepUsable(bFieldReached, FieldElapsed))
		{
			return Empty;
		}
		return bFieldReached ? UseMarker : BackToStory;
	}
	if (Focus < 0 || !PromptText.IsValidIndex(Focus))
	{
		return Empty;
	}
	return Exploration.isAvailable(Focus) ? PromptText[Focus] : LockedText[Focus];
}

double AFTExploreDirector::GetNoticeAge() const
{
	return Notice.IsEmpty() ? 1e9 : Now() - NoticeTime;
}

double AFTExploreDirector::GetBannerAge() const
{
	return Banner.IsEmpty() ? 1e9 : Now() - BannerTime;
}

void AFTExploreDirector::SetNotice(const FString& Text)
{
	Notice = Text;
	NoticeTime = Now();
}

void AFTExploreDirector::SetBanner(const FString& Text)
{
	Banner = Text;
	BannerTime = Now();
}

AFTExploreCharacter* AFTExploreDirector::GetPlayerCharacter() const
{
	return Cast<AFTExploreCharacter>(UGameplayStatics::GetPlayerPawn(this, 0));
}

void AFTExploreDirector::RestoreFromCarry()
{
	UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
	if (!GI || !GI->ExploreCarry.bValid)
	{
		return;
	}
	FFTExploreCarry& Carry = GI->ExploreCarry;
	if (Carry.ReturnMap != UGameplayStatics::GetCurrentLevelName(this, true))
	{
		return;
	}
	Exploration.load(Carry.State);
	if (Carry.bWon && Carry.Encounter >= 0)
	{
		Exploration.clearEncounter(Carry.Encounter);
		SetBanner(TEXT("Ambush cleared"));
		UE_LOG(LogForgottenThird, Display, TEXT("ExploreDemo: back from the fight, ambush cleared."));
	}
	Guards.load(Carry.Guards);
	if (Carry.Guard >= 0)
	{
		if (Carry.bWon)
		{
			Guards.defeat(Carry.Guard);
			SetBanner(TEXT("Guard defeated"));
			UE_LOG(LogForgottenThird, Display, TEXT("ExploreDemo: back from the fight, guard %d defeated."), Carry.Guard);
		}
		else
		{
			Guards.reset(Carry.Guard);
		}
	}
	// Nobody pounces the moment the field opens again.
	Guards.holdOff(ftcore::demo::kGuardHoldOffSeconds);
	for (int32 Id = 0; Id < static_cast<int32>(Exploration.count()); ++Id)
	{
		if (Exploration.isUsed(Id))
		{
			if (AFTExploreSpot* Spot = GetSpot(Id))
			{
				Spot->MarkUsed(true);
			}
		}
	}
	StartTime = Now() - Carry.Seconds;
	bRestorePending = true;
	Carry.bValid = false;
	// The pawn may not exist yet; Tick moves it once it does.
	if (AFTExploreCharacter* Player = GetPlayerCharacter())
	{
		Player->SetActorLocationAndRotation(Carry.Location, Carry.Rotation, false, nullptr, ETeleportType::TeleportPhysics);
		SnapExploreBoomLag(*Player);
		bRestorePending = false;
	}
}

void AFTExploreDirector::BeginStoryWalk()
{
	const UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
	if (Overworld || !GI || !GI->StoryCarry.bValid || GI->StoryCarry.bDone || GI->StoryCarry.Screen != ftcore::GameplayScreen::Field)
	{
		return;
	}
	bStoryWalk = true;
	bAutoPlay = bAutoPlay || GI->StoryCarry.bAutoPlay;
	StoryWalkStart = Now();
	for (const TObjectPtr<AFTExploreSpot>& Spot : Spots)
	{
		if (Spot)
		{
			Spot->SetActorHiddenInGame(true);
			Spot->SetActorEnableCollision(false);
		}
	}
	FieldElapsed = 0.f;
	bFieldReached = false;
	StepLeadWalkedCm = 0.0;
	StepFollowMaxCm = 0.0;
	StepFollowFrames = 0;
	for (FFTStepFollowNote& Note : StepFollowNotes)
	{
		Note = FFTStepFollowNote();
	}
	bStepLeadSeen = false;
	bStepSwitchPressed = false;
	bGoalAtNextPlace = false;
	FieldGoalFloor.Reset();
	bGoalFellBack = false;
	const FFTStoryCarry& Carry = GI->StoryCarry;
	const FTCHARToUTF8 SceneUtf8(*Carry.Scene);
	const size_t GoalIndex = ftcore::demo::fieldGoalIndex(std::string_view(SceneUtf8.Get(), static_cast<size_t>(SceneUtf8.Length())), Carry.Beat, Carry.Step);
	FieldGoal = ftcore::demo::kFieldGoals[GoalIndex];
	bFieldHasVia = false;
	bFieldViaDone = false;
	bool bFromTable = false;
	FString GoalSource;
	{
		// Data/Field/goals.json: this step's own marker (and waypoint); the hashed default when the
		// file or the entry is missing.
		ftcore::FieldGoalTable Table;
		const FString File = FPaths::ProjectDir() / TEXT("Data/Field/goals.json");
		TArray<uint8> Bytes;
		if (IFileManager::Get().FileExists(*File) && FFileHelper::LoadFileToArray(Bytes, *File))
		{
			std::string Error;
			if (ftcore::importFieldGoalTable(FT::BytesAsText(Bytes), Table, &Error))
			{
				const ftcore::FieldGoalEntry* Entry = Table.findEntry(std::string_view(SceneUtf8.Get(), static_cast<size_t>(SceneUtf8.Length())),
					static_cast<uint32>(FMath::Max(Carry.Beat, 0)), static_cast<uint32>(FMath::Max(Carry.Step, 0)));
				if (Entry)
				{
					FieldGoal = Entry->goal;
					FieldVia = Entry->via;
					bFieldHasVia = Entry->hasVia;
					bFromTable = true;
				}
			}
			else
			{
				UE_LOG(LogForgottenThird, Warning, TEXT("ExploreDemo: Data/Field/goals.json refused; using the default markers: %s"), *FT::ToFString(Error).TrimEnd());
			}
		}
	}
	if (Layout)
	{
		// A big world: the goal and waypoint are in the district's frame; the player starts at its spawn.
		PlaceInDistrict(Carry, TEXT("field step"));
		const size_t D = static_cast<size_t>(WorldDistrict);
		FieldGoal = Layout->toWorld(D, FieldGoal);
		FieldVia = Layout->toWorld(D, FieldVia);
		if (Carry.bHasStart && Carry.World == WorldId)
		{
			// The beta's field step at a scene's start: one marker a few steps ahead of it, no waypoint (the generated
			// district's goals are not on a map built from the world's own plan).
			const float Yaw = FMath::DegreesToRadians(Carry.StartYaw);
			FieldGoal = ftcore::Vec2{static_cast<float>(Carry.StartAt.X / 100.0) + kStartGoalAhead * FMath::Cos(Yaw),
				static_cast<float>(Carry.StartAt.Y / 100.0) + kStartGoalAhead * FMath::Sin(Yaw)};
			bFieldHasVia = false;
			// Row 2.13: the where-next marker at the scene's next place on this map (the places table's next row after this
			// step), when it is within kNextPlaceReach of the start; else the marker stays a few steps ahead.
			FVector Next;
			UFTMapLinkSubsystem* Places = GetGameInstance() ? GetGameInstance()->GetSubsystem<UFTMapLinkSubsystem>() : nullptr;
			if (Places && Places->NextPlaceFor(Carry.Scene, Carry.Beat, Carry.Step, Next))
			{
				const double Away = FVector::Dist2D(Next, Carry.StartAt) / 100.0;
				if (Away <= kNextPlaceReach)
				{
					FieldGoalNear = FieldGoal; // the fallback if the walk can't reach the place
					bGoalAtNextPlace = true;
					FieldGoal = ftcore::Vec2{static_cast<float>(Next.X / 100.0), static_cast<float>(Next.Y / 100.0)};
					FieldGoalFloor = Next.Z; // row 2.13: on a hilly map the path must end on the place's own floor
					GoalSource = FString::Printf(TEXT("the scene's next place, %.0f m from the start"), Away);
				}
				else
				{
					GoalSource = FString::Printf(TEXT("%.0f m ahead: the scene's next place is %.0f m off, past the %.0f m reach"), kStartGoalAhead, Away, kNextPlaceReach);
				}
			}
			else
			{
				GoalSource = FString::Printf(TEXT("%.0f m ahead: no later place for the scene on this map"), kStartGoalAhead);
			}
		}
	}
	SpawnFieldGoal();
	FieldObjective = Carry.StepLabel.IsEmpty()
		? FString::Printf(TEXT("Reach the marker  %s"), *Carry.Kind)
		: FString::Printf(TEXT("Reach the marker  %s  %s"), *Carry.Kind, *Carry.StepLabel);
	SetBanner(TEXT("Reach the marker"));
	FindSetPiece(Carry);
	FindPatrol(Carry);
	if (bAutoPlay && IsAlphaFast())
	{
		UGameplayStatics::SetGlobalTimeDilation(this, 8.f);
	}
	UE_LOG(LogForgottenThird, Display, TEXT("ExploreDemo: field step for %s at %s beat %d step %d, marker %d%s."), *Carry.Kind, *Carry.Scene, Carry.Beat, Carry.Step, static_cast<int32>(GoalIndex), bFromTable ? TEXT(" (table)") : TEXT(""));
	if (!GoalSource.IsEmpty())
	{
		// A set piece runs its own course (TickSetPiece): its marker is not walked to.
		UE_LOG(LogForgottenThird, Display, TEXT("ExploreDemo: the goal at (%.1f, %.1f) m, %s%s."), FieldGoal.x, FieldGoal.y, *GoalSource,
			bPiece ? TEXT("; unused: the step is a set piece on its own course") : TEXT(""));
		bGoalAtNextPlace = bGoalAtNextPlace && !bPiece;
	}
	if (UFTMapLinkSubsystem* MapLinks = GetGameInstance() ? GetGameInstance()->GetSubsystem<UFTMapLinkSubsystem>() : nullptr)
	{
		MapLinks->FieldStepBegan(*this);
	}
}

void AFTExploreDirector::PlaceInDistrict(const FFTStoryCarry& Carry, const TCHAR* What)
{
	const int32 Count = static_cast<int32>(Layout->districtCount());
	const bool bPlaced = Carry.World == WorldId && Carry.District >= 0 && Carry.District < Count;
	WorldDistrict = bPlaced ? Carry.District : 0;
	if (!bPlaced)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("World %s: the %s's scene %s isn't placed here; using district 0."), *WorldId, What, *Carry.Scene);
	}
	QueueDistrictSpawn(WorldDistrict);
	if (Carry.bHasStart && Carry.World == WorldId)
	{
		// The scene's start (worlds.json `start`): the party stands there, on its floor, facing its way.
		WorldSpawn = Carry.StartAt;
		WorldSpawnRotation = FRotator(0.f, Carry.StartYaw, 0.f);
		bWorldSpawnOnFloor = true;
		bWorldSpawnFromStart = true;
		WorldSpawnScene = Carry.Scene;
		bWorldSpawnPending = true;
		UE_LOG(LogForgottenThird, Display, TEXT("World %s: the %s of %s starts at the scene's start, engine (%.0f, %.0f, %.0f) cm, yaw %.1f."), *WorldId,
			What, *Carry.Scene, Carry.StartAt.X, Carry.StartAt.Y, Carry.StartAt.Z, Carry.StartYaw);
	}
	// The maps are photoreal unless built with -Style=, so a carried style lands only on a style controller.
	int32 Styled = 0;
	if (!Carry.Style.IsEmpty())
	{
		for (TActorIterator<AFTStyleController> It(GetWorld()); It; ++It)
		{
			// Before its BeginPlay the controller applies StyleSpec itself; after it, switch now.
			It->StyleSpec = Carry.Style;
			if (It->HasActorBegunPlay())
			{
				It->SetStyleSpec(Carry.Style);
			}
			++Styled;
		}
	}
	UE_LOG(LogForgottenThird, Display, TEXT("World %s: %s in district %d (%s%s)."), *WorldId, What, WorldDistrict,
		Styled > 0 ? TEXT("style ") : TEXT("photoreal look"), Styled > 0 ? *Carry.Style : TEXT(""));
}

void AFTExploreDirector::SpawnFieldGoal()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	for (TActorIterator<AFTExploreSpot> It(World); It; ++It)
	{
		if (It->SpotId == ftcore::demo::kFieldGoalSpotId)
		{
			GoalSpot = *It;
		}
	}
	// On a big world the marker stands on its district's floor (the goals lie on the pad's flat).
	const FTransform At(FVector(FieldGoal.x * 100.0, FieldGoal.y * 100.0, DistrictFloors.IsValidIndex(WorldDistrict) ? DistrictFloors[WorldDistrict] : 0.0));
	if (GoalSpot)
	{
		GoalSpot->SetActorTransform(At);
	}
	else
	{
		GoalSpot = World->SpawnActorDeferred<AFTExploreSpot>(AFTExploreSpot::StaticClass(), At, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (GoalSpot)
		{
			GoalSpot->SpotId = ftcore::demo::kFieldGoalSpotId;
			GoalSpot->FinishSpawning(At);
		}
	}
	if (GoalSpot)
	{
		GoalSpot->SetActorHiddenInGame(false);
	}
}

void AFTExploreDirector::TickFollowers(AFTExploreCharacter& Player, float DeltaSeconds)
{
	const ftcore::FollowerMode Mode = ftcore::followerMode(Player.IsRiding(), bPartyHeld);
	if (Mode == ftcore::FollowerMode::Riding)
	{
		// In a vehicle: hidden and not walked. The ride counts any follower left showing (the frame before this one was
		// drawn with it), then hides it; they are spawned or set down again when the lead gets out.
		int32 Shown = 0;
		for (AFTPartyFollower* Follower : Followers)
		{
			if (Follower && !Follower->IsHidden())
			{
				++Shown;
				Follower->SetActorHiddenInGame(true);
			}
		}
		Ride.frame(Shown);
	}
	else if (!bFollowersSpawned)
	{
		SpawnFollowers(Player);
		if (bPartyHeld)
		{
			for (AFTPartyFollower* Follower : Followers)
			{
				if (Follower)
				{
					Follower->SetHeld(true);
					Follower->SetActorHiddenInGame(Player.IsPartyHidden() || Player.IsRiding());
				}
			}
		}
	}
	else if (ftcore::followersWalked(Mode))
	{
		PlaceFollowers(Player, DeltaSeconds);
	}
	// The wet switch on every follower (the Third among them), held or not: its own water soak under the lead's weather
	// value, or the one ft.PartyWet forces on it.
	const float LeadWeather = Player.GetLeadWeather();
	for (int32 I = 0; I < Followers.Num(); ++I)
	{
		if (AFTPartyFollower* Follower = Followers[I])
		{
			// ft.PartyWet names a follower by its place in the walk, which a failed spawn leaves out of step with I.
			Follower->StepWet(Roster.weatherOf(I, LeadWeather, ForcedPartyWet()), DeltaSeconds);
		}
	}
}

void AFTExploreDirector::SpawnFollowers(AFTExploreCharacter& Player)
{
	bFollowersSpawned = true;
	UWorld* World = GetWorld();
	const TArray<FFTLeadLook>& Party = Player.PartyLooks;
	// Never out of range today (the lead is always a PartyLooks index); one that is comes into the party, said.
	const ftcore::leadwet::PartyLead InParty = ftcore::leadwet::leadInParty(Player.GetLeadIndex(), Party.Num());
	if (InParty.wrapped)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("ExploreDemo: lead index %d is outside the party of %d; followers walk behind %d."),
			Player.GetLeadIndex(), Party.Num(), InParty.lead);
	}
	const int32 Lead = InParty.lead;
	const size_t Members = Party.IsEmpty() ? ftcore::demo::kPartyNames.size() : static_cast<size_t>(Party.Num());
	const size_t Count = FMath::Min(Members - 1u, ftcore::PartyTrail::kMaxFollowers);
	const FVector2D Facing = Player.GetFacing2D();
	Trail.reset(ToGround(Player.GetActorLocation()), {static_cast<float>(Facing.X), static_cast<float>(Facing.Y)},
		static_cast<float>(Count) * ftcore::PartyTrail::kFollowerSpacing);
	Followers.Reserve(static_cast<int32>(Count));
	Roster.clear();
	static_assert(ftcore::PartyTrail::kMaxFollowers <= static_cast<size_t>(ftcore::leadwet::kPartyWetMembers),
		"the roster holds every follower");
	const double Now = World ? World->GetTimeSeconds() : 0.0;
	TurnCursors.Init(0u, static_cast<int32>(Count));
	JumpCursors.Init(0u, static_cast<int32>(Count));
	// Each a step further back than the one before, on alternate sides of the lead's path.
	Slots.SetNum(static_cast<int32>(Count));
	for (int32 I = 0; I < Slots.Num(); ++I)
	{
		ftcore::PartySlotTuning& Tune = Slots[I].tuning();
		Tune.spacing *= static_cast<float>(I + 1);
		Tune.side *= (I % 2 == 0) ? 1.f : -1.f;
		Slots[I].reset(Trail);
	}
	for (size_t I = 0; World && I < Count; ++I)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AFTPartyFollower* Follower = World->SpawnActor<AFTPartyFollower>(AFTPartyFollower::StaticClass(), Player.GetActorTransform(), Params);
		if (!Follower)
		{
			continue;
		}
		// The members after the lead, in order; the roster keeps its walk place beside it.
		const int32 Member = Roster.add(static_cast<int>(I), Lead, static_cast<int>(Members));
		FFTLeadLook Default;
		const FFTLeadLook* Look = &Default;
		if (Party.IsEmpty())
		{
			Default.Name = UTF8_TO_TCHAR(ftcore::demo::kPartyNames[I + 1u]);
		}
		else
		{
			Look = Party.IsValidIndex(Member) ? &Party[Member] : &Default;
		}
		if (Follower->Setup(*Look, &Player))
		{
			Follower->SetActorHiddenInGame(Player.IsPartyHidden() || Player.IsRiding());
		}
		else
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("ExploreDemo: no mesh for follower %s."), *Look->Name);
		}
		// On a map with a sea it keeps out of it: no follower stands on or over the water (AFTPartyFollower::Place).
		// Nor in a canal: with water bodies and no sea, the sea level is one nothing lies under.
		if (bHasSeaLevel || WaterBodies.Num() > 0)
		{
			Follower->SetSea(bHasSeaLevel ? SeaLevel : -1.0e7f);
		}
		// Its own soak, from before the switch or respawn, dried for the time it was away; a member with none stored (the
		// first spawn) starts dry and eases, no skin snap.
		if (PartyWetness.stored(Member))
		{
			Follower->SetWetness(PartyWetness.of(Member, Now));
		}
		Followers.Add(Follower);
	}
#if !UE_BUILD_SHIPPING
	// ft.PartyWet as it stands now: a value given before the switch was registered (an ini, the command line) fires no
	// change callback.
	OnPartyWetChanged(CVarPartyWet.AsVariable());
#endif
	// A start in the water: the lead's water plan takes the new set before its first placement (at the surface slots).
	Player.OnFollowersSpawned();
	PlaceFollowers(Player, 0.f);
	// -LocoWatchFollower: the camera follows the first follower instead, for locomotion captures.
	if (FParse::Param(FCommandLine::Get(), TEXT("LocoWatchFollower")) && !Followers.IsEmpty() && Followers[0])
	{
		bWatchFollower = true;
		Player.WatchFrom(Followers[0]->GetRootComponent());
	}
	bLogGap = FParse::Param(FCommandLine::Get(), TEXT("LocoLog"));
	UE_LOG(LogForgottenThird, Display, TEXT("ExploreDemo: %d following the lead%s."), Followers.Num(),
		Player.IsPartyHidden() ? TEXT(" (hidden)") : TEXT(""));
}

void AFTExploreDirector::ClearFollowers()
{
	const UWorld* World = GetWorld();
	const double Now = World ? World->GetTimeSeconds() : 0.0;
	for (int32 I = 0; I < Followers.Num(); ++I)
	{
		if (AFTPartyFollower* Follower = Followers[I])
		{
			// Its soak stays with the member: the next spawn (behind this lead or a new one) gives it back.
			StoreSoak(Roster.memberOf(I), Follower->GetWetness(), Now);
			Follower->Destroy();
		}
	}
	Followers.Reset();
	Roster.clear();
	bFollowersSpawned = false;
}

void AFTExploreDirector::RespawnFollowers(AFTExploreCharacter& Player)
{
	if (!bFollowersSpawned)
	{
		return;
	}
	ClearFollowers();
	TickFollowers(Player, 0.f); // spawns them, and holds them if the party is held
}

void AFTExploreDirector::OnLeadBoarded()
{
	Ride.begin();
	UE_LOG(LogForgottenThird, Display, TEXT("Ride %d: the lead is aboard; %d followers hidden and not walked until it gets out."), Ride.tally().rides,
		Followers.Num());
}

void AFTExploreDirector::OnLeadLeftRide(AFTExploreCharacter& Player)
{
	const ftcore::RideTally T = Ride.end();
	const FVector At = Player.GetActorLocation();
	UE_LOG(LogForgottenThird, Display, TEXT("Ride %d: the lead got out after %d frames aboard, %d follower frames shown; the party is set down at its slots beside it at (%.2f, %.2f) m."),
		T.rides, T.frames, T.shownFrames, At.X / 100.0, At.Y / 100.0);
	if (T.shownFrames > 0)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("Ride %d: FAULT: %d follower frames were shown while the lead rode."), T.rides, T.shownFrames);
	}
	// The scene start's own set-down: spawned at the lead, each slot taken from a fresh trail behind its facing, and
	// placed once (the slot's solid test and floor trace). Not spawned yet: the next tick spawns them the same way.
	RespawnFollowers(Player);
}

void AFTExploreDirector::OnLeadChanged(const FString& Lead, int32 OldLead, int32 NewLead)
{
	// The soak is the member's: the old lead's is stored before the followers' (ClearFollowers), then the new lead takes
	// its own back from when it last walked behind.
	UWorld* World = GetWorld();
	UFTWaterSubsystem* Water = World ? World->GetSubsystem<UFTWaterSubsystem>() : nullptr;
	const double Now = World ? World->GetTimeSeconds() : 0.0;
	const ftcore::WaterWetness Left = Water ? Water->LeadWetness() : ftcore::WaterWetness{};
	// Without a water subsystem the lead's soak is unknown: a dry one is not stored over what the old lead had.
	if (Water)
	{
		StoreSoak(OldLead, Left, Now);
	}
	// The tick that places them spawns them again behind the new lead.
	ClearFollowers();
	const ftcore::WaterWetness Took = PartyWetness.of(NewLead, Now);
	if (Water)
	{
		Water->SetLeadWetness(Took);
	}
	UE_LOG(LogForgottenThird, Display,
		TEXT("Wet switch: lead %d left at wetness %.2f (line %.2f m, silt %.2f) for the followers; lead %d took its own, %.2f (line %.2f m, silt %.2f)."),
		OldLead, Left.wetness, Left.line, Left.silt, NewLead, Took.wetness, Took.line, Took.silt);
	SetNotice(FString::Printf(TEXT("Lead: %s"), *Lead));
	UE_LOG(LogForgottenThird, Display, TEXT("ExploreDemo: lead is %s."), *Lead);
}

void AFTExploreDirector::StoreSoak(int32 Member, const ftcore::WaterWetness& Soak, double Now)
{
	// A member past kPartyWetMembers (no party is that large) would come back dry: said, not hidden.
	if (!PartyWetness.store(Member, Soak, Now) && Member >= 0)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Wet switch: member %d is past the %d kept; it comes back dry."), Member,
			ftcore::leadwet::kPartyWetMembers);
	}
}

FVector AFTExploreDirector::PlanToWorldCm(double X, double Y, double ZM) const
{
	const bool bPlan = PlanSide > 0.f;
	return FVector((bPlan ? X - PlanSide * 0.5 : X) * 100.0, (bPlan ? PlanSide * 0.5 - Y : Y) * 100.0, ZM * 100.0);
}

void AFTExploreDirector::SetPartyHidden(bool bHide)
{
	for (AFTPartyFollower* Follower : Followers)
	{
		if (Follower)
		{
			Follower->SetActorHiddenInGame(bHide);
		}
	}
	SetNotice(bHide ? TEXT("Party hidden") : TEXT("Party shown"));
	UE_LOG(LogForgottenThird, Display, TEXT("ExploreDemo: party %s."), bHide ? TEXT("hidden") : TEXT("shown"));
}

void AFTExploreDirector::SetPartyHeld(bool bHold)
{
	if (bHold == bPartyHeld)
	{
		return;
	}
	bPartyHeld = bHold;
	const AFTExploreCharacter* Player = GetPlayerCharacter();
	for (AFTPartyFollower* Follower : Followers)
	{
		if (Follower)
		{
			Follower->SetHeld(bHold);
			if (bHold)
			{
				Follower->SetActorHiddenInGame(Player && (Player->IsPartyHidden() || Player->IsRiding()));
			}
		}
	}
	UE_LOG(LogForgottenThird, Display, TEXT("ExploreDemo: party %s."), bHold ? TEXT("held") : TEXT("let go"));
	if (bHold)
	{
		LeadFacedAgo = -1.f;
		return;
	}
	if (!Player || !bFollowersSpawned)
	{
		return;
	}
	// The trail starts over behind the lead as it stands, long enough to reach the farthest follower (as far as it
	// keeps), and each slot takes it up at the point nearest where its follower stands.
	const ftcore::Vec2 LeadAt = ToGround(Player->GetActorLocation());
	float Seed = static_cast<float>(Slots.Num()) * ftcore::PartyTrail::kFollowerSpacing;
	for (const AFTPartyFollower* Follower : Followers)
	{
		if (Follower)
		{
			const ftcore::Vec2 At = ToGround(Follower->GetActorLocation());
			Seed = FMath::Max(Seed, FMath::Sqrt(FMath::Square(At.x - LeadAt.x) + FMath::Square(At.y - LeadAt.y)) + 1.f);
		}
	}
	Seed = FMath::Min(Seed, static_cast<float>(ftcore::PartyTrail::kCapacity - 1u) * ftcore::PartyTrail::kSampleSpacing);
	const FVector2D Facing = Player->GetFacing2D();
	Trail.reset(LeadAt, {static_cast<float>(Facing.X), static_cast<float>(Facing.Y)}, Seed);
	for (int32 I = 0; I < Slots.Num(); ++I)
	{
		const AFTPartyFollower* Follower = Followers.IsValidIndex(I) ? Followers[I].Get() : nullptr;
		if (Follower)
		{
			Slots[I].resetAt(Trail, ToGround(Follower->GetActorLocation()));
		}
		else
		{
			Slots[I].reset(Trail);
		}
	}
}

const AFTCutsceneDirector* AFTExploreDirector::GetCutsceneDirector() const
{
	return CutsceneDirector;
}

bool AFTExploreDirector::GetDistrictSpawn(int32 District, FVector2D& Spot, float& Yaw) const
{
	if (!Layout || District < 0 || District >= static_cast<int32>(Layout->districtCount()))
	{
		return false;
	}
	const size_t D = static_cast<size_t>(District);
	const ftcore::Vec2 Origin = Layout->district(D).origin;
	Spot = FVector2D(Origin.x * 100.0, Origin.y * 100.0);
	Yaw = FMath::RadiansToDegrees(Layout->spawnYaw(D));
	return true;
}

bool AFTExploreDirector::QueueDistrictSpawn(int32 District)
{
	FVector2D Spot;
	float Yaw = 0.f;
	if (!GetDistrictSpawn(District, Spot, Yaw))
	{
		return false;
	}
	// The spawn is the district's origin: on a map that places its own districts, on the floor the builder found
	// there; on a generated world, on its pad's flat (the district's floor).
	double Floor = 0.0;
	bWorldSpawnOnFloor = true;
	bWorldSpawnFromStart = false;
	if (bDistrictsPinned && DistrictSpawns.IsValidIndex(District))
	{
		Floor = DistrictSpawns[District].Z;
	}
	else if (DistrictFloors.IsValidIndex(District))
	{
		Floor = DistrictFloors[District];
	}
	else
	{
		bWorldSpawnOnFloor = false;
	}
	WorldSpawn = FVector(Spot.X, Spot.Y, Floor);
	WorldSpawnRotation = FRotator(0.f, Yaw, 0.f);
	bWorldSpawnPending = true;
	return true;
}

void AFTExploreDirector::PlaceFollowers(AFTExploreCharacter& Player, float DeltaSeconds)
{
	const float LeadSpeed = static_cast<float>(Player.GetVelocity().Size2D()) / 100.f;
	Trail.push(ToGround(Player.GetActorLocation()), LeadSpeed);
	// The lead's running turns and turning starts go on the trail, for each follower to play where the lead did.
	if (const UFTLocomotionAnimInstance* LeadAnim = Player.GetMesh() ? Cast<UFTLocomotionAnimInstance>(Player.GetMesh()->GetAnimInstance()) : nullptr)
	{
		const ftcore::Locomotion& Lead = LeadAnim->GetLocomotion();
		if (Lead.turnsBegun() != LeadTurns)
		{
			LeadTurns = Lead.turnsBegun();
			if (Lead.turning() && !ftcore::isLocoStandTurn(Lead.turnClip()))
			{
				Trail.markTurn(Lead.turnAngle());
			}
			else if (Lead.turning())
			{
				LeadFacedYaw = static_cast<float>(Player.GetActorRotation().Yaw) + Lead.turnAngle();
				LeadFacedAgo = 0.f;
			}
		}
	}
	// The lead's jumps (off the ground going up, not a step off a ledge) go on the trail too.
	const UCharacterMovementComponent* LeadMove = Player.GetCharacterMovement();
	const bool bInAir = LeadMove && LeadMove->IsFalling();
	if (bInAir && !bLeadInAir && Player.GetVelocity().Z > 0.0)
	{
		Trail.markJump();
	}
	bLeadInAir = bInAir;
	if (LeadFacedAgo >= 0.f)
	{
		LeadFacedAgo += DeltaSeconds;
	}
	// Braking to a stand, how far the lead has left (m), for the followers to plan their own stops by.
	float LeadWant = -1.f, LeadStop = -1.f;
	if (LeadMove)
	{
		UFTLocomotionAnimInstance::MovementIntent(*LeadMove, LeadWant, LeadStop);
	}
	LeadStop = LeadWant == 0.f && LeadStop >= 0.f ? LeadStop * 0.01f : -1.f;
	const float FeetZ = static_cast<float>(Player.GetActorLocation().Z - Player.GetSimpleCollisionHalfHeight());
	const APlayerCameraManager* Camera = UGameplayStatics::GetPlayerCameraManager(this, 0);
	for (int32 I = 0; I < Followers.Num(); ++I)
	{
		if (AFTPartyFollower* Follower = Followers[I]; Follower && Slots.IsValidIndex(I))
		{
			// Its slot moves on its own along the trail: it sets off and stops after the lead, and starts and
			// stops its own legs by where its slot is heading.
			ftcore::PartySlot& Slot = Slots[I];
			Slot.step(Trail, LeadSpeed, DeltaSeconds, LeadStop);
			const float Arc = Slot.arc();
			const float StopDistance = Slot.stopDistance();
			if (TurnCursors.IsValidIndex(I))
			{
				if (const float Delta = Trail.turnsReached(Arc, TurnCursors[I]); Delta != 0.f)
				{
					Follower->ReplayTurn(Delta);
				}
			}
			if (JumpCursors.IsValidIndex(I) && LeadMove && Trail.jumpsReached(Arc, JumpCursors[I]) > 0)
			{
				Follower->ReplayJump(LeadMove->JumpZVelocity, static_cast<float>(-LeadMove->GetGravityZ()));
			}
			// When the lead turns on the spot to face something, each follower looks the same way a beat later.
			const float FaceAfter = kFollowerFaceDelay * static_cast<float>(I + 1);
			if (LeadFacedAgo >= FaceAfter && LeadFacedAgo - DeltaSeconds < FaceAfter)
			{
				Follower->FaceTo(LeadFacedYaw);
			}
			const ftcore::Vec2 At = Slot.position();
			// Where the lead walked at its place on the trail: a slot out over the water is held short of the sea on the
			// way out from there.
			const ftcore::Vec2 Path = Trail.pointBehind(Arc);
			const FVector2D PathCm(Path.x * 100.0, Path.y * 100.0);
			Follower->Place(FVector2D(At.x * 100.0, At.y * 100.0), FeetZ, DeltaSeconds, Slot.wantSpeed() * 100.f,
				StopDistance < 0.f ? -1.f : StopDistance * 100.f, &PathCm);
			const bool bInLens = Camera && !(bWatchFollower && I == 0)
				&& FVector::Dist2D(Camera->GetCameraLocation(), Follower->GetActorLocation())
					< kFollowerCameraShare * FVector::Dist2D(Camera->GetCameraLocation(), Player.GetActorLocation());
			// Hidden too while the party is (P or LB), walking the trail all the same.
			Follower->SetActorHiddenInGame(ftcore::followerHidden(ftcore::followerMode(Player.IsRiding(), false), Player.IsPartyHidden(), bInLens));
			if (bLogGap && I == 0 && DeltaSeconds > 0.f)
			{
				NearestGap = FMath::Min(NearestGap, static_cast<float>(FVector::Dist2D(Player.GetActorLocation(), Follower->GetActorLocation())));
				if ((GapLogTimer -= DeltaSeconds) <= 0.f)
				{
					UE_LOG(LogForgottenThird, Display, TEXT("Party: follower 0 came within %.0f cm of the lead (slot %.0f cm behind on the trail)."),
						NearestGap, Arc * 100.f);
					GapLogTimer = 1.f;
					NearestGap = TNumericLimits<float>::Max();
				}
			}
		}
	}
}

void AFTExploreDirector::SpawnGuards(AFTExploreCharacter& Player)
{
	bGuardsSpawned = true;
	UWorld* World = GetWorld();
	const int32 Count = static_cast<int32>(Guards.count());
	GuardActors.SetNum(Count);
	int32 OnPatrol = 0;
	for (int32 I = 0; World && I < Count; ++I)
	{
		if (!Guards.active(I))
		{
			continue;
		}
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AFTFieldGuard* Guard = World->SpawnActor<AFTFieldGuard>(AFTFieldGuard::StaticClass(), FTransform::Identity, Params);
		if (Guard)
		{
			Guard->Setup(&Player);
			++OnPatrol;
		}
		GuardActors[I] = Guard;
	}
	UE_LOG(LogForgottenThird, Display, TEXT("ExploreDemo: %d guards on patrol."), OnPatrol);
}

int32 AFTExploreDirector::TickGuards(AFTExploreCharacter& Player, float DeltaSeconds)
{
	if (!bGuardsSpawned)
	{
		SpawnGuards(Player);
	}
	const ftcore::Vec2 Pos = ToGround(Player.GetActorLocation());
	// Core does the cone and the distances; a line trace answers for the walls, only for the guards
	// close enough to need one.
	uint32 Sight = 0;
	for (int32 I = 0; I < GuardActors.Num(); ++I)
	{
		const AFTFieldGuard* Guard = GuardActors[I];
		if (Guard && Guards.inSenseRange(I, Pos) && Guard->CanSee(Player))
		{
			Sight |= 1u << I;
		}
	}
	ftcore::GuardEvents Events;
	const int32 Caught = Guards.step(Pos, Sight, DeltaSeconds, &Events);
	const float FeetZ = static_cast<float>(Player.GetActorLocation().Z - Player.GetSimpleCollisionHalfHeight());
	for (int32 I = 0; I < GuardActors.Num(); ++I)
	{
		AFTFieldGuard* Guard = GuardActors[I];
		if (!Guard)
		{
			continue;
		}
		if (!Guards.active(I))
		{
			Guard->SetActorHiddenInGame(true);
			continue;
		}
		const ftcore::Vec2 At = Guards.position(I);
		const ftcore::Vec2 Facing = Guards.facing(I);
		Guard->Place(FVector2D(At.x * 100.0, At.y * 100.0), FVector2D(Facing.x, Facing.y), Guards.state(I), FeetZ);
		const uint8 Bits = Events.bits[static_cast<size_t>(I)];
		if (Bits & ftcore::kGuardNoticed)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("ExploreDemo: guard %d noticed you."), I);
		}
		if (Bits & ftcore::kGuardChaseStarted)
		{
			SetNotice(TEXT("A guard has spotted you"));
			UE_LOG(LogForgottenThird, Display, TEXT("ExploreDemo: guard %d gives chase."), I);
		}
		if (Bits & ftcore::kGuardLost)
		{
			SetNotice(TEXT("The guard lost you"));
			UE_LOG(LogForgottenThird, Display, TEXT("ExploreDemo: guard %d lost you."), I);
		}
	}
	return Caught;
}

void AFTExploreDirector::TickStoryWalk(AFTExploreCharacter& Player, float DeltaSeconds)
{
	if (bPatrolFighting || bOptionalInPlayFighting)
	{
		// The patrol's fight, or an optional fight begun at its mark, plays in place: the walk, its clock and the party wait
		// for it (FieldFightEnded, OptionalFightEnded).
		return;
	}
	FieldElapsed += DeltaSeconds;
	TickFollowers(Player, DeltaSeconds);
	NoteStepWalk(Player);
	if (bPiece)
	{
		TickSetPiece(Player, DeltaSeconds);
		return;
	}
	if (bPatrol && TickPatrol(Player, DeltaSeconds))
	{
		return;
	}
	const ftcore::Vec2 Pos = ToGround(Player.GetActorLocation());
	const FVector2D Facing = Player.GetFacing2D();
	const bool bReached = ftcore::demo::fieldGoalInReach(Pos, {static_cast<float>(Facing.X), static_cast<float>(Facing.Y)}, FieldGoal);
	if (bReached != bFieldReached)
	{
		bFieldReached = bReached;
		if (GoalSpot)
		{
			GoalSpot->SetFocused(bReached);
		}
	}
	if (!bAutoPlay || bStoryReturning)
	{
		return;
	}
	if (bFieldReached)
	{
		Interact();
		return;
	}
	if (bGoalAtNextPlace && bPilotGaveUp)
	{
		// Row 2.13: a next place the unattended walk can't reach must not hold the step for good: said as an error, and the
		// marker falls back to a few steps ahead of the start. The goal's floor is printed first, while it is still set.
		NoteGoalFloor(Player, TEXT("fallen back"), FieldGoalFloor);
		bGoalAtNextPlace = false;
		FieldGoalFloor.Reset();
		bGoalFellBack = true;
		const UFTGameInstance* GoalGI = GetGameInstance<UFTGameInstance>();
		UE_LOG(LogForgottenThird, Error, TEXT("ExploreDemo: the goal at the scene's next place, (%.1f, %.1f) m, was NOT reached at %s beat %d step %d; it falls back to %.0f m ahead of the start."),
			FieldGoal.x, FieldGoal.y, GoalGI ? *GoalGI->StoryCarry.Scene : TEXT("?"), GoalGI ? GoalGI->StoryCarry.Beat : -1, GoalGI ? GoalGI->StoryCarry.Step : -1, kStartGoalAhead);
		FieldGoal = FieldGoalNear;
		SpawnFieldGoal();
		PilotTarget = -1;
		PilotBestDist = 0.f;
		PilotStuck = 0.f;
		PilotStall = 0.f;
		PilotPath.Reset();
		PilotPathTarget = -1;
		PilotPathNext = -1;
		PilotPathRefreshAt = 0.0;
		bPilotGaveUp = false;
	}
	const ftcore::Vec2 Aim = ftcore::demo::fieldPilotTarget(Pos, FieldGoal, FieldVia, bFieldHasVia, bFieldViaDone);
	// The waypoint and the marker count as separate targets for the stuck detection.
	const bool bToVia = bFieldHasVia && !bFieldViaDone;
	// With path progress (getting closer along the navmesh's full path counts), as the tour's walk: a path that winds
	// away from the marker before it reaches it is not called stuck.
	PilotWalk(Player, Pos, Aim, bToVia ? ftcore::demo::kFieldGoalSpotId + 1 : ftcore::demo::kFieldGoalSpotId, DeltaSeconds, true,
		bGoalAtNextPlace && !bToVia ? FieldGoalFloor : TOptional<double>(), true);
}

void AFTExploreDirector::FindSetPiece(const FFTStoryCarry& Carry)
{
	bPiece = false;
	bPieceLaid = false;
	PieceBoardWait = 0.f;
	bPieceBoardLogged = false;
	PieceLogAge = 0.f;
	bPieceWater = false;
	bPieceWaterTried = false;
	bPieceEnding = false;
	bPieceGaveUp = false;
	PieceEndWait = 0.f;
	PiecePlane = nullptr;
	PieceVan = nullptr;
	const FString File = FPaths::ProjectDir() / TEXT("Data/Field/set_pieces.json");
	TArray<uint8> Bytes;
	if (!IFileManager::Get().FileExists(*File) || !FFileHelper::LoadFileToArray(Bytes, *File))
	{
		return;
	}
	ftcore::SetPieceTable Table;
	std::string Error;
	if (!ftcore::importSetPieceTable(FT::BytesAsText(Bytes), Table, &Error))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("SetPiece: Data/Field/set_pieces.json refused; its steps play as field steps: %s"), *FT::ToFString(Error).TrimEnd());
		return;
	}
	const FTCHARToUTF8 SceneUtf8(*Carry.Scene);
	const ftcore::SetPieceRow* Row = Table.find(std::string_view(SceneUtf8.Get(), static_cast<size_t>(SceneUtf8.Length())),
		static_cast<uint32>(FMath::Max(Carry.Beat, 0)), static_cast<uint32>(FMath::Max(Carry.Step, 0)));
	if (!Row)
	{
		return;
	}
	PieceRow = *Row;
	bPiece = true;
	const FString Kind = UTF8_TO_TCHAR(ftcore::setPieceKindName(PieceRow.kind));
	FString Extra;
	if (!PieceRow.vehicle.empty())
	{
		Extra += FString::Printf(TEXT(", in the %s%s"), *FT::ToFString(PieceRow.vehicle), PieceRow.guide ? TEXT(" on its guide") : TEXT(""));
	}
	if (PieceRow.seconds > 0.f)
	{
		Extra += FString::Printf(TEXT(", against a %.0f s clock"), PieceRow.seconds);
	}
	if (PieceRow.hasWater)
	{
		Extra += FString::Printf(TEXT(", over water %.1f m deep"), PieceRow.water.depth);
	}
	UE_LOG(LogForgottenThird, Display, TEXT("SetPiece: %s beat %d step %d is the %s, %.0f m to its goal%s."), *Carry.Scene, Carry.Beat, Carry.Step, *Kind,
		PieceRow.distance, *Extra);
	static const TCHAR* const Lines[ftcore::kSetPieceKinds] = {TEXT("Swim out to the marker"), TEXT("Drive to the marker"),
		TEXT("Take the skiff to the marker"), TEXT("Ride the rail to the marker before the clock runs out")};
	const TCHAR* Line = Lines[static_cast<int32>(PieceRow.kind)];
	FieldObjective = Carry.StepLabel.IsEmpty() ? FString(Line) : FString::Printf(TEXT("%s  %s"), Line, *Carry.StepLabel);
	SetBanner(Line);
}

bool AFTExploreDirector::SetPieceLevelReached() const
{
	if (PieceRow.water.level.fromScene.empty())
	{
		return false;
	}
	const UGameInstance* GI = GetGameInstance();
	const UFTStorySubsystem* Story = GI ? GI->GetSubsystem<UFTStorySubsystem>() : nullptr;
	if (!Story || !Story->IsLoaded())
	{
		return false;
	}
	const std::uint32_t From = Story->GetDatabase().findScene(PieceRow.water.level.fromScene);
	return From != ftcore::kNone && Story->GetRunner().sceneIndex() >= From;
}

void AFTExploreDirector::LayOutSetPiece(AFTExploreCharacter& Player)
{
	const UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
	const FVector Loc = Player.GetActorLocation();
	const FVector2D Facing = Player.GetFacing2D();
	const bool bStart = GI && GI->StoryCarry.bHasStart && FVector2D::Distance(FVector2D(Loc), FVector2D(GI->StoryCarry.StartAt)) < 300.0;
	// The course runs from where the lead stands along the step's start facing (its own facing on a map with no start);
	// its height is the floor under the lead's feet (set down at the start by now). On water with a start, the start's
	// height is the water's surface as the map shows it when the step plays (the places row's z), and the lead may stand
	// on the bed far under it: the course is put where Core lays that surface (a swim's water stands its depth over the
	// course; a ride's water is the course's height plus the rise, once the story has reached it).
	const float Yaw = bStart ? FMath::DegreesToRadians(GI->StoryCarry.StartYaw) : FMath::Atan2(static_cast<float>(Facing.Y), static_cast<float>(Facing.X));
	const UCapsuleComponent* Capsule = Player.GetCapsuleComponent();
	const double HalfHeight = Capsule ? Capsule->GetScaledCapsuleHalfHeight() : 90.0;
	const double FeetZ = Loc.Z - HalfHeight;
	double CourseZ = FeetZ;
	const bool bOnWater = bStart && PieceRow.hasWater;
	const double SurfaceZ = bOnWater ? GI->StoryCarry.StartAt.Z : FeetZ;
	if (bOnWater)
	{
		const bool bRisen = !PieceRow.water.level.fromScene.empty() && SetPieceLevelReached();
		const double RiseCm = bRisen ? PieceRow.water.level.rise * 100.0 : 0.0;
		CourseZ = ftcore::setPieceRides(PieceRow.kind) ? SurfaceZ - RiseCm : SurfaceZ - RiseCm - PieceRow.water.depth * 100.0;
	}
	PieceCourse = ftcore::setPieceCourse(PieceRow, {static_cast<float>(Loc.X / 100.0), static_cast<float>(Loc.Y / 100.0)}, static_cast<float>(CourseZ / 100.0), Yaw);
	PieceRun.begin(PieceRow, PieceCourse);
	FieldGoal = PieceCourse.goal;
	bFieldHasVia = false;
	if (GoalSpot)
	{
		GoalSpot->SetActorLocation(FVector(PieceCourse.goal.x * 100.0, PieceCourse.goal.y * 100.0, bOnWater ? SurfaceZ : FeetZ));
	}
	const float YawDeg = FMath::RadiansToDegrees(Yaw);
	if (PieceRow.hasWater && !ftcore::setPieceRides(PieceRow.kind))
	{
		if (bOnWater)
		{
			// Set down at the start's surface, the lead may have dropped toward a bed far below: it starts the swim 1 m
			// under the surface, inside the water laid next.
			Player.SetActorLocation(FVector(Loc.X, Loc.Y, SurfaceZ - 100.0 + HalfHeight), false, nullptr, ETeleportType::TeleportPhysics);
			if (UCharacterMovementComponent* Move = Player.GetCharacterMovement())
			{
				Move->Velocity = FVector::ZeroVector;
			}
		}
		LaySetPieceWater(); // a ride's water is laid once the lead is seated
	}
	if (ftcore::setPieceRides(PieceRow.kind))
	{
		// The lead steps back off the start first, so the vehicle isn't set down on it (the boarding moves it to the door).
		Player.SetActorLocation(Loc - FVector(PieceCourse.dir.x, PieceCourse.dir.y, 0.0) * 600.0, false, nullptr, ETeleportType::TeleportPhysics);
		PieceVan = AFTPartyVan::SpawnForSetPiece(GetWorld(), FVector(Loc.X, Loc.Y, bOnWater ? SurfaceZ : FeetZ), YawDeg);
		if (PieceVan)
		{
			if (bOnWater)
			{
				PieceVan->SetFloatLevel(static_cast<float>(SurfaceZ)); // the skiff rides on the surface, not the bed
			}
			PieceVan->BeginSetPiece(PieceRow, PieceCourse, bAutoPlay);
		}
		else
		{
			UE_LOG(LogForgottenThird, Error, TEXT("SetPiece: the %s didn't spawn."), *FT::ToFString(PieceRow.vehicle));
		}
	}
	bPieceLaid = true;
	UE_LOG(LogForgottenThird, Display, TEXT("SetPiece: %s beat %d step %d %s begins at (%.1f, %.1f, %.2f) m, yaw %.1f; its goal (%.1f, %.1f), %.0f m ahead, within %.0f m."),
		GI ? *GI->StoryCarry.Scene : TEXT("?"), GI ? GI->StoryCarry.Beat : -1, GI ? GI->StoryCarry.Step : -1,
		UTF8_TO_TCHAR(ftcore::setPieceKindName(PieceRow.kind)), PieceCourse.start.x, PieceCourse.start.y, PieceCourse.z, YawDeg, PieceCourse.goal.x,
		PieceCourse.goal.y, PieceCourse.distance, PieceCourse.radius);
}

void AFTExploreDirector::LaySetPieceWater()
{
	if (bPieceWaterTried || !PieceRow.hasWater)
	{
		return;
	}
	bPieceWaterTried = true;
	const float YawDeg = FMath::RadiansToDegrees(FMath::Atan2(PieceCourse.dir.y, PieceCourse.dir.x));
	const bool bRaised = SetPieceLevelReached();
	const ftcore::WaterBody Body = ftcore::setPieceWater(PieceRow, PieceCourse, bRaised);
	UFTWaterSubsystem* Water = GetWorld()->GetSubsystem<UFTWaterSubsystem>();
	const bool bAdded = Water && Water->AddBody(Body);
	// The surface, drawn as a flat plane with no collision (the grey stand-in for the water's look).
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (AStaticMeshActor* Plane = GetWorld()->SpawnActor<AStaticMeshActor>(FVector(Body.centre.x * 100.0, Body.centre.y * 100.0, Body.level * 100.0),
			FRotator(0.0, YawDeg, 0.0), Params))
	{
		PiecePlane = Plane;
		UStaticMeshComponent* Mesh = Plane->GetStaticMeshComponent();
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")));
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Plane->SetActorScale3D(FVector(Body.half.x * 2.0, Body.half.y * 2.0, 1.0));
	}
	UE_LOG(LogForgottenThird, Display, TEXT("SetPiece: water laid%s, %.0f by %.0f m, its surface at %.2f m (%s), its bed at %.2f m."),
		bAdded ? TEXT("") : TEXT(" (REFUSED by the water: the lead can't swim in it)"), Body.half.x * 2.f, Body.half.y * 2.f, Body.level,
		PieceRow.water.level.fromScene.empty() ? TEXT("no level toggle")
			: *FString::Printf(TEXT("%s, from scene %s on"), bRaised ? TEXT("risen") : TEXT("low"), *FT::ToFString(PieceRow.water.level.fromScene)),
		Body.bed);
	bPieceWater = bAdded;
}

void AFTExploreDirector::ClearSetPieceWater()
{
	if (PiecePlane)
	{
		PiecePlane->Destroy();
		PiecePlane = nullptr;
	}
	if (!bPieceWater)
	{
		return;
	}
	bPieceWater = false;
	UFTWaterSubsystem* Water = GetWorld()->GetSubsystem<UFTWaterSubsystem>();
	const bool bRemoved = Water && Water->RemoveLastBody();
	UE_LOG(LogForgottenThird, Display, TEXT("SetPiece: water taken away%s."), bRemoved ? TEXT("") : TEXT(" (NOT FOUND in the water)"));
}

void AFTExploreDirector::EndSetPiece()
{
	ClearSetPieceWater();
	if (PieceVan)
	{
		PieceVan->Destroy();
		PieceVan = nullptr;
	}
	bPiece = false;
	bFieldReached = true;
	ReturnToStory();
}

void AFTExploreDirector::FindPatrol(const FFTStoryCarry& Carry)
{
	bPatrol = false;
	bPatrolLaid = false;
	bPatrolBeaten = false;
	bPatrolFighting = false;
	PatrolFights = 0;
	PatrolLosses = 0;
	PatrolLogAge = 0.f;
	PatrolChase = 0.f;
	Patrol = ftcore::GuardSet();
	if (PatrolActor)
	{
		PatrolActor->Destroy();
		PatrolActor = nullptr;
	}
	if (bPiece)
	{
		return; // a set piece plays its own way
	}
	const FString File = FPaths::ProjectDir() / TEXT("Data/Field/patrols.json");
	TArray<uint8> Bytes;
	if (!IFileManager::Get().FileExists(*File) || !FFileHelper::LoadFileToArray(Bytes, *File))
	{
		return;
	}
	ftcore::FieldPatrolTable Table;
	std::string Error;
	if (!ftcore::importFieldPatrols(FT::BytesAsText(Bytes), Table, &Error))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("Patrol: Data/Field/patrols.json refused; no field patrols: %s"), *FT::ToFString(Error).TrimEnd());
		return;
	}
	const FTCHARToUTF8 SceneUtf8(*Carry.Scene);
	const ftcore::FieldPatrolRow* Row = Table.find(std::string_view(SceneUtf8.Get(), static_cast<size_t>(SceneUtf8.Length())),
		static_cast<uint32>(FMath::Max(Carry.Beat, 0)), static_cast<uint32>(FMath::Max(Carry.Step, 0)));
	if (!Row)
	{
		return;
	}
	// This map's world: the director's own, else the step's (a director spawned for the step takes the step's).
	const FString MapWorld = WorldId.IsEmpty() ? Carry.World : WorldId;
	if (FT::ToFString(Row->world) != MapWorld)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Patrol: %s beat %d step %d has a %s patrol, but this map is %s; none walks here."), *Carry.Scene,
			Carry.Beat, Carry.Step, *FT::ToFString(Row->world), MapWorld.IsEmpty() ? TEXT("no world") : *MapWorld);
		return;
	}
	if (!ArenaHost)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("Patrol: %s beat %d step %d has a patrol, but this map has no arena host to fight it; none walks here."),
			*Carry.Scene, Carry.Beat, Carry.Step);
		return;
	}
	PatrolRow = *Row;
	bPatrol = true;
	std::string Lineup;
	ftcore::fieldPatrolLineup(PatrolRow, Lineup);
	UE_LOG(LogForgottenThird, Display, TEXT("Patrol: %s beat %d step %d has a %s patrol (%s), %.0f m ahead across the way."), *Carry.Scene, Carry.Beat,
		Carry.Step, *MapWorld, *FT::ToFString(Lineup), PatrolRow.ahead);
}

void AFTExploreDirector::LayOutPatrol(AFTExploreCharacter& Player)
{
	bPatrolLaid = true;
	const ftcore::Vec2 Start = ToGround(Player.GetActorLocation());
	const FVector2D Facing = Player.GetFacing2D();
	// On the navmesh's path from the lead's start toward the step's marker, `ahead` m along it, pacing along it
	// (ftcore::fieldPatrolGuardOnPath): never across the way into whatever lines it. No path: across the way the lead
	// faces at the start, which looks at the marker, with a warning.
	TArray<ftcore::Vec2> Way;
	Way.Add(Start);
	UWorld* World = GetWorld();
	if (UNavigationSystemV1* Nav = World ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr)
	{
		const FVector From = Player.GetActorLocation();
		const FVector To(FieldGoal.x * 100.0, FieldGoal.y * 100.0,
			FieldGoalFloor.IsSet() ? FieldGoalFloor.GetValue() + Player.GetSimpleCollisionHalfHeight() : From.Z);
		const UNavigationPath* Path = Nav->FindPathToLocationSynchronously(World, From, To);
		if (Path && Path->IsValid())
		{
			Way.Reset();
			for (const FVector& Point : Path->PathPoints)
			{
				Way.Add(ToGround(Point));
			}
		}
	}
	bool bOnPath = false;
	const ftcore::GuardSpec Spec = ftcore::fieldPatrolGuardOnPath(PatrolRow, Way.GetData(), static_cast<size_t>(Way.Num()),
		ftcore::Vec2{static_cast<float>(Facing.X), static_cast<float>(Facing.Y)}, &bOnPath);
	if (bOnPath)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("Patrol: the guard is laid on the navmesh's path to the marker (%d points), %.0f m along it."), Way.Num(),
			PatrolRow.ahead);
	}
	else
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Patrol: no navmesh path from the lead to the marker; the guard is laid across the way the lead faces."));
	}
	if (Patrol.add(Spec) != 0)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("Patrol: the guard could not be added; the way is open."));
		bPatrolBeaten = true;
		return;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	PatrolActor = GetWorld()->SpawnActor<AFTFieldGuard>(AFTFieldGuard::StaticClass(), FTransform::Identity, Params);
	if (PatrolActor)
	{
		PatrolActor->Setup(&Player);
	}
	SetBanner(TEXT("A patrol bars the way"));
	UE_LOG(LogForgottenThird, Display, TEXT("Patrol: laid, its guard walking (%.1f, %.1f) to (%.1f, %.1f) m, the lead at (%.1f, %.1f) m."), Spec.route[0].x,
		Spec.route[0].y, Spec.route[1].x, Spec.route[1].y, Start.x, Start.y);
}

bool AFTExploreDirector::TickPatrol(AFTExploreCharacter& Player, float DeltaSeconds)
{
	if (bPatrolBeaten)
	{
		return false;
	}
	if (!bPatrolLaid)
	{
		// After the lead is set down at the step's start (the spawn moves it on the first tick).
		if (!bWorldSpawnPending && FieldElapsed >= 0.5f)
		{
			LayOutPatrol(Player);
		}
		return true;
	}
	const ftcore::Vec2 Pos = ToGround(Player.GetActorLocation());
	const uint32 Sight = PatrolActor && Patrol.inSenseRange(0, Pos) && PatrolActor->CanSee(Player) ? 1u : 0u;
	ftcore::GuardEvents Events;
	const int32 Caught = Patrol.step(Pos, Sight, DeltaSeconds, &Events);
	const ftcore::Vec2 At = Patrol.position(0);
	if (PatrolActor)
	{
		const ftcore::Vec2 Look = Patrol.facing(0);
		PatrolActor->Place(FVector2D(At.x * 100.0, At.y * 100.0), FVector2D(Look.x, Look.y), Patrol.state(0),
			static_cast<float>(Player.GetActorLocation().Z - Player.GetSimpleCollisionHalfHeight()));
	}
	if (Events.bits[0] & ftcore::kGuardChaseStarted)
	{
		SetNotice(TEXT("The patrol has spotted you"));
		UE_LOG(LogForgottenThird, Display, TEXT("Patrol: the guard gives chase after %.1f s."), FieldElapsed);
	}
	if (Caught == 0)
	{
		std::string Lineup;
		ftcore::fieldPatrolLineup(PatrolRow, Lineup);
		++PatrolFights;
		bPatrolFighting = true;
		if (PatrolActor)
		{
			PatrolActor->SetActorHiddenInGame(true);
		}
		SetBanner(TEXT("Caught by the patrol!"));
		UE_LOG(LogForgottenThird, Display, TEXT("Patrol: the guard caught the lead after %.1f s; fight %d opens in place: %s."), FieldElapsed, PatrolFights,
			*FT::ToFString(Lineup));
		ArenaHost->StartFieldFight(FT::ToFString(Lineup));
		return true;
	}
	// An unattended run that hasn't met the guard in kPatrolGiveUp seconds (a wall between them, a route it can't walk)
	// gives up the patrol, with an error, so the run goes on to the step's end.
	PatrolChase += DeltaSeconds;
	if (bAutoPlay && PatrolChase >= kPatrolGiveUp)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("Patrol: GAVE UP: the unattended run did not meet the guard in %.0f s (the guard at (%.1f, %.1f) m, the lead at (%.1f, %.1f) m); the way to the marker is opened without a fight."),
			kPatrolGiveUp, At.x, At.y, Pos.x, Pos.y);
		bPatrolBeaten = true;
		Patrol.defeat(0);
		if (PatrolActor)
		{
			PatrolActor->Destroy();
			PatrolActor = nullptr;
		}
		return false;
	}
	PatrolLogAge += DeltaSeconds;
	if (PatrolLogAge >= 10.f)
	{
		PatrolLogAge = 0.f;
		UE_LOG(LogForgottenThird, Display, TEXT("Patrol: the guard %s at (%.1f, %.1f) m, the lead at (%.1f, %.1f) m, %.1f s in."),
			UTF8_TO_TCHAR(ftcore::guardStateName(Patrol.state(0))), At.x, At.y, Pos.x, Pos.y, FieldElapsed);
	}
	if (bAutoPlay && !bStoryReturning)
	{
		// The unattended run walks at the guard by the navmesh's path (the marker doesn't count until it is beaten): a
		// straight line at it runs into whatever stands between. The pilot's waypoint only: PilotWalk's stuck rule
		// would end the run, and a patrol keeps its own give-up (kPatrolGiveUp) for a guard it cannot reach.
		const ftcore::Vec2* Waypoint = PilotWaypoint(Player, Pos, At, kPatrolPilotTarget, TOptional<double>());
		const ftcore::Vec2 Toward = Waypoint ? *Waypoint : At;
		const FVector2D Dir = FVector2D(Toward.x - Pos.x, Toward.y - Pos.y).GetSafeNormal();
		Player.AddMovementInput(FVector(Dir.X, Dir.Y, 0.0), 1.f);
	}
	return true;
}

namespace
{
// An optional fight lost this many times is given up (an error), and the run goes on to the next arena.
constexpr int32 kOptionalTries = 3;
// Seconds one optional fight may run before the run calls it stuck (an error) and ends.
constexpr float kOptionalFightCap = 600.f;
// Seconds the lead stands on an arena's floor before its fight begins, and between one fight's end and the next placing.
constexpr float kOptionalSettle = 1.f;
constexpr float kOptionalBetween = 2.f;
// How far (cm) the lead's feet may stand from the arena floor's height and still be on it.
constexpr double kOptionalFloorSlackCm = 50.0;
// On a world map the arena's ground may not be there the moment the lead is set on it: set again, up to this many times.
constexpr int32 kOptionalPlacings = 5;
// -OptionalFights -OptionalInPlay: seconds the lead walks into a ring before its press at the mark (nothing may start).
constexpr float kOptionalWalkInSeconds = 4.f;
} // namespace

bool AFTExploreDirector::LoadOptionalTables(bool bForRun)
{
	UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
	UFTMapLinkSubsystem* MapLinks = GI ? GI->GetSubsystem<UFTMapLinkSubsystem>() : nullptr;
	const std::vector<std::string>* Kinds = ArenaHost ? ArenaHost->ArenaKinds() : nullptr;
	if (!GI || !MapLinks || !Kinds)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("OptionalFight: no arena host or no arena.json; no optional fight is run."));
		return false;
	}
	// The arenas sit beside the map links, which name maps and places: the same folder the links load from
	// (UFTMapLinkSubsystem::LinksFolder: -Links=<folder>, else the project's own Data/Links).
	FString Folder;
	bool bProjectFolder = false;
	const bool bFolder = UFTMapLinkSubsystem::LinksFolder(Folder, bProjectFolder);
	const FString ArenasFile = bFolder ? FPaths::Combine(Folder, TEXT("optional_arenas.csv")) : FString();
	if (!bForRun && (!bFolder || !FPaths::FileExists(ArenasFile)))
	{
		UE_LOG(LogForgottenThird, Display, TEXT("OptionalFight: no optional_arenas.csv beside the links%s; no optional fight starts in play."),
			bFolder ? *FString::Printf(TEXT(" (%s)"), *Folder) : TEXT(""));
		return false;
	}
	TArray<uint8> Bytes;
	std::string Error;
	const FString FightsFile = FPaths::ProjectDir() / TEXT("Data/Battle/optional_fights.json");
	if (!FFileHelper::LoadFileToArray(Bytes, *FightsFile) || !ftcore::importOptionalFights(FT::BytesAsText(Bytes), *Kinds, GI->GetWorlds(), OptionalFights, &Error))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("OptionalFight: Data/Battle/optional_fights.json can't be read or is refused: %s"), *FT::ToFString(Error));
		return false;
	}
	if (!bFolder)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("OptionalFight: -OptionalFights needs a links folder (-Links=<folder> or the project's Data/Links) for its optional_arenas.csv; no optional fight is run."));
		return false;
	}
	FString ArenasText;
	if (!FFileHelper::LoadFileToString(ArenasText, *ArenasFile)
		|| !ftcore::importOptionalArenas(FT::ToUtf8(ArenasText), OptionalFights, MapLinks->Table(), GI->GetWorlds(), OptionalArenas, &Error))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("OptionalFight: %s can't be read or is refused: %s"), *ArenasFile, *FT::ToFString(Error));
		return false;
	}
	return true;
}

bool AFTExploreDirector::LoadOptionalRun()
{
	if (!LoadOptionalTables(true))
	{
		return false;
	}
	const FString Map = UGameplayStatics::GetCurrentLevelName(this, true);
	ftcore::optionalArenasOn(OptionalArenas, FT::ToUtf8(Map), OptionalOrder);
	// The marks the -OptionalInPlay run presses: this map's, none beaten yet (the run keeps its own list, not the save's).
	OptionalHere = OptionalOrder;
	OptionalBeatenHere.clear();
	if (bOptionalMarkRun)
	{
		bOptionalInPlayOn = true;
		bOptionalInPlayLoaded = true;
		ShowOptionalMarks();
	}
	UE_LOG(LogForgottenThird, Display, TEXT("OptionalFight: %d optional fights, %d arenas; %d on %s, fought in turn."),
		static_cast<int32>(OptionalFights.fights.size()), static_cast<int32>(OptionalArenas.size()), static_cast<int32>(OptionalOrder.size()), *Map);
	if (OptionalOrder.empty())
	{
		UE_LOG(LogForgottenThird, Error, TEXT("OptionalFight: no optional arena is on %s."), *Map);
		return false;
	}
	return true;
}

void AFTExploreDirector::TickOptionalInPlay(AFTExploreCharacter& Player)
{
	if (!bOptionalInPlayLoaded)
	{
		// Once per map.
		bOptionalInPlayLoaded = true;
		static const bool bForced = FParse::Param(FCommandLine::Get(), TEXT("OptionalInPlay"));
		if (bAutoPlay && !bForced)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("OptionalFight: in play off: the story's autopilot drives the lead and never uses a mark (-OptionalInPlay shows them)."));
			return;
		}
		if (!LoadOptionalTables(false))
		{
			return;
		}
		const FString Map = UGameplayStatics::GetCurrentLevelName(this, true);
		ftcore::optionalArenasOn(OptionalArenas, FT::ToUtf8(Map), OptionalHere);
		const UFTStorySubsystem* Story = GetGameInstance() ? GetGameInstance()->GetSubsystem<UFTStorySubsystem>() : nullptr;
		OptionalBeatenHere = Story ? FT::ToUtf8(Story->GetOptionalBeaten()) : std::string();
		bOptionalInPlayOn = !OptionalHere.empty();
		ShowOptionalMarks();
	}
	if (!bOptionalInPlayOn || bOptionalInPlayFighting || !ArenaHost || ArenaHost->IsFighting())
	{
		return;
	}
	if (bOptionalSetBackDue)
	{
		bOptionalSetBackDue = false;
		SetBackFromOptional(Player);
		return;
	}
#if !UE_BUILD_SHIPPING
	// -OptionalPressTest (a test flag, with -OptionalInPlay): at the first field step on a map with an unbeaten mark, the
	// lead is set at that mark and the player's own Interact is pressed, once in the run: the press goes through the
	// doors first, then the marks, as a player's does. The fight plays, its end marks it beaten in the story, and the field
	// step goes on from the mark.
	static const bool bPressTest = FParse::Param(FCommandLine::Get(), TEXT("OptionalPressTest"));
	static bool bPressTested = false; // once in the process, whatever map loads after (a director is per map)
	if (bPressTest && !bPressTested && !Player.IsRiding() && !bPartyHeld)
	{
		for (const size_t I : OptionalHere)
		{
			if (ftcore::optionalBeaten(OptionalBeatenHere, OptionalArenas[I].fight))
			{
				continue;
			}
			bPressTested = true;
			const ftcore::OptionalArena& A = OptionalArenas[I];
			OptionalInPlayArena = static_cast<int32>(I);
			SetBackFromOptional(Player);
			const bool bWasFighting = ArenaHost->IsFighting();
			Interact();
			const bool bBegan = !bWasFighting && ArenaHost->IsFighting() && bOptionalInPlayFighting && OptionalInPlayArena == static_cast<int32>(I);
			UE_LOG(LogForgottenThird, Display, TEXT("OptionalFight: press test: Interact at fight %s's mark in arena %s, in a field step: %s."),
				UTF8_TO_TCHAR(A.fight.c_str()), UTF8_TO_TCHAR(A.arena.c_str()), bBegan ? TEXT("its fight began") : TEXT("it did NOT begin (fault)"));
			if (!bBegan)
			{
				UE_LOG(LogForgottenThird, Error, TEXT("OptionalFight: press test FAULT: the press at fight %s's mark began nothing."), UTF8_TO_TCHAR(A.fight.c_str()));
			}
			return;
		}
	}
#endif
	// The hint while a mark is in reach, as the shop's.
	const FVector At = Player.GetActorLocation();
	const bool bIn = !Player.IsRiding() && !bPartyHeld
		&& ftcore::optionalMarkAt(OptionalArenas, OptionalHere, OptionalBeatenHere, At.X, At.Y, At.Z - Player.GetSimpleCollisionHalfHeight()) >= 0;
	static const FString HintText(TEXT("Optional fight: Interact to begin"));
	if (bIn != bOptionalHint)
	{
		bOptionalHint = bIn;
		if (bIn)
		{
			SetNotice(HintText);
		}
		else if (Notice == HintText)
		{
			SetNotice(FString()); // another notice shown since stays
		}
	}
}

int32 AFTExploreDirector::TryOptionalInteract(const AFTExploreCharacter& Player)
{
	if (!bOptionalInPlayOn || bOptionalInPlayFighting || !ArenaHost || ArenaHost->IsFighting() || Player.IsRiding() || bPartyHeld)
	{
		return -1;
	}
	const FVector At = Player.GetActorLocation();
	const double Feet = At.Z - Player.GetSimpleCollisionHalfHeight();
	const int InReach = ftcore::optionalMarkAt(OptionalArenas, OptionalHere, OptionalBeatenHere, At.X, At.Y, Feet);
	if (InReach < 0)
	{
		return -1;
	}
	BeginOptionalAt(static_cast<size_t>(InReach), At, Feet, TEXT("in play"));
	return InReach;
}

void AFTExploreDirector::MarkOptionalBeaten(const ftcore::OptionalArena& A)
{
	// On the beaten list, here and in the story (the save keeps it: UFTStorySaveGame::OptionalBeaten); its mark goes.
	ftcore::optionalMarkBeaten(OptionalBeatenHere, A.fight);
	// The -OptionalFights run keeps its own list (LoadOptionalRun) and leaves the story's alone.
	UFTStorySubsystem* Story = (GetGameInstance() && !bOptionalRun) ? GetGameInstance()->GetSubsystem<UFTStorySubsystem>() : nullptr;
	if (Story)
	{
		Story->SetOptionalBeaten(FT::ToFString(OptionalBeatenHere));
	}
	UE_LOG(LogForgottenThird, Display, TEXT("OptionalFight: fight %s on the beaten list: here (%s), the story's (%s)."), UTF8_TO_TCHAR(A.fight.c_str()),
		UTF8_TO_TCHAR(OptionalBeatenHere.c_str()), Story ? *Story->GetOptionalBeaten() : (bOptionalRun ? TEXT("left alone: the run's own list") : TEXT("no story")));
	ShowOptionalMarks();
}

void AFTExploreDirector::BeginOptionalAt(size_t Arena, const FVector& At, double Feet, const TCHAR* How)
{
	const ftcore::OptionalArena& A = OptionalArenas[Arena];
	const ftcore::OptionalFight& F = OptionalFights.fights[static_cast<size_t>(A.fightIndex)];
	const ftcore::EngineStart E = ftcore::planStartToEngine(A.at, A.side);
	bOptionalInPlayFighting = !bOptionalRun; // the run counts its own fights (OptionalFightEnded)
	OptionalInPlayArena = static_cast<int32>(Arena);
	bOptionalHint = false;
	SetNotice(FString());
	UE_LOG(LogForgottenThird, Display, TEXT("OptionalFight: fight %s in arena %s begins %s: Interact at its mark, the lead at (%.2f, %.2f) m, feet %.2f m; its floor at %.2f m, boss %s, %s."),
		UTF8_TO_TCHAR(A.fight.c_str()), UTF8_TO_TCHAR(A.arena.c_str()), How, At.X / 100.0, At.Y / 100.0, Feet / 100.0, E.z / 100.0,
		UTF8_TO_TCHAR(F.boss.c_str()), UTF8_TO_TCHAR(F.lineup.c_str()));
	if (ArenaHost)
	{
		ArenaHost->StartOptionalFight(FT::ToFString(F.id), FT::ToFString(F.lineup), FT::ToFString(F.boss), FT::ToFString(F.world), static_cast<float>(A.ring), E.z,
			FVector2D(E.x, E.y));
	}
	else
	{
		OptionalFightEnded(false, true, false);
	}
}

void AFTExploreDirector::ShowOptionalMarks()
{
	// One small block head-high over each unbeaten fight's mark, no collision (as the shop's marker); a won fight's goes.
	UWorld* World = GetWorld();
	const FString Map = UGameplayStatics::GetCurrentLevelName(this, true);
	int32 Shown = 0;
	int32 Beaten = 0;
	for (const TWeakObjectPtr<AStaticMeshActor>& Old : OptionalMarks)
	{
		if (AStaticMeshActor* Gone = Old.Get())
		{
			Gone->Destroy();
		}
	}
	OptionalMarks.Reset();
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	for (const size_t I : OptionalHere)
	{
		const ftcore::OptionalArena& A = OptionalArenas[I];
		if (ftcore::optionalBeaten(OptionalBeatenHere, A.fight))
		{
			++Beaten;
			continue;
		}
		const ftcore::EngineStart M = ftcore::optionalMarkPoint(A);
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AStaticMeshActor* Marker = World ? World->SpawnActor<AStaticMeshActor>(FVector(M.x, M.y, M.z + 220.0), FRotator(0.0, M.yaw, 0.0), Params) : nullptr;
		if (Marker && Cube)
		{
			UStaticMeshComponent* Mesh = Marker->GetStaticMeshComponent();
			Mesh->SetMobility(EComponentMobility::Movable);
			Mesh->SetStaticMesh(Cube);
			Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Marker->SetActorScale3D(FVector(0.3, 0.3, 0.3)); // the cube is 1 m
			Marker->Tags.Add(FName(TEXT("FTOptionalMark")));
			OptionalMarks.Add(Marker);
		}
		++Shown;
		UE_LOG(LogForgottenThird, Display, TEXT("OptionalFight: fight %s's mark on %s at (%.2f, %.2f) m, %.1f m inside arena %s's %.1f m ring."),
			UTF8_TO_TCHAR(A.fight.c_str()), *Map, M.x / 100.0, M.y / 100.0, ftcore::kOptionalMarkInsideM, UTF8_TO_TCHAR(A.arena.c_str()), ftcore::optionalMarkRing(A));
	}
	UE_LOG(LogForgottenThird, Display, TEXT("OptionalFight: in play on %s: %d arenas, %d marks shown, %d beaten; Interact at a mark begins its fight, walking in starts nothing."),
		*Map, static_cast<int32>(OptionalHere.size()), Shown, Beaten);
}

void AFTExploreDirector::SetBackFromOptional(AFTExploreCharacter& Player)
{
	if (OptionalInPlayArena < 0 || static_cast<size_t>(OptionalInPlayArena) >= OptionalArenas.size())
	{
		return;
	}
	const ftcore::OptionalArena& A = OptionalArenas[static_cast<size_t>(OptionalInPlayArena)];
	const ftcore::EngineStart S = ftcore::optionalMarkPoint(A);
	// At its mark, on the floor under it as a scene's start is set down (ftcore::startFloorPick: a trace from kStartFloorAbove
	// over the arena floor to kStartFloorBelow under it, so a ceiling or an upper floor over the hall is never taken); none
	// found: the arena floor's height.
	const double Half = Player.GetSimpleCollisionHalfHeight();
	FHitResult Hit;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(OptionalSetBack), false, &Player);
	const FVector Under(S.x, S.y, S.z - ftcore::kStartFloorBelow * 100.0);
	bool bHit = GetWorld() && GetWorld()->LineTraceSingleByChannel(Hit, FVector(S.x, S.y, S.z + ftcore::kStartFloorAbove * 100.0), Under, ECC_Visibility, Params);
	if (bHit && Hit.bStartPenetrating)
	{
		bHit = GetWorld()->LineTraceSingleByChannel(Hit, FVector(S.x, S.y, S.z), Under, ECC_Visibility, Params) && !Hit.bStartPenetrating;
	}
	const ftcore::StartFloor Pick = ftcore::startFloorPick(S.z / 100.0, bHit, bHit ? Hit.ImpactPoint.Z / 100.0 : 0.0);
	const bool bGround = Pick.found;
	const FVector To(S.x, S.y, Pick.feet * 100.0 + Half + 2.0);
	const FRotator Facing(0.f, static_cast<float>(S.yaw), 0.f);
	Player.SetActorLocationAndRotation(To, Facing, false, nullptr, ETeleportType::TeleportPhysics);
	SnapExploreBoomLag(Player);
	if (AController* Controller = Player.GetController())
	{
		Controller->SetControlRotation(Facing);
	}
	UE_LOG(LogForgottenThird, Display, TEXT("OptionalFight: fight %s in arena %s: the lead is set at its mark (%.2f, %.2f) m, feet %.2f m%s."),
		UTF8_TO_TCHAR(A.fight.c_str()), UTF8_TO_TCHAR(A.arena.c_str()), To.X / 100.0, To.Y / 100.0, (To.Z - Half) / 100.0,
		bGround ? TEXT("") : TEXT(" (no ground found there: the floor's height)"));
}

void AFTExploreDirector::TickOptionalClock(float DeltaSeconds)
{
	OptionalClock += DeltaSeconds;
	if (OptionalClock <= kOptionalFightCap || OptionalNext >= static_cast<int32>(OptionalOrder.size()))
	{
		return;
	}
	const ftcore::OptionalArena& A = OptionalArenas[OptionalOrder[static_cast<size_t>(OptionalNext)]];
	UE_LOG(LogForgottenThird, Error, TEXT("OptionalFight: fight %s in arena %s did not end in %.0f s; the run stops."),
		UTF8_TO_TCHAR(A.fight.c_str()), UTF8_TO_TCHAR(A.arena.c_str()), kOptionalFightCap);
	OptionalFailed += static_cast<int32>(OptionalOrder.size()) - OptionalNext;
	OptionalNext = static_cast<int32>(OptionalOrder.size());
	bOptionalFighting = false;
	EndOptionalRun();
}

void AFTExploreDirector::TickOptionalRun(AFTExploreCharacter& Player, float DeltaSeconds)
{
	if (bOptionalFighting)
	{
		TickOptionalClock(DeltaSeconds);
		return;
	}
	if (OptionalWait > 0.f)
	{
		OptionalWait -= DeltaSeconds;
		return;
	}
	if (!bOptionalLoaded)
	{
		bOptionalLoaded = true;
		if (!LoadOptionalRun())
		{
			OptionalOrder.clear();
			EndOptionalRun();
			return;
		}
	}
	if (OptionalNext >= static_cast<int32>(OptionalOrder.size()))
	{
		EndOptionalRun();
		return;
	}
	const ftcore::OptionalArena& A = OptionalArenas[OptionalOrder[static_cast<size_t>(OptionalNext)]];
	const ftcore::EngineStart E = ftcore::planStartToEngine(A.at, A.side);
	if (bOptionalMarkRun)
	{
		TickOptionalMarkRun(Player, DeltaSeconds, A, E);
		return;
	}
	if (!bOptionalPlaced)
	{
		// On the arena's floor, facing the way the table gives; the fight begins once the lead has stood there a moment.
		const FRotator Facing(0.f, static_cast<float>(E.yaw), 0.f);
		Player.SetActorLocationAndRotation(FVector(E.x, E.y, E.z + Player.GetSimpleCollisionHalfHeight() + 2.0), Facing, false, nullptr,
			ETeleportType::TeleportPhysics);
		SnapExploreBoomLag(Player);
		if (AController* Controller = Player.GetController())
		{
			Controller->SetControlRotation(Facing);
		}
		bOptionalPlaced = true;
		OptionalWait = kOptionalSettle;
		UE_LOG(LogForgottenThird, Display, TEXT("OptionalFight: %d of %d: fight %s in arena %s, the lead set on its floor at plan (%.2f, %.2f, %.2f) m."),
			OptionalNext + 1, static_cast<int32>(OptionalOrder.size()), UTF8_TO_TCHAR(A.fight.c_str()), UTF8_TO_TCHAR(A.arena.c_str()), A.at.x,
			A.at.y, A.at.z);
		return;
	}
	// Stood there a moment: the feet must be on the floor (not fallen through it, nor held up on something), or the
	// fight would stand its figures in the air or under the deck.
	const double Feet = Player.GetActorLocation().Z - Player.GetSimpleCollisionHalfHeight();
	const ftcore::OptionalFight& F = OptionalFights.fights[static_cast<size_t>(A.fightIndex)];
	if (FMath::Abs(Feet - E.z) > kOptionalFloorSlackCm && ++OptionalPlacings < kOptionalPlacings)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("OptionalFight: fight %s in arena %s: the lead's feet stand at %.2f m, not on the floor at %.2f m; "
			"set again (%d of %d)."), UTF8_TO_TCHAR(A.fight.c_str()), UTF8_TO_TCHAR(A.arena.c_str()), Feet / 100.0, E.z / 100.0, OptionalPlacings + 1,
			kOptionalPlacings);
		bOptionalPlaced = false;
		return;
	}
	if (FMath::Abs(Feet - E.z) > kOptionalFloorSlackCm)
	{
		OptionalPlacings = 0;
		UE_LOG(LogForgottenThird, Error, TEXT("OptionalFight: fight %s in arena %s is NOT started: the lead's feet stand at %.2f m, not on the "
			"arena floor at %.2f m."), UTF8_TO_TCHAR(A.fight.c_str()), UTF8_TO_TCHAR(A.arena.c_str()), Feet / 100.0, E.z / 100.0);
		++OptionalFailed;
		++OptionalNext;
		bOptionalPlaced = false;
		OptionalTry = 0;
		return;
	}
	OptionalPlacings = 0;
	++OptionalTry;
	bOptionalFighting = true;
	OptionalClock = 0.f;
	UE_LOG(LogForgottenThird, Display, TEXT("OptionalFight: fight %s in arena %s begins (try %d of %d), feet %.2f m on the floor at %.2f m, boss %s, %s."),
		UTF8_TO_TCHAR(A.fight.c_str()), UTF8_TO_TCHAR(A.arena.c_str()), OptionalTry, kOptionalTries, Feet / 100.0, E.z / 100.0,
		UTF8_TO_TCHAR(F.boss.c_str()), UTF8_TO_TCHAR(F.lineup.c_str()));
	if (ArenaHost)
	{
		ArenaHost->StartOptionalFight(FT::ToFString(F.id), FT::ToFString(F.lineup), FT::ToFString(F.boss), FT::ToFString(F.world), static_cast<float>(A.ring), E.z, FVector2D(E.x, E.y));
	}
	else
	{
		OptionalFightEnded(false, true, false);
	}
}

void AFTExploreDirector::TickOptionalMarkRun(AFTExploreCharacter& Player, float DeltaSeconds, const ftcore::OptionalArena& A, const ftcore::EngineStart& E)
{
	// Each arena in turn as a player meets it: set at its mark; walk into the ring a while (nothing may begin); set at the
	// mark again and press Interact (the fight begins in play); after the win, at the mark again, a press begins nothing.
	const size_t Index = OptionalOrder[static_cast<size_t>(OptionalNext)];
	OptionalInPlayArena = static_cast<int32>(Index);
	if (!bOptionalPlaced)
	{
		SetBackFromOptional(Player);
		bOptionalPlaced = true;
		OptionalWait = kOptionalSettle;
		OptionalWalkClock = 0.f;
		return;
	}
	const FVector At = Player.GetActorLocation();
	const double Feet = At.Z - Player.GetSimpleCollisionHalfHeight();
	if (OptionalMarkPhase == 0)
	{
		// Walking into the ring alone begins nothing.
		OptionalWalkClock += DeltaSeconds;
		const FVector2D Dir = FVector2D(E.x - At.X, E.y - At.Y).GetSafeNormal();
		Player.AddMovementInput(FVector(Dir.X, Dir.Y, 0.0), 1.f);
		if (OptionalWalkClock >= kOptionalWalkInSeconds)
		{
			const double In = FVector2D::Distance(FVector2D(E.x, E.y), FVector2D(At.X, At.Y)) / 100.0;
			UE_LOG(LogForgottenThird, Display, TEXT("OptionalFight: fight %s in arena %s: walked in %.1f s, to %.1f m of the middle (ring %.1f m), with no press: %s."),
				UTF8_TO_TCHAR(A.fight.c_str()), UTF8_TO_TCHAR(A.arena.c_str()), OptionalWalkClock, In, ftcore::optionalMarkRing(A),
				ArenaHost && ArenaHost->IsFighting() ? TEXT("a fight BEGAN (fault)") : TEXT("nothing began"));
			OptionalMarkPhase = 1;
			bOptionalPlaced = false;
		}
		return;
	}
	// The press is the player's own (TryOptionalInteract, which Interact calls after the doors).
	if (OptionalMarkPhase == 2)
	{
		// After the win: its mark is gone, and a press there begins nothing.
		const int32 Again = TryOptionalInteract(Player);
		UE_LOG(LogForgottenThird, Display, TEXT("OptionalFight: fight %s in arena %s: Interact at its mark after the win: %s."),
			UTF8_TO_TCHAR(A.fight.c_str()), UTF8_TO_TCHAR(A.arena.c_str()), Again >= 0 ? TEXT("a fight BEGAN (fault)") : TEXT("no mark, nothing began (beaten)"));
		if (Again >= 0)
		{
			++OptionalFailed; // that fight plays out uncounted (bOptionalFighting stays false), and the run goes on
		}
		OptionalMarkPhase = 0;
		bOptionalPlaced = false;
		OptionalTry = 0;
		++OptionalNext;
		OptionalWait = kOptionalBetween;
		return;
	}
	const int InReach = ftcore::optionalMarkAt(OptionalArenas, OptionalHere, OptionalBeatenHere, At.X, At.Y, Feet);
	if (InReach != static_cast<int>(Index))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("OptionalFight: fight %s in arena %s: set at its mark, the lead at (%.2f, %.2f) m, feet %.2f m, finds %s; it is NOT pressed."),
			UTF8_TO_TCHAR(A.fight.c_str()), UTF8_TO_TCHAR(A.arena.c_str()), At.X / 100.0, At.Y / 100.0, Feet / 100.0,
			InReach < 0 ? TEXT("no mark in reach") : TEXT("another arena's mark"));
		++OptionalFailed;
		OptionalMarkPhase = 0;
		bOptionalPlaced = false;
		OptionalTry = 0;
		++OptionalNext;
		return;
	}
	++OptionalTry;
	bOptionalFighting = true;
	OptionalClock = 0.f;
	UE_LOG(LogForgottenThird, Display, TEXT("OptionalFight: fight %s in arena %s: Interact at its mark, try %d of %d."), UTF8_TO_TCHAR(A.fight.c_str()),
		UTF8_TO_TCHAR(A.arena.c_str()), OptionalTry, kOptionalTries);
	if (TryOptionalInteract(Player) != static_cast<int32>(Index))
	{
		bOptionalFighting = false;
		++OptionalFailed;
		UE_LOG(LogForgottenThird, Error, TEXT("OptionalFight: fight %s in arena %s: the press began nothing."), UTF8_TO_TCHAR(A.fight.c_str()),
			UTF8_TO_TCHAR(A.arena.c_str()));
		OptionalMarkPhase = 0;
		bOptionalPlaced = false;
		OptionalTry = 0;
		++OptionalNext;
	}
}

void AFTExploreDirector::OptionalFightEnded(bool bWon, bool bRefused, bool bBossScripted)
{
	if (bOptionalInPlayFighting)
	{
		// A fight begun at its mark (TryOptionalInteract).
		bOptionalInPlayFighting = false;
		if (OptionalInPlayArena < 0 || static_cast<size_t>(OptionalInPlayArena) >= OptionalArenas.size())
		{
			return;
		}
		const ftcore::OptionalArena& A = OptionalArenas[static_cast<size_t>(OptionalInPlayArena)];
		const ftcore::OptionalFight& F = OptionalFights.fights[static_cast<size_t>(A.fightIndex)];
		const ftcore::OptionalEnd End = ftcore::optionalFightEnd(!bRefused, bBossScripted, bWon);
		if (End == ftcore::OptionalEnd::Beaten)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("OptionalFight: fight %s in arena %s: boss %s BEATEN in play; its mark goes and it never begins again."),
				UTF8_TO_TCHAR(A.fight.c_str()), UTF8_TO_TCHAR(A.arena.c_str()), UTF8_TO_TCHAR(F.boss.c_str()));
			MarkOptionalBeaten(A);
		}
		else
		{
			bOptionalSetBackDue = true;
			UE_LOG(LogForgottenThird, Warning, TEXT("OptionalFight: fight %s in arena %s: boss %s %s in play; the lead is set back at its mark."),
				UTF8_TO_TCHAR(A.fight.c_str()), UTF8_TO_TCHAR(A.arena.c_str()), UTF8_TO_TCHAR(F.boss.c_str()), UTF8_TO_TCHAR(ftcore::optionalEndName(End)));
		}
		return;
	}
	if (!bOptionalRun || !bOptionalFighting || OptionalNext >= static_cast<int32>(OptionalOrder.size()))
	{
		return;
	}
	bOptionalFighting = false;
	const ftcore::OptionalArena& A = OptionalArenas[OptionalOrder[static_cast<size_t>(OptionalNext)]];
	const ftcore::OptionalFight& F = OptionalFights.fights[static_cast<size_t>(A.fightIndex)];
	OptionalWait = kOptionalBetween;
	const ftcore::OptionalEnd End = ftcore::optionalFightEnd(!bRefused, bBossScripted, bWon);
	if (End == ftcore::OptionalEnd::Beaten)
	{
		++OptionalWon;
		UE_LOG(LogForgottenThird, Display, TEXT("OptionalFight: fight %s in arena %s: boss %s BEATEN on try %d (%d of %d on this map)."),
			UTF8_TO_TCHAR(A.fight.c_str()), UTF8_TO_TCHAR(A.arena.c_str()), UTF8_TO_TCHAR(F.boss.c_str()), OptionalTry, OptionalNext + 1,
			static_cast<int32>(OptionalOrder.size()));
		if (bOptionalMarkRun)
		{
			// In play it is now on the beaten list: its mark goes, and a press there must begin nothing.
			MarkOptionalBeaten(A);
			OptionalMarkPhase = 2;
			bOptionalPlaced = false;
			return;
		}
	}
	else if (End == ftcore::OptionalEnd::Lost && OptionalTry < kOptionalTries)
	{
		// Fought again from the arena floor's middle: the lead comes back where its figure fell, which may be the ring's edge.
		// In the mark run: set at the mark and pressed again.
		OptionalMarkPhase = bOptionalMarkRun ? 1 : OptionalMarkPhase;
		UE_LOG(LogForgottenThird, Warning, TEXT("OptionalFight: fight %s in arena %s lost on try %d of %d; it is fought again."),
			UTF8_TO_TCHAR(A.fight.c_str()), UTF8_TO_TCHAR(A.arena.c_str()), OptionalTry, kOptionalTries);
		bOptionalPlaced = false;
		return;
	}
	else
	{
		++OptionalFailed;
		UE_LOG(LogForgottenThird, Error, TEXT("OptionalFight: fight %s in arena %s: boss %s %s%s."), UTF8_TO_TCHAR(A.fight.c_str()),
			UTF8_TO_TCHAR(A.arena.c_str()), UTF8_TO_TCHAR(F.boss.c_str()), UTF8_TO_TCHAR(ftcore::optionalEndName(End)),
			End == ftcore::OptionalEnd::Lost ? TEXT(" on every try (GAVE UP)") : TEXT(""));
	}
	++OptionalNext;
	OptionalTry = 0;
	OptionalMarkPhase = 0;
	bOptionalPlaced = false;
}

void AFTExploreDirector::EndOptionalRun()
{
	bOptionalRun = false;
	const int32 Count = static_cast<int32>(OptionalOrder.size());
	const FString Map = UGameplayStatics::GetCurrentLevelName(this, true);
	const int32 Status = ftcore::optionalRunStatus(Count, OptionalWon);
	if (Status == 0)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("OptionalFight: %s: %d of %d optional bosses beaten."), *Map, OptionalWon, Count);
	}
	else
	{
		UE_LOG(LogForgottenThird, Error, TEXT("OptionalFight: %s: %d of %d optional bosses beaten (%d not)."), *Map, OptionalWon, Count, Count - OptionalWon);
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("ArenaAutoPlay")))
	{
		FPlatformMisc::RequestExitWithStatus(false, static_cast<uint8>(Status), TEXT("OptionalFight"));
	}
}

void AFTExploreDirector::FieldFightEnded(bool bWon, bool bRefused)
{
	bPatrolFighting = false;
	if (!bPatrol)
	{
		return;
	}
	if (!bWon && !bRefused)
	{
		++PatrolLosses;
	}
	// An unattended run that keeps losing gives up the fight (an error), so the run goes on to the step's end.
	const bool bGiveUp = !bWon && !bRefused && bAutoPlay && PatrolLosses >= 3;
	if (bWon || bRefused || bGiveUp)
	{
		bPatrolBeaten = true;
		Patrol.defeat(0);
		if (PatrolActor)
		{
			PatrolActor->Destroy();
			PatrolActor = nullptr;
		}
		if (bWon)
		{
			SetBanner(TEXT("Patrol beaten"));
			UE_LOG(LogForgottenThird, Display, TEXT("Patrol: won on fight %d; the guard is gone and the way to the marker is open."), PatrolFights);
			// A won patrol pays its kinds (ftcore/ArenaRewards.h). A step played again lays its patrol again, and it pays again.
			UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
			UFTStorySubsystem* Story = GI ? GI->GetSubsystem<UFTStorySubsystem>() : nullptr;
			if (Story)
			{
				const ftcore::Reward Reward = ftcore::patrolWinReward(GI->GetRoster(), PatrolRow);
				UE_LOG(LogForgottenThird, Display, TEXT("Patrol: the win pays %d xp and %d gold."), Reward.xp, Reward.gold);
				Story->AwardBattle(Reward);
			}
		}
		else
		{
			UE_LOG(LogForgottenThird, Error, TEXT("Patrol: %s; the way to the marker is opened without a win."),
				bRefused ? TEXT("no fight could be built for the patrol") : TEXT("the unattended run lost the patrol's fight 3 times (GAVE UP)"));
		}
		return;
	}
	// Lost: the guard goes back to its route and waits a moment before it can catch the lead again.
	PatrolChase = 0.f;
	Patrol.reset(0);
	Patrol.holdOff(ftcore::demo::kGuardHoldOffSeconds);
	if (PatrolActor)
	{
		PatrolActor->SetActorHiddenInGame(false);
	}
	SetBanner(TEXT("The patrol holds the way"));
	UE_LOG(LogForgottenThird, Display, TEXT("Patrol: lost fight %d; the guard goes back to its route."), PatrolFights);
}

void AFTExploreDirector::TickSetPiece(AFTExploreCharacter& Player, float DeltaSeconds)
{
	if (!bPieceLaid)
	{
		// After the lead is set down at the step's start (the spawn moves it on the first tick).
		if (!bWorldSpawnPending && FieldElapsed >= 0.5f)
		{
			LayOutSetPiece(Player);
		}
		return;
	}
	if (bStoryReturning || bPieceGaveUp)
	{
		return;
	}
	const UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
	const FString Scene = GI ? GI->StoryCarry.Scene : FString();
	const int32 Beat = GI ? GI->StoryCarry.Beat : -1;
	const int32 Step = GI ? GI->StoryCarry.Step : -1;
	const FString Kind = UTF8_TO_TCHAR(ftcore::setPieceKindName(PieceRow.kind));
	const bool bRides = ftcore::setPieceRides(PieceRow.kind);
	if (bPieceEnding)
	{
		// The goal reached in a vehicle: to a stop, and out of it, before the story goes on.
		PieceEndWait += DeltaSeconds;
		if (!PieceVan || !PieceVan->IsAboard(&Player))
		{
			UE_LOG(LogForgottenThird, Display, TEXT("SetPiece: %s beat %d step %d %s: the lead is out after %.1f s."), *Scene, Beat, Step, *Kind, PieceEndWait);
			EndSetPiece();
		}
		else if (bAutoPlay && PieceEndWait >= kPieceSeatedGiveUp)
		{
			// An unattended run never stands still on a ride it can't leave: logged, and the story goes on.
			UE_LOG(LogForgottenThird, Error, TEXT("SetPiece: %s beat %d step %d %s: the lead is still seated %.0f s after its end; the set piece ends with the lead aboard."),
				*Scene, Beat, Step, *Kind, PieceEndWait);
			EndSetPiece();
		}
		else if (PieceEndWait >= 15.f && PieceEndWait - DeltaSeconds < 15.f)
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("SetPiece: %s beat %d step %d %s: the lead is still seated %.0f s after the goal (%.0f km/h); waiting for a clear door."),
				*Scene, Beat, Step, *Kind, PieceEndWait, PieceVan->SpeedKmh());
		}
		return;
	}
	// The unattended run gives up as the walk's pilot does: logged, and the run ends when it was asked to; else the set
	// piece ends (a ride lets the lead out first, as at its goal) and the story goes on.
	const float GiveUpAfter = FMath::Max(180.f, PieceRow.seconds * 6.f);
	if (bAutoPlay && FieldElapsed > GiveUpAfter)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("SetPiece: %s beat %d step %d %s GAVE UP after %.0f s: %s, best %.0f m of %.0f along, try %d."), *Scene, Beat, Step,
			*Kind, FieldElapsed, bRides && PieceVan && !PieceVan->IsAboard(&Player) ? TEXT("never seated") : TEXT("its goal not reached"), PieceRun.bestAlong(),
			PieceCourse.distance, PieceRun.tries());
		if (bQuitOnComplete)
		{
			bPieceGaveUp = true;
			FPlatformMisc::RequestExit(false, TEXT("ExploreDemo"));
		}
		else if (bRides && PieceVan && PieceVan->IsAboard(&Player))
		{
			bPieceEnding = true;
			PieceEndWait = 0.f;
			PieceVan->RequestSetPieceExit();
		}
		else
		{
			EndSetPiece();
		}
		return;
	}
	ftcore::SetPieceSample Sample;
	if (bRides)
	{
		if (!PieceVan)
		{
			return;
		}
		if (!PieceVan->IsAboard(&Player))
		{
			// Into the driver's seat: the lead is set at the door and gets in (the followers walk to theirs).
			PieceBoardWait -= DeltaSeconds;
			if (PieceBoardWait <= 0.f)
			{
				PieceBoardWait = 0.5f;
				const UCapsuleComponent* Capsule = Player.GetCapsuleComponent();
				Player.SetActorLocation(PieceVan->DriverDoorPoint() + FVector(0.0, 0.0, (Capsule ? Capsule->GetScaledCapsuleHalfHeight() : 90.0) + 5.0), false,
					nullptr, ETeleportType::TeleportPhysics);
				if (!PieceVan->TryEnter(&Player) && !bPieceBoardLogged)
				{
					bPieceBoardLogged = true;
					UE_LOG(LogForgottenThird, Warning, TEXT("SetPiece: %s beat %d step %d: the lead can't get into the %s yet; trying again."), *Scene, Beat, Step,
						*FT::ToFString(PieceRow.vehicle));
				}
			}
			return;
		}
		LaySetPieceWater(); // once, with the lead seated (dry in the vehicle whatever the level)
		const FVector At = PieceVan->GetActorLocation();
		Sample.at = {static_cast<float>(At.X / 100.0), static_cast<float>(At.Y / 100.0)};
		Sample.inMode = PieceVan->IsDriving();
	}
	else
	{
		Sample.at = ToGround(Player.GetActorLocation());
		Sample.inMode = Player.IsSwimming();
		if (bAutoPlay)
		{
			// Straight at the goal: the swim's course is open water (the walk pilot's navmesh and stall rule don't apply).
			const FVector2D To(PieceCourse.goal.x - Sample.at.x, PieceCourse.goal.y - Sample.at.y);
			const FVector2D Dir = To.GetSafeNormal();
			Player.AddMovementInput(FVector(Dir.X, Dir.Y, 0.0), 1.f);
		}
	}
	PieceLogAge += DeltaSeconds;
	if (PieceLogAge >= 10.f)
	{
		PieceLogAge = 0.f;
		UE_LOG(LogForgottenThird, Display, TEXT("SetPiece: %s beat %d step %d %s at %.0f m of %.0f after %.1f s (%s%s)."), *Scene, Beat, Step, *Kind,
			ftcore::setPieceAlong(PieceCourse, Sample.at), PieceCourse.distance, PieceRun.time(), Sample.inMode ? TEXT("in its mode") : TEXT("out of its mode"),
			PieceVan ? *FString::Printf(TEXT(", %.0f km/h%s"), PieceVan->SpeedKmh(), PieceVan->IsLatched() ? TEXT(" on the guide") : TEXT("")) : TEXT(""));
	}
	switch (PieceRun.tick(Sample, DeltaSeconds))
	{
	case ftcore::SetPieceEvent::Reached:
		UE_LOG(LogForgottenThird, Display, TEXT("SetPiece: %s beat %d step %d %s reaches its goal after %.1f m %s and %.1f m out of it, %.1f s, try %d."), *Scene,
			Beat, Step, *Kind, PieceRun.modeMetres(), bRides ? TEXT("seated") : TEXT("swimming"), PieceRun.otherMetres(), PieceRun.time(), PieceRun.tries());
		if (bRides && PieceVan)
		{
			bPieceEnding = true;
			PieceEndWait = 0.f;
			PieceVan->RequestSetPieceExit();
		}
		else
		{
			EndSetPiece();
		}
		break;
	case ftcore::SetPieceEvent::TimedOut:
		UE_LOG(LogForgottenThird, Display, TEXT("SetPiece: %s beat %d step %d %s runs out of time at %.1f s, %.0f m along; again from the start (try %d)."), *Scene,
			Beat, Step, *Kind, PieceRun.time(), PieceRun.bestAlong(), PieceRun.tries() + 1);
		PieceRun.restart();
		if (PieceVan)
		{
			PieceVan->RestartSetPiece();
		}
		else
		{
			Player.SetActorLocation(FVector(PieceCourse.start.x * 100.0, PieceCourse.start.y * 100.0, Player.GetActorLocation().Z), false, nullptr,
				ETeleportType::TeleportPhysics);
		}
		break;
	case ftcore::SetPieceEvent::None:
		break;
	}
}
void AFTExploreDirector::ReturnToStory()
{
	UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
	if (bStoryReturning || !GI || !GI->StoryCarry.bValid)
	{
		return;
	}
	bStoryReturning = true;
	GI->StoryCarry.bDone = true;
	GI->StoryCarry.bWon = true;
	if (const AFTExploreCharacter* Lead = GetPlayerCharacter())
	{
		NoteGoalFloor(*Lead, TEXT("done"), FieldGoalFloor);
	}
	UE_LOG(LogForgottenThird, Display, TEXT("ExploreDemo: field step done at %s beat %d step %d after %.1f s."), *GI->StoryCarry.Scene, GI->StoryCarry.Beat, GI->StoryCarry.Step, FieldElapsed);
	// Row 2.15's field lines: the lead walked the step (field movement) and the party kept with it (party follow).
	UE_LOG(LogForgottenThird, Display, TEXT("Party: over the step the lead walked %.1f m; follower 0 kept within %.1f m of the lead (%d frames seen, %d following)."),
		StepLeadWalkedCm / 100.0, StepFollowMaxCm / 100.0, StepFollowFrames, Followers.Num());
	// Each follower's own: the gap a player could see (the party let go, it not hidden; never skipped for its own holds),
	// the raw gap beside it, the frames skipped by cause, and each figure's worst frame (engine metres, the step's time).
	for (int32 I = 0; I < FMath::Min(Followers.Num(), kStepFollowNotes); ++I)
	{
		const FFTStepFollowNote& Note = StepFollowNotes[I];
		const FString Who = Followers[I] ? Followers[I]->GetWaterName() : FString(TEXT("none"));
		UE_LOG(LogForgottenThird, Display, TEXT("Party: follower %d (%s) kept within %.1f m of the lead shown and let go (%d of %d frames; skipped %d held, %d hidden); %.1f m over every frame."),
			I, *Who, FMath::Max(Note.ShownMaxCm, 0.0) / 100.0, Note.Frames - Note.SkippedHeld - Note.SkippedHidden, Note.Frames, Note.SkippedHeld,
			Note.SkippedHidden, FMath::Max(Note.RawMaxCm, 0.0) / 100.0);
		if (Note.ShownMaxCm >= 0.0)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("Party: follower %d's worst shown frame at %.2f s: the lead at (%.2f, %.2f, %.2f) m, it at (%.2f, %.2f, %.2f) m."),
				I, Note.ShownAt, Note.ShownLead.X / 100.0, Note.ShownLead.Y / 100.0, Note.ShownLead.Z / 100.0,
				Note.ShownFollower.X / 100.0, Note.ShownFollower.Y / 100.0, Note.ShownFollower.Z / 100.0);
		}
		if (Note.RawMaxCm >= 0.0)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("Party: follower %d's worst frame of all at %.2f s: the lead at (%.2f, %.2f, %.2f) m, it at (%.2f, %.2f, %.2f) m; the party %s, it %s."),
				I, Note.RawAt, Note.RawLead.X / 100.0, Note.RawLead.Y / 100.0, Note.RawLead.Z / 100.0,
				Note.RawFollower.X / 100.0, Note.RawFollower.Y / 100.0, Note.RawFollower.Z / 100.0,
				Note.bRawHeld ? TEXT("held") : TEXT("let go"), Note.bRawHidden ? TEXT("hidden") : TEXT("shown"));
		}
	}
	// The beat's next step plays on this map when it can (a field step, or a CG step around the lead).
	if (FTStep::ContinueHere(this))
	{
		if (GoalSpot)
		{
			GoalSpot->SetActorHiddenInGame(true);
		}
		return;
	}
	SetBanner(TEXT("Back to the story"));
	FTimerHandle Timer;
	GetWorldTimerManager().SetTimer(Timer, this, &AFTExploreDirector::OpenStoryMap, 0.8f, false);
}

void AFTExploreDirector::OpenStoryMap()
{
	const UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
	if (GI && GI->StoryCarry.bValid)
	{
		UGameplayStatics::SetGlobalTimeDilation(this, 1.f);
		FTStep::OpenMap(this, GI->StoryCarry.ReturnMap);
	}
}

bool AFTExploreDirector::MeasuredStartFloor(const FVector& StartCm, double& OutFloorCm) const
{
	// The floor the last scene-start set-down found, when it was for this start (within half a metre across) and lies
	// within the set-down's own reach of its z (ftcore::startFloorPick's kStartFloorAbove over, kStartFloorBelow under).
	if (!bStartFloorFound || FVector2D::Distance(StartFloorAt, FVector2D(StartCm.X, StartCm.Y)) > 50.0)
	{
		return false;
	}
	const double Gap = StartCm.Z - StartFloorCm;
	if (Gap < -ftcore::kStartFloorAbove * 100.0 - 1.0 || Gap > ftcore::kStartFloorBelow * 100.0 + 1.0)
	{
		return false;
	}
	OutFloorCm = StartFloorCm;
	return true;
}

void AFTExploreDirector::StartStepHere()
{
	// The autopilot starts afresh, and the lead walks on from where it stands: no move to the
	// district's spawn.
	PilotTarget = -1;
	PilotBestDist = 0.f;
	PilotStuck = 0.f;
	PilotStall = 0.f;
	PilotPath.Reset();
	PilotPathTarget = -1;
	PilotPathNext = -1;
	PilotPathRefreshAt = 0.0;
	bStoryReturning = false;
	bStepCarry = false;
	PendingHost = EFTStepHost::None;
	// The step's own start on this map, when it has one, is what BeginStoryWalk queues now (PlaceInDistrict): the set-down
	// is taken only when the lead stands away from it (ftcore::inPlaceSetDown), and then the party comes along (the Tick's
	// set-down, bInPlaceSetDown). Otherwise the lead walks on from where it stands.
	bWorldSpawnPending = false;
	bWorldSpawnFromStart = false;
	bInPlaceSetDown = false;
	BeginStoryWalk();
	const bool bHasStart = bWorldSpawnPending && bWorldSpawnFromStart;
	const AFTExploreCharacter* Lead = GetPlayerCharacter();
	const FVector LeadAt = Lead ? Lead->GetActorLocation() : FVector::ZeroVector;
	const double FeetCm = Lead ? LeadAt.Z - Lead->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 0.0;
	const double Dx = (WorldSpawn.X - LeadAt.X) / 100.0;
	const double Dy = (WorldSpawn.Y - LeadAt.Y) / 100.0;
	const double Dz = (FeetCm - WorldSpawn.Z) / 100.0;
	bInPlaceSetDown = Lead && ftcore::inPlaceSetDown(bHasStart, Dx, Dy, Dz);
	if (!bInPlaceSetDown)
	{
		bWorldSpawnPending = false;
		bWorldSpawnFromStart = false;
	}
	if (const UFTGameInstance* StepGI = GetGameInstance<UFTGameInstance>())
	{
		const double Across = FMath::Sqrt(Dx * Dx + Dy * Dy);
		if (!bHasStart || !Lead)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("ExploreDemo: the field step at %s beat %d step %d in place: not set down, no start of its own on this map; the lead walks on from where it stands."),
				*StepGI->StoryCarry.Scene, StepGI->StoryCarry.Beat, StepGI->StoryCarry.Step);
		}
		else
		{
			UE_LOG(LogForgottenThird, Display, TEXT("ExploreDemo: the field step at %s beat %d step %d in place: %s, the lead %.1f m across from its start and its feet %+.2f m off the start's height (the reach %.0f m across, %.1f m over to %.1f m under)."),
				*StepGI->StoryCarry.Scene, StepGI->StoryCarry.Beat, StepGI->StoryCarry.Step, bInPlaceSetDown ? TEXT("set down at it") : TEXT("not set down, within reach"),
				Across, Dz, ftcore::kInPlaceReach, ftcore::kStartFloorAbove, ftcore::kStartFloorBelow);
		}
	}
	bFieldReached = false;
	if (GoalSpot)
	{
		GoalSpot->SetFocused(false);
	}
}

void AFTExploreDirector::NoteGoalFloor(const AFTExploreCharacter& Lead, const TCHAR* How, const TOptional<double>& GoalFloorCm) const
{
	// The lead's feet from its capsule's own half-height (not GetSimpleCollisionHalfHeight, which reads every component's
	// bounds while the actor's collision is off); the flat test beside the floor's, so the two causes stay apart.
	const UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
	const FString Scene = GI ? GI->StoryCarry.Scene : FString(TEXT("?"));
	const int32 Beat = GI ? GI->StoryCarry.Beat : -1;
	const int32 Step = GI ? GI->StoryCarry.Step : -1;
	const FVector At = Lead.GetActorLocation();
	const double Feet = (At.Z - Lead.GetCapsuleComponent()->GetScaledCapsuleHalfHeight()) / 100.0;
	const FVector2D Facing = Lead.GetFacing2D();
	const ftcore::Vec2 Face{static_cast<float>(Facing.X), static_cast<float>(Facing.Y)};
	const bool bFlat = ftcore::demo::fieldGoalInReach(ToGround(At), Face, FieldGoal);
	if (!GoalFloorCm.IsSet())
	{
		UE_LOG(LogForgottenThird, Display, TEXT("ExploreDemo: the goal's floor at %s beat %d step %d (%s): no floor of its own%s; the lead's feet at %.2f m, flat reach %d."),
			*Scene, Beat, Step, How, bGoalFellBack ? TEXT(" (it fell back to the marker ahead)") : TEXT(""), Feet, bFlat ? 1 : 0);
		return;
	}
	const double Floor = GoalFloorCm.GetValue() / 100.0;
	const bool bOnFloor = ftcore::demo::fieldGoalInReachOnFloor(ToGround(At), Face, FieldGoal, Feet, true, Floor);
	UE_LOG(LogForgottenThird, Display, TEXT("ExploreDemo: the goal's floor at %s beat %d step %d (%s): the lead's feet at %.2f m, the goal's floor %.2f m, the feet %+.2f m off it; flat reach %d: %s."),
		*Scene, Beat, Step, How, Feet, Floor, Feet - Floor, bFlat ? 1 : 0, bOnFloor ? TEXT("on the goal floor") : TEXT("would refuse"));
}

void AFTExploreDirector::Interact()
{
	if (Overworld)
	{
		const AFTExploreCharacter* Player = GetPlayerCharacter();
		const int32 Node = Player ? Overworld->nodeAt(ToGround(Player->GetActorLocation())) : -1;
		if (Node < 0 || bEntering)
		{
			return;
		}
		if (bHop ? Node == Hop.to : ((OpenWorlds >> Node) & 1u) != 0)
		{
			EnterWorld(Node);
		}
		else if (!bHop)
		{
			SetNotice(FString::Printf(TEXT("%s  closed"), *WorldName(Node)));
		}
		return;
	}
	if (bStoryWalk)
	{
		if (bPatrolFighting || bOptionalInPlayFighting)
		{
			return; // the press is the fight's (a patrol's, or an optional one begun at its mark)
		}
		// A door, stair or platform of the -Links tables in reach (or the open stop list) takes the press first.
		UFTMapLinkSubsystem* MapLinks = GetGameInstance() ? GetGameInstance()->GetSubsystem<UFTMapLinkSubsystem>() : nullptr;
		const AFTExploreCharacter* Player = GetPlayerCharacter();
		if (MapLinks && Player && MapLinks->TryUse(*this, Player->GetActorLocation()))
		{
			return;
		}
		// Then an optional fight's mark in reach (TickOptionalInPlay shows them).
		if (Player && TryOptionalInteract(*Player) >= 0)
		{
			return;
		}
		if (ftcore::demo::fieldStepUsable(bFieldReached, FieldElapsed))
		{
			ReturnToStory();
		}
		return;
	}
	if (Focus < 0 && !bComplete)
	{
		// A spot in reach off to the side: turn on the spot to face it, then use it (TickFace).
		if (const AFTExploreCharacter* Player = GetPlayerCharacter())
		{
			const int32 Near = Exploration.focus(ToGround(Player->GetActorLocation()), {});
			if (Near >= 0)
			{
				FaceTarget = Near;
			}
		}
		return;
	}
	if (Focus < 0 || bComplete)
	{
		return;
	}
	const int32 Id = Focus;
	const ftcore::InteractKind Kind = Exploration.item(Id).kind;
	const ftcore::InteractResult Result = Exploration.interact(Id);
	if (Result == ftcore::InteractResult::Locked)
	{
		SetNotice(LockedText[Id]);
		return;
	}
	if (Result != ftcore::InteractResult::Used)
	{
		return;
	}
	if (AFTExploreSpot* Spot = GetSpot(Id))
	{
		Spot->MarkUsed(false);
	}
	const int32 Objective = Exploration.item(Id).objective;
	UpdateObjectiveText(Objective);
	switch (Kind)
	{
	case ftcore::InteractKind::Talk:
		SetNotice(TEXT("Talked to Duy"));
		break;
	case ftcore::InteractKind::Pickup:
		SetNotice(FString::Printf(TEXT("Light shard  %d/%d"), Exploration.progress(Objective), Exploration.required(Objective)));
		break;
	case ftcore::InteractKind::Gate:
		SetNotice(TEXT("The gate opens"));
		break;
	default:
		break;
	}
	UE_LOG(LogForgottenThird, Display, TEXT("ExploreDemo: used spot %d after %.1f s."), Id, Now() - StartTime);
	Focus = -1;
	CheckComplete();
}

void AFTExploreDirector::StartEncounter(int32 Id)
{
	PendingEncounter = Id;
	SetBanner(TEXT("Ambush!"));
	UE_LOG(LogForgottenThird, Display, TEXT("ExploreDemo: ambush at spot %d after %.1f s."), Id, Now() - StartTime);
	FTimerHandle Timer;
	GetWorldTimerManager().SetTimer(Timer, this, &AFTExploreDirector::OpenBattle, kEncounterDelay, false);
}

void AFTExploreDirector::StartGuardFight(int32 Id)
{
	PendingGuard = Id;
	SetBanner(TEXT("Caught!"));
	UE_LOG(LogForgottenThird, Display, TEXT("ExploreDemo: guard %d caught you after %.1f s."), Id, Now() - StartTime);
	FTimerHandle Timer;
	GetWorldTimerManager().SetTimer(Timer, this, &AFTExploreDirector::OpenBattle, kEncounterDelay, false);
}

void AFTExploreDirector::OpenBattle()
{
	UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
	if (!GI)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("ExploreDemo: the game instance isn't UFTGameInstance, so the fight can't return here."));
		return;
	}
	FFTExploreCarry& Carry = GI->ExploreCarry;
	Carry.bValid = true;
	Carry.ReturnMap = UGameplayStatics::GetCurrentLevelName(this, true);
	Carry.State = Exploration.save();
	Carry.Encounter = PendingEncounter;
	Carry.Guard = PendingGuard;
	Carry.Guards = Guards.save();
	Carry.bWon = false;
	Carry.Seconds = Now() - StartTime;
	if (const AFTExploreCharacter* Player = GetPlayerCharacter())
	{
		Carry.Location = Player->GetActorLocation();
		Carry.Rotation = Player->GetActorRotation();
	}
	bBattleOpening = true;
	FTStep::OpenMap(this, BattleMap.ToString());
}

void AFTExploreDirector::EndStartCheckForFight()
{
	if (!StartFloorWait.waiting())
	{
		return;
	}
	StartFloorWait.end();
	if (AFTExploreCharacter* Lead = StartFloorLead.Get())
	{
		Lead->OnCharacterMovementUpdated.RemoveDynamic(this, &AFTExploreDirector::OnStartSetDownMoved);
		Lead->SetStartCheckHold(false);
	}
	StartFloorLead.Reset();
	UE_LOG(LogForgottenThird, Display, TEXT("World %s: scene %s's start: the set-down went straight into a fight; the feet are not measured."), *WorldId,
		*WorldSpawnScene);
}

void AFTExploreDirector::CheckComplete()
{
	if (bComplete || !Exploration.allDone())
	{
		return;
	}
	bComplete = true;
	SetBanner(TEXT("Demo complete"));
	UE_LOG(LogForgottenThird, Display, TEXT("ExploreDemo: COMPLETE after %.1f s."), Now() - StartTime);
	if (bQuitOnComplete)
	{
		FPlatformMisc::RequestExit(false, TEXT("ExploreDemo"));
	}
}

void AFTExploreDirector::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bOptionalRun && bOptionalFighting)
	{
		// The fighter holds the controller while an optional fight plays, so there is no explore character: the cap
		// is kept here, ahead of it.
		TickOptionalClock(DeltaSeconds);
		return;
	}
	AFTExploreCharacter* Player = GetPlayerCharacter();
	if (!Player)
	{
		return;
	}
	if (bRestorePending)
	{
		if (const UFTGameInstance* GI = GetGameInstance<UFTGameInstance>())
		{
			Player->SetActorLocationAndRotation(GI->ExploreCarry.Location, GI->ExploreCarry.Rotation, false, nullptr, ETeleportType::TeleportPhysics);
			SnapExploreBoomLag(*Player);
		}
		bRestorePending = false;
		CheckComplete();
	}
	if (bWorldSpawnPending)
	{
		bWorldSpawnPending = false;
		bool bStartSetDown = false;
		if (bWorldSpawnFromStart)
		{
			// A scene's start: the floor under it, by a trace down from kStartFloorAbove over it to kStartFloorBelow under it
			// (ftcore::startFloorPick), so a start over its floor sets the lead on it rather than dropping it.
			bWorldSpawnFromStart = false;
			bStartFloorFound = false;
			FHitResult Down;
			FCollisionQueryParams Params(SCENE_QUERY_STAT(FTStartFloor), false, Player);
			const FVector Under(WorldSpawn.X, WorldSpawn.Y, WorldSpawn.Z - ftcore::kStartFloorBelow * 100.0);
			bool bHit = GetWorld()->LineTraceSingleByChannel(Down, FVector(WorldSpawn.X, WorldSpawn.Y, WorldSpawn.Z + ftcore::kStartFloorAbove * 100.0),
				Under, ECC_Visibility, Params);
			if (bHit && Down.bStartPenetrating)
			{
				// The trace began inside something over the start: from the start itself instead.
				bHit = GetWorld()->LineTraceSingleByChannel(Down, WorldSpawn, Under, ECC_Visibility, Params) && !Down.bStartPenetrating;
			}
			const ftcore::StartFloor Pick = ftcore::startFloorPick(WorldSpawn.Z / 100.0, bHit, bHit ? Down.ImpactPoint.Z / 100.0 : 0.0);
			if (Pick.found)
			{
				UE_LOG(LogForgottenThird, Display, TEXT("World %s: scene %s's start set down: its floor at %.2f m, the start %.2f m over it (trace %.1f m over to %.1f m under)."),
					*WorldId, *WorldSpawnScene, Pick.feet, Pick.gap, ftcore::kStartFloorAbove, ftcore::kStartFloorBelow);
				// The check waits for the lead's movement to tick once after this set-down (it ticks in its own tick function,
				// CharacterMovementComponent.cpp:3109 broadcasts OnCharacterMovementUpdated at the end of PerformMovement), then
				// runs at the director's next tick, below.
				if (AFTExploreCharacter* Prev = StartFloorLead.Get())
				{
					Prev->OnCharacterMovementUpdated.RemoveDynamic(this, &AFTExploreDirector::OnStartSetDownMoved);
					Prev->SetStartCheckHold(false);
				}
				StartFloorLead = Player;
				StartFloorWait.begin(GetWorld()->GetTimeSeconds(), 2.0);
				StartFloorCm = Pick.feet * 100.0;
				bStartFloorFound = true;
				StartFloorAt = FVector2D(WorldSpawn.X, WorldSpawn.Y);
				Player->OnCharacterMovementUpdated.AddUniqueDynamic(this, &AFTExploreDirector::OnStartSetDownMoved);
				// No movement input until the check has read (the autopilot's first steps would be measured as the set-down's).
				Player->SetStartCheckHold(true);
				bStartSetDown = true;
			}
			else
			{
				// No floor in reach: a start in the water is set down at the water's surface (swimming takes it from there;
				// no feet check). Anywhere else that is a fault.
				const UFTWaterSubsystem* StartWater = GetWorld()->GetSubsystem<UFTWaterSubsystem>();
				float Surface = 0.f;
				if (StartWater && StartWater->HasBodies()
					&& StartWater->Bodies().surfaceHeight(ToGround(WorldSpawn), StartWater->WaterTime(), Surface))
				{
					bStartInWater = true;
					StartSurfaceCm = static_cast<double>(Surface) * 100.0;
					UE_LOG(LogForgottenThird, Display, TEXT("World %s: scene %s's start set down in the water: its surface at %.2f m, the start %.2f m over it (no floor from %.1f m over it to %.1f m under)."),
						*WorldId, *WorldSpawnScene, Surface, WorldSpawn.Z / 100.0 - Surface, ftcore::kStartFloorAbove, ftcore::kStartFloorBelow);
				}
				else
				{
					UE_LOG(LogForgottenThird, Error, TEXT("World %s: FAULT: scene %s's start at %.2f m has no floor from %.1f m over it to %.1f m under; set down at the start as given."),
						*WorldId, *WorldSpawnScene, WorldSpawn.Z / 100.0, ftcore::kStartFloorAbove, ftcore::kStartFloorBelow);
				}
			}
			// In the water: the capsule's middle at the surface, so the swim takes it (the placing below adds the half height).
			WorldSpawn.Z = bStartInWater ? StartSurfaceCm - Player->GetSimpleCollisionHalfHeight() - 2.0 : Pick.feet * 100.0;
			bStartInWater = false;
		}
		// Set down on the district's floor on a big world's ground; on a flat map the lead keeps its height.
		const double Z = bWorldSpawnOnFloor ? WorldSpawn.Z + Player->GetSimpleCollisionHalfHeight() + 2.0 : Player->GetActorLocation().Z;
		const FVector At(WorldSpawn.X, WorldSpawn.Y, Z);
		Player->SetActorLocationAndRotation(At, WorldSpawnRotation, false, nullptr, ETeleportType::TeleportPhysics);
		SnapExploreBoomLag(*Player);
		if (UCharacterMovementComponent* Move = bStartSetDown ? Player->GetCharacterMovement() : nullptr)
		{
			// Set down 2 cm over the floor found, inside the walking floor reach (MAX_FLOOR_DIST, 2.4 cm): a lead left
			// falling from before the set-down walks from it, so its first movement tick finds that floor (or falls, if
			// the capsule has none there) rather than taking several ticks to fall the 2 cm.
			if (Move->IsFalling())
			{
				Move->SetMovementMode(MOVE_Walking);
			}
		}
		if (AController* Controller = Player->GetController())
		{
			Controller->SetControlRotation(WorldSpawnRotation);
		}
		if (bWorldSpawnOnFloor)
		{
			FloorLogAt = GetWorld()->GetTimeSeconds() + 1.0;
		}
		if (bInPlaceSetDown)
		{
			// An in-place field step's set-down (StartStepHere): the party comes with the lead, as at a scene start's own
			// set-down (OnLeadLeftRide): spawned at the lead where it now stands, each slot from a fresh trail behind its
			// facing, and placed once.
			bInPlaceSetDown = false;
			RespawnFollowers(*Player);
			// The autopilot starts afresh from the new spot: no path, target, stuck or best-distance mark from where the lead
			// stood before the set-down (StartStepHere cleared them too; this Tick's walk runs after this block).
			PilotTarget = -1;
			PilotBestDist = 0.f;
			PilotStuck = 0.f;
			PilotStall = 0.f;
			PilotPath.Reset();
			PilotPathTarget = -1;
			PilotPathNext = -1;
			PilotPathRefreshAt = 0.0;
			bPilotGaveUp = false;
			FString Where;
			for (int32 I = 0; I < Followers.Num(); ++I)
			{
				if (const AFTPartyFollower* Follower = Followers[I])
				{
					const FVector F = Follower->GetActorLocation();
					Where += FString::Printf(TEXT("; follower %d at (%.2f, %.2f, %.2f) m, %.1f m from the lead"), I, F.X / 100.0, F.Y / 100.0, F.Z / 100.0,
						FVector::Dist2D(F, At) / 100.0);
				}
			}
			UE_LOG(LogForgottenThird, Display, TEXT("ExploreDemo: the in-place set-down took the party with the lead at (%.2f, %.2f, %.2f) m: %d followers%s."),
				At.X / 100.0, At.Y / 100.0, At.Z / 100.0, Followers.Num(), *Where);
		}
	}
	if (StartFloorWait.due(GetWorld()->GetTimeSeconds()))
	{
		// The set-down held: at the director's first tick after the lead's movement ticked once since it, the movement's mode
		// and the feet against the floor the trace found (on the floor and near 0 when it lands; falling when it drops).
		StartFloorWait.end();
		AFTExploreCharacter* Lead = StartFloorLead.Get();
		if (Lead)
		{
			Lead->OnCharacterMovementUpdated.RemoveDynamic(this, &AFTExploreDirector::OnStartSetDownMoved);
			Lead->SetStartCheckHold(false);
			UE_LOG(LogForgottenThird, Display, TEXT("World %s: scene %s's start: the lead took no movement input until this check (%d refused)."),
				*WorldId, *WorldSpawnScene, Lead->GetStartCheckHeldInputs());
		}
		StartFloorLead.Reset();
		if (Lead && StartFloorWait.moves > 0)
		{
			// The lead bound at the set-down (not whoever the player is now).
			const UCharacterMovementComponent* Move = Lead->GetCharacterMovement();
			const TCHAR* Mode = !Move ? TEXT("with no movement") : Move->IsMovingOnGround() ? TEXT("on the floor") : Move->IsFalling() ? TEXT("falling")
				: Move->IsSwimming() ? TEXT("swimming") : Move->IsFlying() ? TEXT("flying") : TEXT("in another movement mode");
			const double FeetCm = Lead->GetActorLocation().Z - Lead->GetSimpleCollisionHalfHeight();
			UE_LOG(LogForgottenThird, Display, TEXT("World %s: scene %s's start: after the lead's first movement tick (%d since the set-down), %s, the feet %.2f m over the floor found."),
				*WorldId, *WorldSpawnScene, StartFloorWait.moves, Mode, (FeetCm - StartFloorCm) / 100.0);
		}
		else
		{
			UE_LOG(LogForgottenThird, Error, TEXT("World %s: scene %s's start: FAULT: %s."), *WorldId, *WorldSpawnScene,
				Lead ? TEXT("the lead's movement did not tick within 2 s of the set-down") : TEXT("the lead set down is gone before its movement ticked"));
		}
	}
	if (Layout && FloorLogAt >= 0.0 && GetWorld()->GetTimeSeconds() >= FloorLogAt)
	{
		// A second after the lead is placed on a big world, in any step or walk: its feet against the floor of the district it
		// stands in, which agree to a few cm when the ground under it is the one the builder imported.
		FloorLogAt = -1.0;
		const int32 At = Layout->districtAt(ToGround(Player->GetActorLocation()));
		// On a map that places its own districts the spawn may stand on a deck above the plaza's floor.
		const FString SpawnFloor = bDistrictsPinned && DistrictSpawns.IsValidIndex(At)
			? FString::Printf(TEXT(" (its spawn's %.0f cm)"), DistrictSpawns[At].Z)
			: FString();
		UE_LOG(LogForgottenThird, Display, TEXT("World %s: the lead's feet at z %.0f cm in district %d, whose floor is %.0f cm%s."), *WorldId,
			Player->GetActorLocation().Z - Player->GetSimpleCollisionHalfHeight(), At, DistrictFloors.IsValidIndex(At) ? DistrictFloors[At] : 0.f,
			*SpawnFloor);
	}
	if (PendingHost != EFTStepHost::None)
	{
		// The lead stands at the spawn now (or where it started, when the district has none): the CG or the
		// fight this map was opened for begins around it, or on its own map when there is no host here.
		const EFTStepHost Host = PendingHost;
		PendingHost = EFTStepHost::None;
		const FString Stage = FTStep::ScreenMap(Host == EFTStepHost::Arena ? ftcore::GameplayScreen::Battle : ftcore::GameplayScreen::Cutscene);
		UFTStepHostSubsystem* Hosts = GetWorld()->GetSubsystem<UFTStepHostSubsystem>();
		if (!Hosts || !Hosts->StartHere(Host, Stage))
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("ExploreDemo: no %s host for the step; opening %s."), FTStep::HostName(Host), *Stage);
			FTStep::OpenMap(this, Stage);
			return;
		}
	}
	if (bOptionalRun)
	{
		TickOptionalRun(*Player, DeltaSeconds);
		return;
	}
	if (Overworld)
	{
		TickOverworld(*Player, DeltaSeconds);
		return;
	}
	if (bStoryWalk)
	{
		if (UFTMapLinkSubsystem* MapLinks = GetGameInstance() ? GetGameInstance()->GetSubsystem<UFTMapLinkSubsystem>() : nullptr)
		{
			MapLinks->TickField(*this, Player->GetActorLocation(), DeltaSeconds);
			if (MapLinks->HoldsField())
			{
				return;
			}
		}
		TickOptionalInPlay(*Player);
		TickStoryWalk(*Player, DeltaSeconds);
		return;
	}
	if (Layout)
	{
		// A big world has no demo spots or guards: a free walk, or the -WorldAutoPlay tour.
		TickWorld(*Player, DeltaSeconds);
		return;
	}
	if (bStepCarry)
	{
		// A CG or an arena fight plays here: no demo walk, guards or fights.
		return;
	}
	if (!Player->PartyLooks.IsEmpty())
	{
		// The demo walk has followers only with a party in config, so the default demo is unchanged.
		TickFollowers(*Player, DeltaSeconds);
	}
	if (bBattleOpening || PendingEncounter >= 0 || PendingGuard >= 0)
	{
		return;
	}

	const ftcore::Vec2 Pos = ToGround(Player->GetActorLocation());
	const FVector2D Facing = Player->GetFacing2D();
	const int32 NewFocus = bComplete ? -1 : Exploration.focus(Pos, {static_cast<float>(Facing.X), static_cast<float>(Facing.Y)});
	if (NewFocus != Focus)
	{
		if (AFTExploreSpot* Old = GetSpot(Focus))
		{
			Old->SetFocused(false);
		}
		if (AFTExploreSpot* New = GetSpot(NewFocus))
		{
			New->SetFocused(true);
		}
		Focus = NewFocus;
	}
	if (TickFace(*Player, Pos, DeltaSeconds))
	{
		return;
	}

	const int32 Caught = TickGuards(*Player, DeltaSeconds);
	if (Caught >= 0)
	{
		StartGuardFight(Caught);
		return;
	}
	const int32 Encounter = Exploration.encounterAt(Pos);
	if (Encounter >= 0)
	{
		StartEncounter(Encounter);
		return;
	}
	if (bAutoPlay && !bComplete)
	{
		TickAutoPlay(*Player, DeltaSeconds);
	}
}

void AFTExploreDirector::TickAutoPlay(AFTExploreCharacter& Player, float DeltaSeconds)
{
	const ftcore::Vec2 Pos = ToGround(Player.GetActorLocation());
	const int32 Target = Exploration.pilotTarget(Pos);
	if (Target < 0)
	{
		return;
	}
	if (Target == Focus && Exploration.item(Target).kind != ftcore::InteractKind::Encounter)
	{
		Interact();
		return;
	}
	if (Exploration.item(Target).kind != ftcore::InteractKind::Encounter && Exploration.focus(Pos, {}) == Target)
	{
		// In reach but not faced: stop and turn to it rather than circling in.
		FaceTarget = Target;
		return;
	}
	PilotWalk(Player, Pos, Exploration.item(Target).pos, Target, DeltaSeconds);
}

bool AFTExploreDirector::TickFace(AFTExploreCharacter& Player, ftcore::Vec2 Pos, float DeltaSeconds)
{
	if (FaceTarget < 0)
	{
		FaceTime = 0.f;
		return false;
	}
	FaceTime += DeltaSeconds;
	UFTLocomotionAnimInstance* Anim = Cast<UFTLocomotionAnimInstance>(Player.GetMesh()->GetAnimInstance());
	// Moving again gives it up; the movement already under way when it began takes a frame or two to clear.
	const bool bMoving = FaceTime > kFaceGrace && Player.GetCharacterMovement()
		&& Player.GetCharacterMovement()->GetCurrentAcceleration().SizeSquared2D() > 1.0;
	if (bMoving || Exploration.focus(Pos, {}) != FaceTarget || !Anim)
	{
		FaceTarget = -1; // walked off or out of reach: give up
		if (Anim)
		{
			Anim->SetFace(false, 0.f);
		}
		return false;
	}
	if (Focus == FaceTarget)
	{
		FaceTarget = -1;
		Anim->SetFace(false, 0.f);
		Interact();
		return true;
	}
	const ftcore::Vec2 At = Exploration.item(FaceTarget).pos;
	Anim->SetFace(true, FMath::RadiansToDegrees(FMath::Atan2(At.y - Pos.y, At.x - Pos.x)));
	return true;
}

void AFTExploreDirector::PilotWalk(AFTExploreCharacter& Player, ftcore::Vec2 Pos, ftcore::Vec2 Goal, int32 Target, float DeltaSeconds,
	bool bUseNav, TOptional<double> GoalFloor, bool bPathProgress)
{
	const FVector2D To(Goal.x - Pos.x, Goal.y - Pos.y);
	const float Dist = static_cast<float>(To.Size());
	// The waypoint first: it refreshes the path the progress test reads.
	const ftcore::Vec2* Waypoint = bUseNav ? PilotWaypoint(Player, Pos, Goal, Target, GoalFloor) : nullptr;
	PilotPathLeft = bPathProgress ? PilotPathLeftFrom(Pos, Target) : -1.f;
	const bool bNewTarget = Target != PilotTarget;
	if (bNewTarget)
	{
		PilotTarget = Target;
		PilotBestDist = Dist;
		PilotBestPath = PilotPathLeft;
		PilotStall = 0.f;
	}
	else if (PilotBestPath < 0.f)
	{
		PilotBestPath = PilotPathLeft; // the leg's first full path sets the mark; it isn't a new best
	}
	// A new best: 10 cm closer in a straight line, or kPilotPathGain closer along a full path.
	const bool bCloser = !bNewTarget && Dist < PilotBestDist - 0.1f;
	const bool bAlong = !bNewTarget && PilotPathLeft >= 0.f && PilotPathLeft < PilotBestPath - kPilotPathGain;
	PilotBestDist = bCloser ? Dist : PilotBestDist;
	PilotBestPath = bAlong ? PilotPathLeft : PilotBestPath;
	if (bNewTarget || bCloser || bAlong)
	{
		PilotStuck = 0.f;
		bPilotGaveUp = false;
	}
	else
	{
		PilotStuck += DeltaSeconds;
	}
	// A stall is timed apart from the bests: under kPilotStallSpeed for kPilotStuckSeconds, whatever the path. After it
	// fires it stays negative (logged once) until the lead walks at speed again.
	const bool bSlow = Player.GetVelocity().Size2D() < kPilotStallSpeed * 100.0;
	PilotStall = bSlow && !bNewTarget ? PilotStall + DeltaSeconds : 0.f;
	if (!bPilotGaveUp && (PilotStuck > kPilotStuckSeconds || PilotStall > kPilotStuckSeconds))
	{
		const bool bStall = PilotStall > kPilotStuckSeconds;
		LogPilotStuck(Dist, Target,
			bStall ? FString::Printf(TEXT("%.0f s under %.1f m/s"), kPilotStuckSeconds, kPilotStallSpeed)
				   : FString::Printf(TEXT("%.0f s without a new best"), kPilotStuckSeconds));
		PilotStall = bStall ? -1e9f : PilotStall;
		bPilotGaveUp = true;
		// A world map's tour gives the leg up itself (TickWorld) and exits 1 when it ends.
		if (bQuitOnComplete && !(bWorldTour && !bOverworld))
		{
			FPlatformMisc::RequestExit(false, TEXT("ExploreDemo"));
		}
	}
	FVector2D Dir = To.GetSafeNormal();
	if (Waypoint)
	{
		Dir = FVector2D(Waypoint->x - Pos.x, Waypoint->y - Pos.y).GetSafeNormal();
	}
	Player.AddMovementInput(FVector(Dir.X, Dir.Y, 0.0), 1.f);
}

float AFTExploreDirector::PilotPathLeftFrom(ftcore::Vec2 Pos, int32 Target) const
{
	if (PilotPathTarget != Target || PilotPathState != 3 || !PilotPath.IsValidIndex(PilotPathNext))
	{
		return -1.f;
	}
	const auto Leg = [](ftcore::Vec2 A, ftcore::Vec2 B) { return static_cast<float>(FVector2D(B.x - A.x, B.y - A.y).Size()); };
	float Left = Leg(Pos, PilotPath[PilotPathNext]);
	for (int32 i = PilotPathNext; i + 1 < PilotPath.Num(); ++i)
	{
		Left += Leg(PilotPath[i], PilotPath[i + 1]);
	}
	return Left;
}

void AFTExploreDirector::LogPilotStuck(float Dist, int32 Target, const FString& Why) const
{
	// The path the pilot had when it gave up: its last navmesh answer for this target, if it asked one.
	const bool bAsked = PilotPathTarget == Target && PilotPathState > 0;
	const FString Path = !bAsked ? FString(TEXT("walking straight at it"))
		: PilotPathLeft >= 0.f ? FString::Printf(TEXT("with a full path, %.1f m of it left, best %.1f m"), PilotPathLeft, PilotBestPath)
							   : FString::Printf(TEXT("with %s"), kPilotPathStates[FMath::Min<int32>(PilotPathState, 3)]);
	UE_LOG(LogForgottenThird, Error, TEXT("ExploreDemo: STUCK %.1f m from spot %d (%s; %s%s)."), Dist, Target, *Why, *Path,
		bAsked && bPilotPathLimit ? TEXT("; its last search ran out of nodes") : TEXT(""));
}

const ftcore::Vec2* AFTExploreDirector::PilotWaypoint(const AFTExploreCharacter& Player, ftcore::Vec2 Pos, ftcore::Vec2 Goal, int32 Target,
	TOptional<double> GoalFloor)
{
	UWorld* World = GetWorld();
	UNavigationSystemV1* Nav = World ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr;
	if (!Nav)
	{
		return nullptr;
	}
	// The path is found about once a second (and on a new target), not every frame.
	const double Now = World->GetTimeSeconds();
	if (Target != PilotPathTarget || Now >= PilotPathRefreshAt)
	{
		PilotPathTarget = Target;
		PilotPathRefreshAt = Now + 1.0;
		PilotPath.Reset();
		PilotPathNext = 1;
		const FVector From = Player.GetActorLocation();
		// On a big world's ground a goal in another district stands at that district's floor, which may be metres off
		// the lead's height, too far for the navmesh to find under a point at the lead's. A spawn on a pinned map has its
		// own floor (a deck or a terrace above the plaza's), which the caller passes.
		const int32 GoalDistrict = Layout ? Layout->districtAt(Goal) : -1;
		if (!GoalFloor.IsSet() && DistrictFloors.IsValidIndex(GoalDistrict))
		{
			GoalFloor = DistrictFloors[GoalDistrict];
		}
		const FVector To(Goal.x * 100.0, Goal.y * 100.0, GoalFloor.IsSet() ? GoalFloor.GetValue() + Player.GetSimpleCollisionHalfHeight() : From.Z);
		const ANavigationData* NavData = bPilotWideSearch ? Nav->GetDefaultNavDataInstance() : nullptr;
		if (NavData)
		{
			// A tour stop's walk: the same query with a wider search budget, as the map builder's reach check asks.
			if (!PilotWideFilter.IsValid() && NavData->GetDefaultQueryFilter().IsValid())
			{
				FSharedNavQueryFilter Wide = NavData->GetDefaultQueryFilter()->GetCopy();
				Wide->SetMaxSearchNodes(kTourSearchNodes);
				PilotWideFilter = Wide;
			}
			const FPathFindingResult Found =
				Nav->FindPathSync(FPathFindingQuery(static_cast<const UObject*>(nullptr), *NavData, From, To, PilotWideFilter), EPathFindingMode::Regular);
			const bool bFound = Found.IsSuccessful() && Found.Path.IsValid() && Found.Path->IsValid();
			PilotPathGoal = To;
			PilotPathState = !bFound ? 1 : Found.Path->IsPartial() ? 2 : 3;
			bPilotPathLimit = Found.Path.IsValid() && Found.Path->DidSearchReachedLimit();
			if (bFound)
			{
				const TArray<FNavPathPoint>& Points = Found.Path->GetPathPoints();
				if (Points.Num() > 0)
				{
					PilotPathEnd = Points.Last().Location;
				}
				for (const FNavPathPoint& Point : Points)
				{
					PilotPath.Add(ToGround(Point.Location));
				}
				if (!bPilotPathLogged)
				{
					bPilotPathLogged = true;
					UE_LOG(LogForgottenThird, Display, TEXT("Explore: pilot follows a navmesh path (%d points)."), PilotPath.Num());
				}
			}
		}
		else
		{
			UNavigationPath* Path = Nav->FindPathToLocationSynchronously(World, From, To);
			PilotPathGoal = To;
			PilotPathState = !(Path && Path->IsValid()) ? 1 : Path->IsPartial() ? 2 : 3;
			// Whether the search ran out of nodes (the engine's default budget); logged, not acted on.
			bPilotPathLimit = Path && Path->GetPath().IsValid() && Path->GetPath()->DidSearchReachedLimit();
			if (PilotPathState > 1 && Path->PathPoints.Num() > 0)
			{
				PilotPathEnd = Path->PathPoints.Last();
			}
			if (Path && Path->IsValid())
			{
				for (const FVector& Point : Path->PathPoints)
				{
					PilotPath.Add(ToGround(Point));
				}
				if (!bPilotPathLogged)
				{
					bPilotPathLogged = true;
					UE_LOG(LogForgottenThird, Display, TEXT("Explore: pilot follows a navmesh path (%d points)."), PilotPath.Num());
				}
			}
		}
	}
	if (PilotPath.Num() < 2)
	{
		return nullptr;
	}
	PilotPathNext = ftcore::advanceWaypoint(PilotPath.GetData(), PilotPath.Num(), PilotPathNext, Pos, 0.6f);
	return PilotPathNext >= 0 ? &PilotPath[PilotPathNext] : nullptr;
}

void AFTExploreDirector::BeginWorld()
{
	if (WorldId.IsEmpty())
	{
		return;
	}
	const UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
	if (!GI)
	{
		return;
	}
	const ftcore::WorldTable& Worlds = GI->GetWorlds();
	const FTCHARToUTF8 IdUtf8(*WorldId);
	const int32 Index = Worlds.findWorld(std::string_view(IdUtf8.Get(), static_cast<size_t>(IdUtf8.Length())));
	if (Index < 0)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("World %s: not in Data/Field/worlds.json; the map plays as a plain field."), *WorldId);
		return;
	}
	Layout = MakeUnique<ftcore::WorldLayout>();
	std::string Error;
	if (!ftcore::generateWorldLayout(Worlds.worlds[static_cast<size_t>(Index)], *Layout, &Error))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("World %s: %s"), *WorldId, *FT::ToFString(Error).TrimEnd());
		Layout.Reset();
		return;
	}
	WorldDistrict = 0;
	UE_LOG(LogForgottenThird, Display, TEXT("World %s: %d districts, %d roads, %d buildings, %d props over %.0f m."), *WorldId,
		static_cast<int32>(Layout->districtCount()), static_cast<int32>(Layout->roadCount()), static_cast<int32>(Layout->blockCount()),
		static_cast<int32>(Layout->propCount()), Layout->side());
	if (!DistrictCentres.IsEmpty())
	{
		// The map's own districts (FTBuildMassingWorld -World=): every district's frame moves there, so a story step's
		// goals and the tour land in the map's plazas. The generated roads and buildings aren't on this map.
		const int32 Count = DistrictCentres.Num();
		const bool bSpawns = DistrictSpawns.Num() == Count;
		ftcore::DistrictPin Pins[ftcore::WorldLayout::kMaxDistricts];
		Error.clear();
		if (Count > static_cast<int32>(UE_ARRAY_COUNT(Pins)))
		{
			Error = "the map places more districts than a world holds";
		}
		else
		{
			for (int32 i = 0; i < Count; ++i)
			{
				Pins[i].centre = ftcore::Vec2{static_cast<float>(DistrictCentres[i].X / 100.0), static_cast<float>(DistrictCentres[i].Y / 100.0)};
				Pins[i].hasSpawn = bSpawns;
				if (bSpawns)
				{
					Pins[i].spawn = ftcore::Vec2{static_cast<float>(DistrictSpawns[i].X / 100.0), static_cast<float>(DistrictSpawns[i].Y / 100.0)};
				}
			}
		}
		if (Error.empty() && Layout->pinDistricts(Pins, static_cast<size_t>(Count), &Error))
		{
			bDistrictsPinned = true;
			UE_LOG(LogForgottenThird, Display, TEXT("World %s: %d districts placed by the map%s."), *WorldId, Count,
				bSpawns ? TEXT(", with their spawns") : TEXT(""));
		}
		else
		{
			UE_LOG(LogForgottenThird, Error, TEXT("World %s: the map's own districts don't fit the layout (%s); the generated places stand."), *WorldId,
				*FT::ToFString(Error).TrimEnd());
		}
	}
	// The lead starts on the PlayerStart (a story step moves it to its district's spawn on the first tick, which logs again).
	if (!DistrictFloors.IsEmpty())
	{
		FloorLogAt = GetWorld()->GetTimeSeconds() + 1.0;
	}
	const FFTStoryCarry& Carry = GI->StoryCarry;
	const bool bStoryStep = Carry.bValid && !Carry.bDone
		&& (Carry.Screen == ftcore::GameplayScreen::Field || Carry.Screen == ftcore::GameplayScreen::Cutscene
			|| (Carry.Screen == ftcore::GameplayScreen::Battle && Carry.Combat == ftcore::CombatKind::Arena));
	// -WorldDistrict=<n>: outside a story step the lead starts on district n's spawn, on its floor, instead of the
	// PlayerStart, and a tour starts there: for looking round a district, or from it with -ExplorePortrait.
	int32 StartDistrict = -1;
	if (!bStoryStep && FParse::Value(FTBootSwitches(), TEXT("WorldDistrict="), StartDistrict))
	{
		if (QueueDistrictSpawn(StartDistrict))
		{
			WorldDistrict = StartDistrict;
		}
		else
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("World %s: -WorldDistrict=%d names no district; the lead starts on the PlayerStart."), *WorldId,
				StartDistrict);
		}
	}
	// -WorldStartAt=<x>,<y>,<z>,<yaw>: outside a story step the lead is set down there instead, facing yaw (degrees, world),
	// its party behind it: for a still of one spot. x and y are plan metres on a map in the plan frame (engine metres
	// otherwise), z the floor there (m). Both read the map's demo boot switches after the command line (FTBootSwitches).
	FString StartAt;
	if (!bStoryStep && FParse::Value(FTBootSwitches(), TEXT("WorldStartAt="), StartAt, false))
	{
		TArray<FString> Parts;
		StartAt.ParseIntoArray(Parts, TEXT(","));
		if (Parts.Num() == 4)
		{
			const FVector At = PlanToWorldCm(FCString::Atod(*Parts[0]), FCString::Atod(*Parts[1]), FCString::Atod(*Parts[2]));
			QueueStopSetDown(At, FCString::Atof(*Parts[3]));
			UE_LOG(LogForgottenThird, Display, TEXT("World %s: -WorldStartAt: the lead starts at (%.0f, %.0f, %.0f) cm, facing %.0f."), *WorldId, At.X, At.Y,
				At.Z, FCString::Atof(*Parts[3]));
		}
		else
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("World %s: -WorldStartAt=%s isn't x,y,z,yaw; the lead starts where it would."), *WorldId, *StartAt);
		}
	}
	bWorldTour = !bStoryStep && FParse::Param(FCommandLine::Get(), TEXT("WorldAutoPlay"));
	if (!bWorldTour)
	{
		return;
	}
	TourCount = static_cast<int32>(Layout->tour(static_cast<size_t>(WorldDistrict), Tour, UE_ARRAY_COUNT(Tour)));
	TourLeg = 0;
	TourLegFor = -1;
	TourMisses = 0;
	bTourQuitOnDone = bQuitOnComplete || FParse::Param(FCommandLine::Get(), TEXT("WorldQuitOnDone"));
	BeginTourStops();
	TourStart = Now();
	TourGameStart = GetWorld()->GetTimeSeconds();
	if (IsAlphaFast())
	{
		UGameplayStatics::SetGlobalTimeDilation(this, 8.f);
	}
	if (TourStopOrder.IsEmpty())
	{
		UE_LOG(LogForgottenThird, Display, TEXT("World %s: tour of %d legs %s."), *WorldId, TourCount,
			bDistrictsPinned ? TEXT("on the navmesh, spawn to spawn") : TEXT("over the roads"));
		return;
	}
	const FString Districts = TourFirstLeg == 0 ? FString::Printf(TEXT("%d district legs spawn to spawn"), TourCount)
												: FString(TEXT("the district legs skipped (-WorldTourStops=only)"));
	UE_LOG(LogForgottenThird, Display,
		TEXT("World %s: tour of %d legs on the navmesh: %s, then %d of the map's %d stops (%d reach, %d edge, %d push; %d end in a still)."), *WorldId,
		TourLegTotal, *Districts, TourStopOrder.Num(), TourStopIds.Num(), TourStopsPicked[0], TourStopsPicked[1], TourStopsPicked[2], TourStillsPicked);
}

void AFTExploreDirector::BeginTourStops()
{
	// Without stops (or on a map whose stops can't be walked) the tour is its district legs, as before.
	TourFirstLeg = 0;
	TourEndLeg = TourCount;
	TourLegTotal = TourCount;
	TourStopOrder.Reset();
	TourMissLegs.Reset();
	for (int32 k = 0; k < static_cast<int32>(ftcore::kTourStopKinds); ++k)
	{
		TourStopsPicked[k] = 0;
		TourStopsRun[k] = 0;
	}
	TourStillsPicked = 0;
	TourStopsReached = 0;
	TourEdgesMet = 0;
	TourBareWalls = 0;
	TourUnjudged = 0;
	TourPushHeld = 0;
	TourGotThrough = 0;
	for (ftcore::EdgeTally& Tally : TourEdges)
	{
		Tally = ftcore::EdgeTally();
	}
	TourSetDownStop = -1;
	TourStopPhase = static_cast<uint8>(ETourStopPhase::Begin);
	TourWetLegs = 0;
	TourWetLeg = -1;
	TourIslands.Reset();
	bTourIslandsTried = false;
	const TCHAR* const Line = FCommandLine::Get();
	FString StopsMode;
	const bool bStopsMode = FParse::Value(Line, TEXT("WorldTourStops="), StopsMode);
	const bool bStopsOnly = bStopsMode && StopsMode.Equals(TEXT("only"), ESearchCase::IgnoreCase);
	if (bStopsMode && !bStopsOnly)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("World %s: -WorldTourStops=%s isn't a mode (only); the district legs run."), *WorldId, *StopsMode);
	}
	uint8 Kinds = ftcore::kTourKindsAll;
	FString KindList;
	if (FParse::Value(Line, TEXT("WorldTourKinds="), KindList, false))
	{
		const FTCHARToUTF8 KindUtf8(*KindList);
		if (!ftcore::parseTourKinds(std::string_view(KindUtf8.Get(), static_cast<size_t>(KindUtf8.Length())), Kinds))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("World %s: -WorldTourKinds=%s names a kind that isn't reach, edge or push; every kind runs."), *WorldId,
				*KindList);
			Kinds = ftcore::kTourKindsAll;
		}
	}
	TourStillsDir.Reset();
	if (FParse::Value(Line, TEXT("WorldTourStills="), TourStillsDir, false) && !TourStillsDir.IsEmpty())
	{
		TourStillsDir = FPaths::ConvertRelativePathToFull(TourStillsDir);
		if (FApp::CanEverRender())
		{
			IFileManager::Get().MakeDirectory(*TourStillsDir, true);
		}
	}
	const int32 Count = TourStopIds.Num();
	const bool bLinedUp = TourStopKinds.Num() == Count && TourStopTargets.Num() == Count && TourStopHasStart.Num() == Count
		&& TourStopStarts.Num() == Count && TourStopEdges.Num() == Count && TourStopStills.Num() == Count;
	if (Count > 0 && !bDistrictsPinned)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("World %s: the map has %d tour stops, but its districts aren't placed by it; the tour walks the districts only."),
			*WorldId, Count);
	}
	else if (Count > 0 && !bLinedUp)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("World %s: the map's %d tour stops don't line up (%d kinds, %d targets, %d starts, %d edges, %d stills); ")
			TEXT("the tour walks the districts only."), *WorldId, Count, TourStopKinds.Num(), TourStopTargets.Num(), TourStopStarts.Num(),
			TourStopEdges.Num(), TourStopStills.Num());
	}
	else if (Count > 0)
	{
		TourStopOrder.Reserve(Count);
		for (int32 i = 0; i < Count; ++i)
		{
			const uint8 Kind = TourStopKinds[i];
			if (Kind < ftcore::kTourStopKinds && ftcore::tourKindIn(Kinds, static_cast<ftcore::TourStopKind>(Kind)))
			{
				TourStopOrder.Add(i);
				++TourStopsPicked[Kind];
				TourStillsPicked += TourStopStills[i] ? 1 : 0;
			}
		}
		if (TourStopOrder.IsEmpty())
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("World %s: -WorldTourKinds=%s picks none of the map's %d tour stops."), *WorldId, *KindList, Count);
		}
	}
	if (bStopsOnly && TourStopOrder.IsEmpty())
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("World %s: -WorldTourStops=only, but the tour has no stops to walk; the district legs run."), *WorldId);
	}
	else if (bStopsOnly)
	{
		TourFirstLeg = TourCount;
	}
	TourLeg = TourFirstLeg;
	TourEndLeg = TourCount + TourStopOrder.Num();
	TourLegTotal = TourEndLeg - TourFirstLeg;
	TourMissLegs.Reserve(TourLegTotal);
}

void AFTExploreDirector::UpdateWorldLine(ftcore::Vec2 Pos)
{
	const int32 At = Layout->districtAt(Pos);
	if (At == WorldLineDistrict)
	{
		return;
	}
	WorldLineDistrict = At;
	WorldLine = At >= 0
		? FString::Printf(TEXT("%s  district %d of %d"), *WorldId, At + 1, static_cast<int32>(Layout->districtCount()))
		: FString::Printf(TEXT("%s  open ground"), *WorldId);
}

void AFTExploreDirector::TickWorld(AFTExploreCharacter& Player, float DeltaSeconds)
{
	TickFollowers(Player, DeltaSeconds);
	const ftcore::Vec2 Pos = ToGround(Player.GetActorLocation());
	UpdateWorldLine(Pos);
	if (!bWorldTour || bWorldTourDone || TourLeg >= TourEndLeg)
	{
		return;
	}
	const double Game = GetWorld()->GetTimeSeconds() - TourGameStart;
	// Dry: on a map with a sea, a leg whose lead's feet go under its level is wet (logged once a leg). A stop leg's first
	// tick still sees the lead where the last leg left it, before its set-down.
	const bool bStopBegins = TourLeg >= TourCount && TourStopPhase == static_cast<uint8>(ETourStopPhase::Begin);
	if (bHasSeaLevel && TourWetLeg != TourLeg && !bStopBegins && !bWorldSpawnPending)
	{
		const double Feet = Player.GetActorLocation().Z - Player.GetSimpleCollisionHalfHeight();
		if (Feet < SeaLevel - kTourWetBand)
		{
			TourWetLeg = TourLeg;
			++TourWetLegs;
			float PlanX = 0.f;
			float PlanY = 0.f;
			TourPlanXY(Pos, PlanX, PlanY);
			UE_LOG(LogForgottenThird, Error, TEXT("World %s: WET on leg %d/%d at (%.1f, %.1f) m in the %s frame, feet z %.0f cm, under the sea's level %.0f cm."),
				*WorldId, TourLegNumber(), TourLegTotal, PlanX, PlanY, TourFrame(), Feet, SeaLevel);
		}
	}
	if (TourLeg >= TourCount)
	{
		TickTourStop(Player, Pos, Game, DeltaSeconds);
		return;
	}
	const int32 District = Tour[TourLeg];
	// On a map that places its own districts the tour walks spawn to spawn: the builder checks every spawn for a path
	// from the entry, while a plaza's centre may stand inside a piece that is still a box.
	const ftcore::WorldDistrict& Place = Layout->district(static_cast<size_t>(District));
	const ftcore::Vec2 Target = bDistrictsPinned ? Place.origin : Place.centre;
	const int32 Spot = kTourTargetBase + TourLeg;
	const float Dist = static_cast<float>(FVector2D(Target.x - Pos.x, Target.y - Pos.y).Size());
	if (TourLegFor != TourLeg)
	{
		TourLegFor = TourLeg;
		TourLegStartAt = Game;
		bTourLegCapped = false;
	}
	// Once a game second, what the pilot's stuck test looks at, so a STUCK can be read from the log as a stall or as a
	// lead still walking. Log only.
	if (Game >= TourTraceAt)
	{
		TourTraceAt = FMath::FloorToDouble(Game) + 1.0;
		const bool bAsked = PilotTarget == Spot; // a new leg's first tick comes before the pilot has seen its target
		const bool bPathAsked = bAsked && PilotPathTarget == Spot;
		UE_LOG(LogForgottenThird, Display,
			TEXT("World %s: trace leg %d/%d (spot %d) at %.1f s game time: the lead at (%.1f, %.1f) m in the engine frame, feet at z %.0f cm, %.2f m/s; ")
			TEXT("%.1f m from the goal, best %.1f m, %.1f s without a new best; path: %s%s, %.1f m left, best %.1f m; %.1f s slow; %.1f s on the leg."),
			*WorldId, TourLeg + 1, TourLegTotal, Spot, Game, Pos.x, Pos.y, Player.GetActorLocation().Z - Player.GetSimpleCollisionHalfHeight(),
			Player.GetVelocity().Size2D() / 100.0, Dist, bAsked ? PilotBestDist : Dist, bAsked ? FMath::Max(PilotStuck, 0.f) : 0.f,
			kPilotPathStates[bPathAsked ? FMath::Min<int32>(PilotPathState, 3) : 0], bPathAsked && bPilotPathLimit ? TEXT(" (out of nodes)") : TEXT(""),
			bAsked ? PilotPathLeft : -1.f, bAsked ? PilotBestPath : -1.f, bAsked ? FMath::Max(PilotStall, 0.f) : 0.f, Game - TourLegStartAt);
	}
	if (Dist > kTourReach)
	{
		// Roads run straight between plaza centres and nothing stands on them, so no navmesh is needed; a map that places
		// its own districts has none of those roads, so there the pilot follows the navmesh.
		const TOptional<double> SpawnFloor =
			bDistrictsPinned && DistrictSpawns.IsValidIndex(District) ? TOptional<double>(DistrictSpawns[District].Z) : TOptional<double>();
		PilotWalk(Player, Pos, Target, Spot, DeltaSeconds, bDistrictsPinned, SpawnFloor, bDistrictsPinned);
		// On a pinned map a lead still finding a shorter way runs on, but no leg runs past the cap.
		if (bDistrictsPinned && !bTourLegCapped && !bPilotGaveUp && PilotTarget == Spot && Game - TourLegStartAt > kTourLegCapSeconds)
		{
			bTourLegCapped = true;
			LogPilotStuck(Dist, Spot, FString::Printf(TEXT("%.0f s on the leg, past its cap of %.0f s"), Game - TourLegStartAt, kTourLegCapSeconds));
			bPilotGaveUp = true;
		}
		// A run that quits when the tour is done gives a stuck leg up and goes on from where the lead stands, so one stall
		// can't hold the run open; without the flag the lead stays put (someone may be watching).
		if (!bTourQuitOnDone || !bPilotGaveUp || PilotTarget != Spot)
		{
			return;
		}
		UE_LOG(LogForgottenThird, Error, TEXT("World %s: gave up on district %d (leg %d/%d), %.1f m short, at %.1f s game time."), *WorldId,
			District, TourLeg + 1, TourLegTotal, Dist, Game);
		LogLegStopped(Player, Pos);
		CountTourMiss();
		// The next leg starts on this leg's spawn, where the tour meant it to start, so one stall is given up once and not
		// again on every leg after it. The leg still counts as given up. A stop leg with its own start sets the lead down there.
		if (TourLeg + 1 < TourEndLeg && !NextLegSetsDown() && QueueDistrictSpawn(District))
		{
			UE_LOG(LogForgottenThird, Display, TEXT("World %s: leg %d given up; the lead is set down on district %d's spawn for leg %d."), *WorldId,
				TourLeg + 1, District, TourLeg + 2);
		}
	}
	else if (bDistrictsPinned && DistrictSpawns.IsValidIndex(District))
	{
		// The reach is on the ground plan, so the feet say whether the lead stands on the spawn's own deck or terrace.
		UE_LOG(LogForgottenThird, Display, TEXT("World %s: reached district %d (leg %d/%d) at %.1f s game time, feet at z %.0f cm (its spawn's %.0f cm)."),
			*WorldId, District, TourLeg + 1, TourLegTotal, Game, Player.GetActorLocation().Z - Player.GetSimpleCollisionHalfHeight(),
			DistrictSpawns[District].Z);
	}
	else
	{
		UE_LOG(LogForgottenThird, Display, TEXT("World %s: reached district %d (leg %d/%d) at %.1f s game time."), *WorldId, District,
			TourLeg + 1, TourLegTotal, Game);
	}
	NextTourLeg(Game);
}

void AFTExploreDirector::TickTourStop(AFTExploreCharacter& Player, ftcore::Vec2 Pos, double Game, float DeltaSeconds)
{
	const int32 Stop = TourStopOrder[TourLeg - TourCount];
	const ftcore::TourStopKind Kind = static_cast<ftcore::TourStopKind>(TourStopKinds[Stop]);
	const FVector& TargetCm = TourStopTargets[Stop];
	const ftcore::Vec2 Target = ToGround(TargetCm);
	const float Dist = static_cast<float>(FVector2D(Target.x - Pos.x, Target.y - Pos.y).Size());
	const float AimDist = static_cast<float>(FVector2D(TourStopAim.x - Pos.x, TourStopAim.y - Pos.y).Size());
	const int32 Spot = kTourStopTargetBase + TourLeg;
	const double Feet = Player.GetActorLocation().Z - Player.GetSimpleCollisionHalfHeight();
	const ETourStopPhase Phase = static_cast<ETourStopPhase>(TourStopPhase);
	if (TourLegFor != TourLeg)
	{
		TourLegFor = TourLeg;
		TourLegStartAt = Game;
		bTourLegCapped = false;
	}
	// Once a game second, as on a district leg: what the leg is doing, and on the walk what the pilot's stuck test sees.
	if (Game >= TourTraceAt && Phase != ETourStopPhase::Begin && Phase != ETourStopPhase::Still)
	{
		TourTraceAt = FMath::FloorToDouble(Game) + 1.0;
		const double Speed = Player.GetVelocity().Size2D() / 100.0;
		if (Phase == ETourStopPhase::Walk)
		{
			const bool bAsked = PilotTarget == Spot;
			const bool bPathAsked = bAsked && PilotPathTarget == Spot;
			UE_LOG(LogForgottenThird, Display,
				TEXT("World %s: trace leg %d/%d (stop %s, walking) at %.1f s game time: the lead at (%.1f, %.1f) m in the engine frame, feet at z %.0f cm, ")
				TEXT("%.2f m/s; %.1f m from the aim, best %.1f m, %.1f s without a new best; path: %s%s, %.1f m left, best %.1f m; %.1f s slow; ")
				TEXT("%.1f s on the leg."),
				*WorldId, TourLegNumber(), TourLegTotal, *TourStopIds[Stop], Game, Pos.x, Pos.y, Feet, Speed, AimDist, bAsked ? PilotBestDist : AimDist,
				bAsked ? FMath::Max(PilotStuck, 0.f) : 0.f, kPilotPathStates[bPathAsked ? FMath::Min<int32>(PilotPathState, 3) : 0],
				bPathAsked && bPilotPathLimit ? TEXT(" (out of nodes)") : TEXT(""), bAsked ? PilotPathLeft : -1.f, bAsked ? PilotBestPath : -1.f,
				bAsked ? FMath::Max(PilotStall, 0.f) : 0.f, Game - TourLegStartAt);
		}
		else
		{
			UE_LOG(LogForgottenThird, Display,
				TEXT("World %s: trace leg %d/%d (stop %s, %s) at %.1f s game time: the lead at (%.1f, %.1f) m in the engine frame, feet at z %.0f cm, ")
				TEXT("%.2f m/s; %.1f m from the target; %.1f s on the leg."),
				*WorldId, TourLegNumber(), TourLegTotal, *TourStopIds[Stop], Phase == ETourStopPhase::Settle ? TEXT("settling") : TEXT("pushing"), Game,
				Pos.x, Pos.y, Feet, Speed, Dist, Game - TourLegStartAt);
		}
	}
	switch (Phase)
	{
	case ETourStopPhase::Begin:
	{
		// A stop with a start sets the lead down there, facing the target; one without walks on from where the last leg
		// left it, once it stands on the ground.
		++TourStopsRun[TourStopKinds[Stop]];
		bTourStopWalkShort = false;
		bTourStopNoNav = false;
		bTourStopFullPath = false;
		bTourPushLocked = false;
		TourSetDownStop = -1;
		TourStopAim = Target;
		TourStopAimFloor = TargetCm.Z;
		TourStopPhase = static_cast<uint8>(ETourStopPhase::Settle);
		TourPhaseAt = Game - kStopSettleSeconds;
		if (TourStopHasStart[Stop])
		{
			const FVector& Start = TourStopStarts[Stop];
			QueueStopSetDown(Start, static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(TargetCm.Y - Start.Y, TargetCm.X - Start.X))));
			TourPhaseAt = Game;
		}
		return;
	}
	case ETourStopPhase::Settle:
	{
		const UCharacterMovementComponent* Move = Player.GetCharacterMovement();
		const bool bOnGround = Move && Move->IsMovingOnGround();
		const double Settled = Game - TourPhaseAt;
		if (!(Settled >= kStopSettleSeconds && bOnGround) && Settled < kStopSettleMaxSeconds)
		{
			return;
		}
		if (Kind == ftcore::TourStopKind::Push)
		{
			BeginStopPush(Pos, Target, Feet, Game);
			return;
		}
		if (Kind == ftcore::TourStopKind::Edge)
		{
			// An edge stop's walk aims at the navmesh's nearest point to the target on the island the lead stands on, so
			// it never aims at a roof or a shelf it can't walk to; the push does the rest. The islands are gathered at the
			// tour's first edge stop, and that tick waits here.
			if (GatherTourIslands())
			{
				return;
			}
			UWorld* World = GetWorld();
			const UNavigationSystemV1* Nav = World ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr;
			const ANavigationData* NavData = Nav ? Nav->GetDefaultNavDataInstance() : nullptr;
			const ARecastNavMesh* Recast = Cast<const ARecastNavMesh>(NavData);
			FNavLocation OnMesh;
			int32 Island = -1;
			bool bOnMesh = false;
			if (Recast && TourIslands)
			{
				const FVector LeadFeet(Player.GetActorLocation().X, Player.GetActorLocation().Y, Feet);
				FNavLocation OnLead;
				const uint32* Index = Nav->ProjectPointToNavigation(LeadFeet, OnLead, INVALID_NAVEXTENT, Recast)
					? TourIslands->IndexOf.Find(OnLead.NodeRef)
					: nullptr;
				if (Index && *Index < TourIslands->Set.islandOf.size())
				{
					Island = static_cast<int32>(TourIslands->Set.islandOf[*Index]);
					bOnMesh = NearestOnIsland(*TourIslands, *Recast, static_cast<uint32>(Island), TargetCm, kEdgeNavExtent, OnMesh.Location);
				}
			}
			// The lead on no gathered island (or none gathered): the navmesh's nearest point to the target, on any island.
			if (Island < 0)
			{
				bOnMesh = NavData && Nav->ProjectPointToNavigation(TargetCm, OnMesh, kEdgeNavExtent, NavData);
			}
			const FString OnIsland = Island >= 0 ? FString::Printf(TEXT("on the lead's island #%d"), Island + 1)
				: TourIslands	 ? FString(TEXT("on any island (the lead stands on none of the navmesh's islands)"))
								 : FString(TEXT("on any island (no islands gathered)"));
			if (!bOnMesh)
			{
				bTourStopNoNav = true;
				UE_LOG(LogForgottenThird, Warning,
					TEXT("World %s: edge stop %s (leg %d/%d): no navmesh within %.0f m of the target %s; the push starts where the lead stands."), *WorldId,
					*TourStopIds[Stop], TourLegNumber(), TourLegTotal, kEdgeNavExtent.X / 100.0, *OnIsland);
				BeginStopPush(Pos, Target, Feet, Game);
				return;
			}
			TourStopAim = ToGround(OnMesh.Location);
			TourStopAimFloor = OnMesh.Location.Z;
			float AimX = 0.f;
			float AimY = 0.f;
			TourPlanXY(TourStopAim, AimX, AimY);
			UE_LOG(LogForgottenThird, Display,
				TEXT("World %s: edge stop %s (leg %d/%d): the walk aims at (%.1f, %.1f) m in the %s frame, z %.0f cm, %s, %.1f m from the target ")
				TEXT("(%.1f m across the ground)."),
				*WorldId, *TourStopIds[Stop], TourLegNumber(), TourLegTotal, AimX, AimY, TourFrame(), OnMesh.Location.Z, *OnIsland,
				FVector::Dist(OnMesh.Location, TargetCm) / 100.0, FVector2D(TourStopAim.x - Target.x, TourStopAim.y - Target.y).Size());
		}
		// The cap starts from the straight line; the walk's first full path re-sets it (the Walk case).
		TourStopStraight = FVector2D(TourStopAim.x - Pos.x, TourStopAim.y - Pos.y).Size();
		TourStopCap = ftcore::tourLegCapSeconds(TourStopStraight);
		bTourStopFullPath = false;
		bPilotWideSearch = true;
		TourStopPhase = static_cast<uint8>(ETourStopPhase::Walk);
		TourPhaseAt = Game;
		return;
	}
	case ETourStopPhase::Walk:
	{
		const bool bEdge = Kind == ftcore::TourStopKind::Edge;
		if (AimDist <= (bEdge ? kEdgeWalkReach : kTourReach))
		{
			bPilotWideSearch = false;
			if (bEdge)
			{
				BeginStopPush(Pos, Target, Feet, Game);
				return;
			}
			++TourStopsReached;
			UE_LOG(LogForgottenThird, Display, TEXT("World %s: reached stop %s (leg %d/%d) at %.1f s game time, %.1f s on the leg, feet at z %.0f cm (the stop's %.0f cm)."),
				*WorldId, *TourStopIds[Stop], TourLegNumber(), TourLegTotal, Game, Game - TourLegStartAt, Feet, TargetCm.Z);
			EndStopLeg(Stop, Game);
			return;
		}
		PilotWalk(Player, Pos, TourStopAim, Spot, DeltaSeconds, true, TOptional<double>(TourStopAimFloor), true);
		// The walk's first full path re-sets its cap by that path's length (ftcore::tourLegBudget: never under the straight
		// line's), still timed from the walk's start; a path over kTourDetourFactor times the straight line is noted once
		// for the plan's owner, never a fail. A partial path or none keeps the straight line's cap.
		if (!bTourStopFullPath && PilotTarget == Spot && PilotPathLeft >= 0.f)
		{
			bTourStopFullPath = true;
			const ftcore::TourLegBudget Budget = ftcore::tourLegBudget(TourStopStraight, PilotPathLeft, true);
			TourStopCap = Budget.capSeconds;
			UE_LOG(LogForgottenThird, Display,
				TEXT("World %s: stop %s (leg %d/%d): a full path of %.1f m (the straight line %.1f m) at %.1f s on the walk; its cap is now %.0f s."), *WorldId,
				*TourStopIds[Stop], TourLegNumber(), TourLegTotal, PilotPathLeft, TourStopStraight, Game - TourPhaseAt, TourStopCap);
			if (Budget.longDetour)
			{
				UE_LOG(LogForgottenThird, Display,
					TEXT("World %s: INFO stop %s (leg %d/%d): its full path, %.1f m, is %.1f times its straight line of %.1f m (over %.0f), for the plan's owner."),
					*WorldId, *TourStopIds[Stop], TourLegNumber(), TourLegTotal, PilotPathLeft, PilotPathLeft / FMath::Max(TourStopStraight, 0.01),
					TourStopStraight, ftcore::kTourDetourFactor);
			}
		}
		// No walk runs past its cap (ftcore::tourLegBudget's, from the straight line it started on or its first full path).
		if (!bTourLegCapped && !bPilotGaveUp && PilotTarget == Spot && Game - TourPhaseAt > TourStopCap)
		{
			bTourLegCapped = true;
			LogPilotStuck(AimDist, Spot, FString::Printf(TEXT("%.0f s on the walk, past its cap of %.0f s"), Game - TourPhaseAt, TourStopCap));
			bPilotGaveUp = true;
		}
		// A reach stop given up without -WorldQuitOnDone stays put, as a district leg does; an edge stop's walk given up
		// counts as given up, and the edge is judged from where the lead stands.
		if (!bPilotGaveUp || PilotTarget != Spot || (!bEdge && !bTourQuitOnDone))
		{
			return;
		}
		UE_LOG(LogForgottenThird, Error, TEXT("World %s: gave up on stop %s (leg %d/%d), %.1f m short, at %.1f s game time."), *WorldId,
			*TourStopIds[Stop], TourLegNumber(), TourLegTotal, AimDist, Game);
		LogLegStopped(Player, Pos);
		CountTourMiss();
		bPilotWideSearch = false;
		if (bEdge)
		{
			bTourStopWalkShort = true;
			BeginStopPush(Pos, Target, Feet, Game);
			return;
		}
		TourSetDownStop = Stop;
		TourSetDownYaw = static_cast<float>(Player.GetActorRotation().Yaw);
		EndStopLeg(Stop, Game);
		return;
	}
	case ETourStopPhase::Push:
	{
		// Straight at the target, no navmesh; once the lead is at it, on the way it was going.
		if (!bTourPushLocked)
		{
			const FVector2D ToTarget(Target.x - Pos.x, Target.y - Pos.y);
			if (ToTarget.Size() > kPushAimMetres)
			{
				TourPushDir = ToTarget.GetSafeNormal();
			}
			else
			{
				bTourPushLocked = true;
			}
		}
		Player.AddMovementInput(FVector(TourPushDir.X, TourPushDir.Y, 0.0), 1.f);
		TourPushClosest = FMath::Min(TourPushClosest, Dist);
		TourPushLowFeet = FMath::Min(TourPushLowFeet, Feet);
		const bool bEdge = Kind == ftcore::TourStopKind::Edge;
		if (Game - TourPhaseAt < (bEdge ? kEdgePushSeconds : kPushSeconds))
		{
			return;
		}
		if (bEdge)
		{
			JudgeEdgeStop(Player, Stop);
			EndStopLeg(Stop, Game);
			return;
		}
		float PlanX = 0.f;
		float PlanY = 0.f;
		TourPlanXY(Pos, PlanX, PlanY);
		const FString Fell =
			TourPushStartFeet - TourPushLowFeet > kStopFellCm ? FString::Printf(TEXT("; it fell %.1f m on the push"), (TourPushStartFeet - TourPushLowFeet) / 100.0) : FString();
		if (TourPushClosest > kPushHeldMetres)
		{
			++TourPushHeld;
			UE_LOG(LogForgottenThird, Display,
				TEXT("World %s: push stop %s (leg %d/%d): held, %.1f m from the target at the closest; the lead at (%.1f, %.1f) m in the %s frame, feet z %.2f m%s."),
				*WorldId, *TourStopIds[Stop], TourLegNumber(), TourLegTotal, TourPushClosest, PlanX, PlanY, TourFrame(), Feet / 100.0, *Fell);
		}
		else
		{
			++TourGotThrough;
			UE_LOG(LogForgottenThird, Error,
				TEXT("World %s: push stop %s (leg %d/%d): GOT THROUGH, %.1f m from the target at the closest (held needs over %.1f m); the lead at (%.1f, %.1f) m ")
				TEXT("in the %s frame, feet z %.2f m%s."),
				*WorldId, *TourStopIds[Stop], TourLegNumber(), TourLegTotal, TourPushClosest, kPushHeldMetres, PlanX, PlanY, TourFrame(), Feet / 100.0, *Fell);
		}
		EndStopLeg(Stop, Game);
		return;
	}
	case ETourStopPhase::Still:
	{
		// HighResShot writes the file a frame or more later: look for it a few times a second, a few seconds at most.
		const double Real = Now();
		if (Real < TourStillCheckAt)
		{
			return;
		}
		TourStillCheckAt = Real + kStillCheckSeconds;
		const FDateTime Stamp = IFileManager::Get().GetTimeStamp(*TourStillFile);
		if (Stamp != FDateTime::MinValue() && Stamp > TourStillOldStamp)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("World %s: still for stop %s saved: %s."), *WorldId, *TourStopIds[Stop], *TourStillFile);
			NextTourLeg(Game);
			return;
		}
		if (Real < TourStillUntil)
		{
			return;
		}
		UE_LOG(LogForgottenThird, Warning, TEXT("World %s: still for stop %s not on disk after %.0f s: %s."), *WorldId, *TourStopIds[Stop], kStillWaitSeconds,
			*TourStillFile);
		NextTourLeg(Game);
		return;
	}
	}
}

void AFTExploreDirector::BeginStopPush(ftcore::Vec2 Pos, ftcore::Vec2 Target, double Feet, double Game)
{
	// Steer at the target; a lead already at it pushes on the way out of the square across the stop's edge.
	const int32 Stop = TourStopOrder[TourLeg - TourCount];
	const int32 Edge = EdgeIndex(TourStopEdges[Stop]);
	const FVector2D ToTarget(Target.x - Pos.x, Target.y - Pos.y);
	const double Away = ToTarget.Size();
	bTourPushLocked = Away <= kPushAimMetres;
	TourPushDir = !bTourPushLocked ? ToTarget.GetSafeNormal() : Edge >= 0 ? FVector2D(kEdgeOutX[Edge], kEdgeOutY[Edge]) : FVector2D(1.0, 0.0);
	TourPushClosest = static_cast<float>(Away);
	TourPushStartFeet = Feet;
	TourPushLowFeet = Feet;
	TourStopPhase = static_cast<uint8>(ETourStopPhase::Push);
	TourPhaseAt = Game;
}

void AFTExploreDirector::JudgeEdgeStop(const AFTExploreCharacter& Player, int32 Stop)
{
	// What stopped the lead: a capsule a little narrower than the lead's, its bottom lifted by half a step so the floor's
	// small rises don't count, swept kEdgeProbeMetres ahead on the pawn channel (what stops the lead), then the ground
	// past a hidden wall, or along the probe when nothing (or only walkable ground) stood in the way. Once a leg.
	UWorld* World = GetWorld();
	const UCharacterMovementComponent* Move = Player.GetCharacterMovement();
	const float Radius = Player.GetSimpleCollisionRadius();
	const float Half = Player.GetSimpleCollisionHalfHeight();
	const float StepUp = Move ? Move->MaxStepHeight : 45.f;
	const FVector At = Player.GetActorLocation();
	const double FeetCm = At.Z - Half;
	const FVector Dir(TourPushDir.X, TourPushDir.Y, 0.0);
	const float ProbeRadius = FMath::Max(Radius - 5.f, 5.f);
	const float ProbeHalf = FMath::Max(Half - StepUp * 0.5f, ProbeRadius);
	const FVector Centre = At + FVector(0.0, 0.0, Half - ProbeHalf);
	const double ProbeCm = ftcore::kEdgeProbeMetres * 100.0;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(FTTourEdge), false, &Player);
	for (const TObjectPtr<AFTPartyFollower>& Follower : Followers)
	{
		if (Follower)
		{
			Params.AddIgnoredActor(Follower.Get());
		}
	}
	FHitResult Hit;
	const bool bHit = World
		&& World->SweepSingleByChannel(Hit, Centre, Centre + Dir * ProbeCm, FQuat::Identity, ECC_Pawn, FCollisionShape::MakeCapsule(ProbeRadius, ProbeHalf), Params);
	ftcore::EdgeProbe Probe;
	Probe.walkableNormalZ = Move ? Move->GetWalkableFloorZ() : 0.71;
	Probe.feetZ = FeetCm / 100.0;
	Probe.hasSea = bHasSeaLevel;
	Probe.seaLevel = SeaLevel / 100.0;
	const AActor* HitActor = bHit ? Hit.GetActor() : nullptr;
	const UPrimitiveComponent* HitComponent = bHit ? Hit.GetComponent() : nullptr;
	if (bHit)
	{
		// The Landscape's collision (a runtime build has no Landscape module here, so it is told by its class's name).
		static const FName HiddenWallTag(TEXT("FTHiddenWall"));
		static const FName LandscapeCollision(TEXT("LandscapeHeightfieldCollisionComponent"));
		bool bLandscape = false;
		for (const UClass* Class = HitComponent ? HitComponent->GetClass() : nullptr; Class && !bLandscape; Class = Class->GetSuperClass())
		{
			bLandscape = Class->GetFName() == LandscapeCollision;
		}
		Probe.hit = HitActor && HitActor->ActorHasTag(HiddenWallTag) ? ftcore::EdgeHit::HiddenWall
			: bLandscape																? ftcore::EdgeHit::Landscape
																						: ftcore::EdgeHit::Built;
		Probe.hitNormalZ = Hit.ImpactNormal.Z;
	}
	// Down-traces on the visibility channel, which the hidden walls don't block.
	const auto GroundAt = [World, FeetCm, &Params](const FVector& Point, double& Z)
	{
		FHitResult Down;
		if (!World
			|| !World->LineTraceSingleByChannel(Down, FVector(Point.X, Point.Y, FeetCm + kEdgeGroundAboveCm),
				FVector(Point.X, Point.Y, FeetCm - kEdgeGroundBelowCm), ECC_Visibility, Params))
		{
			return false;
		}
		Z = Down.ImpactPoint.Z;
		return true;
	};
	bool bGroundLooked = false;
	if (Probe.hit == ftcore::EdgeHit::HiddenWall)
	{
		bGroundLooked = true;
		Params.AddIgnoredActor(HitActor);
		double Z = 0.0;
		Probe.groundFound = GroundAt(Hit.ImpactPoint + Dir * kEdgeWallPastCm, Z);
		Probe.groundZ = Z / 100.0;
	}
	else if (Probe.hit == ftcore::EdgeHit::None || (Probe.hit == ftcore::EdgeHit::Landscape && Probe.hitNormalZ >= Probe.walkableNormalZ))
	{
		bGroundLooked = true;
		Probe.groundFound = true;
		double Low = TNumericLimits<double>::Max();
		for (double Along = Radius + 25.0; Along <= ProbeCm + 0.5; Along += kEdgeGroundStepCm)
		{
			double Z = 0.0;
			if (!GroundAt(At + Dir * Along, Z))
			{
				Probe.groundFound = false;
				break;
			}
			Low = FMath::Min(Low, Z);
		}
		Probe.groundZ = Probe.groundFound ? Low / 100.0 : 0.0;
	}
	const ftcore::EdgeCause Cause = ftcore::judgeEdge(Probe);
	const bool bMet = ftcore::edgeCauseMet(Cause);
	const uint8 Letter = TourStopEdges[Stop];
	const int32 Edge = EdgeIndex(Letter);
	if (Edge >= 0)
	{
		TourEdges[Edge].add(Cause);
	}
	TourEdgesMet += bMet ? 1 : 0;
	TourBareWalls += Cause == ftcore::EdgeCause::BareHiddenWall ? 1 : 0;
	TourUnjudged += Cause == ftcore::EdgeCause::Unjudged ? 1 : 0;

	// One line for the leg (leg end: it may allocate).
	float PlanX = 0.f;
	float PlanY = 0.f;
	TourPlanXY(ToGround(At), PlanX, PlanY);
	const ftcore::Vec2 Target = ToGround(TourStopTargets[Stop]);
	const double FromTarget = FVector2D(Target.x - At.X / 100.0, Target.y - At.Y / 100.0).Size();
	const TCHAR* const WalkNote = bTourStopNoNav ? TEXT("; no navmesh near the target, so it pushed from where it stood")
		: bTourStopWalkShort					 ? TEXT("; its walk gave up short of its aim")
												 : TEXT("");
	FString Swept;
	if (!bHit)
	{
		Swept = FString::Printf(TEXT("nothing within %.1f m"), ftcore::kEdgeProbeMetres);
	}
	else
	{
		const FString Label = HitActor ? HitActor->GetActorNameOrLabel() : HitComponent ? HitComponent->GetName() : FString(TEXT("something"));
		const FString What = Probe.hit == ftcore::EdgeHit::HiddenWall ? FString(TEXT(" (a hidden wall)"))
			: Probe.hit == ftcore::EdgeHit::Landscape
			? FString::Printf(TEXT(" (the ground, its normal z %.2f, walkable from %.2f)"), Probe.hitNormalZ, Probe.walkableNormalZ)
			: FString();
		Swept = FString::Printf(TEXT("%s%s at %.1f m"), *Label, *What, Hit.Distance / 100.0);
	}
	const FString Ground = !bGroundLooked ? FString(TEXT("the ground past it not looked at"))
		: !Probe.groundFound				? FString(TEXT("no ground found"))
		: Probe.hasSea ? FString::Printf(TEXT("ground at z %.2f m (the sea's level %.2f m)"), Probe.groundZ, Probe.seaLevel)
					   : FString::Printf(TEXT("ground at z %.2f m"), Probe.groundZ);
	const FString Fell = TourPushStartFeet - TourPushLowFeet > kStopFellCm
		? FString::Printf(TEXT("; it fell %.1f m on the push"), (TourPushStartFeet - TourPushLowFeet) / 100.0)
		: FString();
	const FString Line = FString::Printf(
		TEXT("World %s: edge stop %s (leg %d/%d, edge %c): %s, %s; the lead at (%.1f, %.1f) m in the %s frame, feet z %.2f m, %.1f m from the target%s; ")
		TEXT("the sweep hit %s; %s%s."),
		*WorldId, *TourStopIds[Stop], TourLegNumber(), TourLegTotal, Letter ? static_cast<TCHAR>(Letter) : TEXT('?'), bMet ? TEXT("met") : TEXT("FAIL"),
		*FT::ToFString(ftcore::edgeCauseName(Cause)), PlanX, PlanY, TourFrame(), Probe.feetZ, FromTarget, WalkNote, *Swept, *Ground, *Fell);
	if (bMet)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("%s"), *Line);
	}
	else
	{
		UE_LOG(LogForgottenThird, Error, TEXT("%s"), *Line);
	}
}

void AFTExploreDirector::EndStopLeg(int32 Stop, double Game)
{
	// A stop marked for a still takes it here, where the leg ended, before the tour goes on.
	bPilotWideSearch = false;
	if (!TourStopStills[Stop])
	{
		NextTourLeg(Game);
		return;
	}
	if (!FApp::CanEverRender())
	{
		UE_LOG(LogForgottenThird, Display, TEXT("World %s: still for stop %s skipped: no renderer (-NullRHI)."), *WorldId, *TourStopIds[Stop]);
		NextTourLeg(Game);
		return;
	}
	if (TourStillsDir.IsEmpty())
	{
		UE_LOG(LogForgottenThird, Display, TEXT("World %s: still for stop %s skipped: no -WorldTourStills=<dir>."), *WorldId, *TourStopIds[Stop]);
		NextTourLeg(Game);
		return;
	}
	// The game viewport handles HighResShot; the engine's own Exec doesn't.
	UGameViewportClient* Viewport = GEngine ? GEngine->GameViewport.Get() : nullptr;
	if (!Viewport)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("World %s: still for stop %s skipped: no game viewport."), *WorldId, *TourStopIds[Stop]);
		NextTourLeg(Game);
		return;
	}
	TourStillFile = FPaths::Combine(TourStillsDir, TourStopIds[Stop] + TEXT(".png"));
	TourStillOldStamp = IFileManager::Get().GetTimeStamp(*TourStillFile);
	Viewport->Exec(GetWorld(), *FString::Printf(TEXT("HighResShot 1600x900 filename=\"%s\""), *TourStillFile), *GLog);
	UE_LOG(LogForgottenThird, Display, TEXT("World %s: still for stop %s requested: %s."), *WorldId, *TourStopIds[Stop], *TourStillFile);
	TourStopPhase = static_cast<uint8>(ETourStopPhase::Still);
	const double Real = Now();
	TourStillUntil = Real + kStillWaitSeconds;
	TourStillCheckAt = Real + kStillCheckSeconds;
}

void AFTExploreDirector::LogLegStopped(const AFTExploreCharacter& Player, ftcore::Vec2 Pos) const
{
	// Where it stopped and what the pilot's last navmesh query answered, so the stall can be placed without a rerun.
	const FString PathEnd = PilotPathState > 1
		? FString::Printf(TEXT(", ending %.1f m from the goal at z %.0f cm"),
			  FVector2D::Distance(FVector2D(PilotPathEnd), FVector2D(PilotPathGoal)) / 100.0, PilotPathEnd.Z)
		: FString();
	UE_LOG(LogForgottenThird, Error,
		TEXT("World %s: leg %d stopped with the lead at (%.1f, %.1f) m in the engine frame, feet at z %.0f cm; the goal asked at z %.0f cm; ")
		TEXT("the last query found %s (%d points)%s%s."),
		*WorldId, TourLegNumber(), Pos.x, Pos.y, Player.GetActorLocation().Z - Player.GetSimpleCollisionHalfHeight(), PilotPathGoal.Z,
		kPilotPathStates[FMath::Min<int32>(PilotPathState, 3)], PilotPath.Num(), *PathEnd,
		bPilotPathLimit ? TEXT("; its search ran out of nodes") : TEXT(""));
}

void AFTExploreDirector::CountTourMiss()
{
	TourMissLegs.Add(TourLegNumber()); // reserved for every leg when the tour starts
	++TourMisses;
}

bool AFTExploreDirector::NextLegSetsDown() const
{
	const int32 Next = TourLeg + 1;
	if (Next < TourCount || Next >= TourEndLeg)
	{
		return false;
	}
	const int32 Stop = TourStopOrder[Next - TourCount];
	return TourStopHasStart.IsValidIndex(Stop) && TourStopHasStart[Stop];
}

void AFTExploreDirector::QueueStopSetDown(const FVector& At, float Yaw)
{
	WorldSpawn = At;
	bWorldSpawnOnFloor = true;
	bWorldSpawnFromStart = false;
	WorldSpawnRotation = FRotator(0.f, Yaw, 0.f);
	bWorldSpawnPending = true;
}

void AFTExploreDirector::TourPlanXY(ftcore::Vec2 Engine, float& X, float& Y) const
{
	// The plan frame: x east from the square's west side, y north from its south side (FTBuildMassingWorld).
	const bool bPlan = PlanSide > 0.f;
	X = bPlan ? Engine.x + PlanSide * 0.5f : Engine.x;
	Y = bPlan ? PlanSide * 0.5f - Engine.y : Engine.y;
}

const TCHAR* AFTExploreDirector::TourFrame() const
{
	return PlanSide > 0.f ? TEXT("plan") : TEXT("engine");
}

bool AFTExploreDirector::GatherTourIslands()
{
	if (bTourIslandsTried)
	{
		return false;
	}
	bTourIslandsTried = true;
	UWorld* World = GetWorld();
	const UNavigationSystemV1* Nav = World ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr;
	const ARecastNavMesh* Recast = Nav ? Cast<const ARecastNavMesh>(Nav->GetDefaultNavDataInstance()) : nullptr;
	if (!Recast)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("World %s: no Recast navmesh to gather islands from; the edge walks aim at the navmesh's nearest point, on any island."),
			*WorldId);
		return false;
	}
	// As the map builder's coverage gathers them (FTGatherNavIslands), but in engine metres: the same polys, links and
	// islands, numbered alike (largest first), with the polys under the sea left out.
	const double Began = FPlatformTime::Seconds();
	TourIslands = MakeUnique<FFTNavIslands>();
	FTGatherNavIslands(*Recast, [](const FVector& V) { return ftcore::MassingVec{V.X / 100.0, V.Y / 100.0, V.Z / 100.0}; },
		bHasSeaLevel ? SeaLevel / 100.0 : ftcore::kNoSea, *TourIslands);
	UE_LOG(LogForgottenThird, Display,
		TEXT("World %s: the navmesh's islands for the edge walks: %d polys in %d tiles, %d of them left out under the sea, %d islands; gathered in %.1f s."),
		*WorldId, TourIslands->Gathered, TourIslands->Tiles, static_cast<int32>(TourIslands->UnderSea.polys),
		static_cast<int32>(TourIslands->Set.islands.size()), FPlatformTime::Seconds() - Began);
	return true;
}

void AFTExploreDirector::NextTourLeg(double Game)
{
	bPilotWideSearch = false;
	TourStopPhase = static_cast<uint8>(ETourStopPhase::Begin);
	// A reach stop given up sets the lead down on its target for the next leg, as a district leg does on its spawn.
	if (TourSetDownStop >= 0 && TourLeg + 1 < TourEndLeg && !NextLegSetsDown())
	{
		QueueStopSetDown(TourStopTargets[TourSetDownStop], TourSetDownYaw);
		UE_LOG(LogForgottenThird, Display, TEXT("World %s: leg %d given up; the lead is set down on stop %s's target for leg %d."), *WorldId,
			TourLegNumber(), *TourStopIds[TourSetDownStop], TourLegNumber() + 1);
	}
	TourSetDownStop = -1;
	if (++TourLeg < TourEndLeg)
	{
		return;
	}
	EndWorldTour(Game);
}

void AFTExploreDirector::EndWorldTour(double Game)
{
	bWorldTourDone = true;
	UGameplayStatics::SetGlobalTimeDilation(this, 1.f);
	// Each edge's tally first, once, when the tour ends.
	for (int32 e = 0; e < static_cast<int32>(UE_ARRAY_COUNT(TourEdges)); ++e)
	{
		const ftcore::EdgeTally& Tally = TourEdges[e];
		if (Tally.legs == 0)
		{
			continue;
		}
		const FString Summary =
			FString::Printf(TEXT("World %s: EDGE %c: %d of %d met a cause (cliff %d, water %d, drop %d, built wall %d); bare hidden wall %d; unjudged %d."),
				*WorldId, kEdgeLetters[e], Tally.met(), Tally.legs, Tally.cliff, Tally.water, Tally.drop, Tally.built, Tally.bare, Tally.unjudged);
		if (Tally.bare == 0 && Tally.unjudged == 0)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("%s"), *Summary);
		}
		else
		{
			UE_LOG(LogForgottenThird, Error, TEXT("%s"), *Summary);
		}
	}
	FString Legs; // once, when the tour ends
	for (int32 i = 0; i < TourMissLegs.Num(); ++i)
	{
		Legs += FString::Printf(TEXT("%s%d"), i ? TEXT(", ") : TEXT(""), TourMissLegs[i]);
	}
	const double Real = Now() - TourStart;
	if (TourStopOrder.IsEmpty() && TourWetLegs == 0)
	{
		// The district legs alone, as before.
		if (TourMisses == 0)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("World %s: TOUR DONE, all %d districts in %d legs, %.1f s game time (%.1f s real)."), *WorldId,
				static_cast<int32>(Layout->districtCount()), TourCount, Game, Real);
			if (bTourQuitOnDone)
			{
				FPlatformMisc::RequestExit(false, TEXT("WorldTour"));
			}
			return;
		}
		UE_LOG(LogForgottenThird, Error, TEXT("World %s: TOUR ENDED, %d of %d legs given up (legs %s), %.1f s game time (%.1f s real)."), *WorldId,
			TourMisses, TourCount, *Legs, Game, Real);
		if (bTourQuitOnDone)
		{
			FTRequestExit(1, TEXT("WorldTour"));
		}
		return;
	}
	const int32 Stops = TourStopsRun[0] + TourStopsRun[1] + TourStopsRun[2];
	const FString Counts = FString::Printf(TEXT("%d legs: %d district legs, %d stops (reach %d, reached %d; edge %d, met a cause %d; push %d, held %d)"),
		TourLegTotal, TourCount - TourFirstLeg, Stops, TourStopsRun[0], TourStopsReached, TourStopsRun[1], TourEdgesMet, TourStopsRun[2], TourPushHeld);
	const int32 Fails = TourMisses + TourBareWalls + TourUnjudged + TourGotThrough + TourWetLegs;
	if (Fails == 0)
	{
		UE_LOG(LogForgottenThird, Display,
			TEXT("World %s: TOUR DONE, %s; fails: gave up 0, bare hidden wall 0, unjudged 0, got through 0, wet 0; %.1f s game time (%.1f s real)."),
			*WorldId, *Counts, Game, Real);
		if (bTourQuitOnDone)
		{
			FPlatformMisc::RequestExit(false, TEXT("WorldTour"));
		}
		return;
	}
	const FString GaveUp = TourMisses > 0 ? FString::Printf(TEXT("gave up %d (legs %s)"), TourMisses, *Legs) : FString(TEXT("gave up 0"));
	UE_LOG(LogForgottenThird, Error,
		TEXT("World %s: TOUR ENDED, %s; %d fails: %s, bare hidden wall %d, unjudged %d, got through %d, wet %d; %.1f s game time (%.1f s real)."),
		*WorldId, *Counts, Fails, *GaveUp, TourBareWalls, TourUnjudged, TourGotThrough, TourWetLegs, Game, Real);
	if (bTourQuitOnDone)
	{
		FTRequestExit(1, TEXT("WorldTour"));
	}
}

FString AFTExploreDirector::WorldName(int32 World) const
{
	const UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
	if (!GI || World < 0 || World >= static_cast<int32>(GI->GetWorlds().worlds.size()))
	{
		return FString();
	}
	return FT::ToFString(GI->GetWorlds().worlds[static_cast<size_t>(World)].id);
}

void AFTExploreDirector::BeginOverworld()
{
	if (!bOverworld)
	{
		return;
	}
	const UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
	if (!GI)
	{
		return;
	}
	const ftcore::WorldTable& Worlds = GI->GetWorlds();
	Overworld = MakeUnique<ftcore::OverworldLayout>();
	std::string Error;
	if (!ftcore::generateOverworldLayout(Worlds, *Overworld, &Error))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("Overworld: %s"), *FT::ToFString(Error).TrimEnd());
		Overworld.Reset();
		return;
	}
	const int32 Count = static_cast<int32>(Overworld->nodeCount());
	UE_LOG(LogForgottenThird, Display, TEXT("Overworld: %d worlds, %d roads, %d emblem blocks, %d props over %.0f m."), Count,
		static_cast<int32>(Overworld->roadCount()), static_cast<int32>(Overworld->blockCount()),
		static_cast<int32>(Overworld->propCount()), Overworld->side());

	// Open worlds on a free walk: those whose first placed scene the story has reached; all of them
	// when the story isn't on a scene (a walk started from the map itself).
	OpenWorlds = (1u << Count) - 1u;
	const UFTStorySubsystem* Story = GI->GetSubsystem<UFTStorySubsystem>();
	if (Story && Story->IsLoaded() && Story->GetRunner().state() != ftcore::StoryRunner::State::Idle)
	{
		const ftcore::StoryDatabase& Db = Story->GetDatabase();
		const std::string_view At = Story->GetRunner().position().scene;
		std::vector<std::string_view> Order;
		Order.reserve(Db.sceneCount());
		size_t Reached = 0;
		for (uint32 I = 0; I < static_cast<uint32>(Db.sceneCount()); ++I)
		{
			Order.push_back(Db.view(Db.scene(I).id));
			if (Order.back() == At)
			{
				Reached = I;
			}
		}
		std::vector<size_t> First;
		ftcore::worldFirstScenes(Worlds, Order, First);
		OpenWorlds = ftcore::worldsOpen(First, Reached);
	}

	// Spawn at a gate, facing the way on: the hop's start, or world 0's.
	const FFTStoryCarry& Carry = GI->StoryCarry;
	const bool bStoryStep = Carry.bValid && !Carry.bDone && Carry.Screen == ftcore::GameplayScreen::Field;
	ftcore::Vec2 Spawn = Overworld->node(0).gate;
	float Yaw = Overworld->gateYaw(0);
	if (bStoryStep)
	{
		const FTCHARToUTF8 FromUtf8(*Carry.FromWorld);
		const FTCHARToUTF8 ToUtf8(*Carry.World);
		const int32 From = Worlds.findWorld(std::string_view(FromUtf8.Get(), static_cast<size_t>(FromUtf8.Length())));
		const int32 To = Worlds.findWorld(std::string_view(ToUtf8.Get(), static_cast<size_t>(ToUtf8.Length())));
		bHop = From >= 0 && To >= 0 && ftcore::overworldRoute(*Overworld, static_cast<size_t>(From), static_cast<size_t>(To), Hop);
		if (!bHop && To < 0)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("Overworld: '%s' is not a world in worlds.json (%s); the overworld is a free walk."),
				*Carry.World, *Carry.Scene);
		}
		else if (!bHop)
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("Overworld: no way from '%s' to '%s' for %s; entering '%s' straight away."),
				*Carry.FromWorld, *Carry.World, *Carry.Scene, *Carry.World);
			bEntering = true;
			FTimerHandle Timer;
			GetWorldTimerManager().SetTimer(Timer, FTimerDelegate::CreateWeakLambda(this, [this, To]()
			{
				bEntering = false;
				EnterWorld(To);
			}), 0.1f, false);
			return;
		}
		else
		{
			bAutoPlay = bAutoPlay || Carry.bAutoPlay;
			HopPoint = 0;
			Spawn = Hop.start;
			Yaw = Hop.startYaw;
			StoryWalkStart = GetWorld()->GetTimeSeconds();
			SetBanner(FString::Printf(TEXT("To %s"), *Carry.World));
			if (bAutoPlay && IsAlphaFast())
			{
				UGameplayStatics::SetGlobalTimeDilation(this, 8.f);
			}
			UE_LOG(LogForgottenThird, Display, TEXT("Overworld: hop from %s to %s for %s beat %d (%d gates on the way)."),
				*Carry.FromWorld, *Carry.World, *Carry.Scene, Carry.Beat, static_cast<int32>(Hop.pointCount));
		}
	}
	WorldSpawn = FVector(Spawn.x * 100.0, Spawn.y * 100.0, 0.0);
	WorldSpawnRotation = FRotator(0.f, FMath::RadiansToDegrees(Yaw), 0.f);
	bWorldSpawnOnFloor = false;
	bWorldSpawnFromStart = false;
	bWorldSpawnPending = true;

	bWorldTour = !bStoryStep && FParse::Param(FCommandLine::Get(), TEXT("OverworldAutoPlay"));
	if (!bWorldTour)
	{
		return;
	}
	// Every gate in turn from world 0's, along the roads.
	OverTourCount = 0;
	OverTour[OverTourCount++] = 0;
	for (int32 To = 1; To < Count; ++To)
	{
		uint8 Way[ftcore::OverworldLayout::kMaxNodes];
		const size_t N = Overworld->path(OverTour[OverTourCount - 1], static_cast<size_t>(To), Way, UE_ARRAY_COUNT(Way));
		for (size_t K = 1; K < N && OverTourCount < static_cast<int32>(UE_ARRAY_COUNT(OverTour)); ++K)
		{
			OverTour[OverTourCount++] = Way[K];
		}
	}
	TourLeg = 1; // the walk starts at the first gate
	TourStart = Now();
	TourGameStart = GetWorld()->GetTimeSeconds();
	if (IsAlphaFast())
	{
		UGameplayStatics::SetGlobalTimeDilation(this, 8.f);
	}
	UE_LOG(LogForgottenThird, Display, TEXT("Overworld: tour of %d gates over the roads."), OverTourCount);
}

void AFTExploreDirector::UpdateOverworldLine(ftcore::Vec2 Pos)
{
	const int32 At = Overworld->nodeAt(Pos);
	if (At == OverLineNode && !WorldLine.IsEmpty())
	{
		return;
	}
	OverLineNode = At;
	if (At >= 0 && (bHop ? At == Hop.to : ((OpenWorlds >> At) & 1u) != 0))
	{
		WorldLine = FString::Printf(TEXT("%s  E  Enter"), *WorldName(At));
	}
	else if (At >= 0 && !bHop)
	{
		WorldLine = FString::Printf(TEXT("%s  closed"), *WorldName(At));
	}
	else if (bHop)
	{
		WorldLine = FString::Printf(TEXT("to %s"), *WorldName(Hop.to));
	}
	else
	{
		WorldLine = TEXT("open road");
	}
}

void AFTExploreDirector::TickOverworld(AFTExploreCharacter& Player, float DeltaSeconds)
{
	TickFollowers(Player, DeltaSeconds);
	const ftcore::Vec2 Pos = ToGround(Player.GetActorLocation());
	UpdateOverworldLine(Pos);
	if (bEntering)
	{
		return;
	}
	if (bHop)
	{
		if (!bAutoPlay)
		{
			return;
		}
		// The roads run straight gate to gate and nothing stands on them, so no navmesh is needed.
		const ftcore::Vec2 Target = Hop.points[static_cast<size_t>(HopPoint)];
		if (FVector2D(Target.x - Pos.x, Target.y - Pos.y).Size() > ftcore::OverworldLayout::kGateReach)
		{
			PilotWalk(Player, Pos, Target, kOverTargetBase + HopPoint, DeltaSeconds, false);
			return;
		}
		if (++HopPoint >= static_cast<int32>(Hop.pointCount))
		{
			EnterWorld(Hop.to);
		}
		return;
	}
	if (!bWorldTour || bWorldTourDone || TourLeg >= OverTourCount)
	{
		return;
	}
	const int32 Node = OverTour[TourLeg];
	const ftcore::Vec2 Target = Overworld->node(static_cast<size_t>(Node)).gate;
	if (FVector2D(Target.x - Pos.x, Target.y - Pos.y).Size() > ftcore::OverworldLayout::kGateReach)
	{
		PilotWalk(Player, Pos, Target, kOverTargetBase + TourLeg, DeltaSeconds, false);
		return;
	}
	const double Game = GetWorld()->GetTimeSeconds() - TourGameStart;
	UE_LOG(LogForgottenThird, Display, TEXT("Overworld: reached the %s gate (leg %d/%d) at %.1f s game time."), *WorldName(Node),
		TourLeg, OverTourCount - 1, Game);
	if (++TourLeg < OverTourCount)
	{
		return;
	}
	bWorldTourDone = true;
	UE_LOG(LogForgottenThird, Display, TEXT("Overworld: OVERWORLD TOUR DONE, all %d gates in %d legs, %.1f s game time (%.1f s real)."),
		static_cast<int32>(Overworld->nodeCount()), OverTourCount - 1, Game, Now() - TourStart);
	UGameplayStatics::SetGlobalTimeDilation(this, 1.f);
	if (bQuitOnComplete || FParse::Param(FCommandLine::Get(), TEXT("WorldQuitOnDone")))
	{
		FPlatformMisc::RequestExit(false, TEXT("OverworldTour"));
	}
}

void AFTExploreDirector::EnterWorld(int32 World)
{
	UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
	if (bEntering || !GI || World < 0 || World >= static_cast<int32>(GI->GetWorlds().worlds.size()))
	{
		return;
	}
	bEntering = true;
	const FString Map = FT::ToFString(GI->GetWorlds().worlds[static_cast<size_t>(World)].map);
	FFTStoryCarry& Carry = GI->StoryCarry;
	if (Carry.bValid && !Carry.bDone && !Carry.FromWorld.IsEmpty())
	{
		// The field step itself plays on the world's map; the carry goes on with it.
		UE_LOG(LogForgottenThird, Display, TEXT("Overworld: hop from %s to %s done after %.1f s game time."), *Carry.FromWorld,
			*Carry.World, GetWorld()->GetTimeSeconds() - StoryWalkStart);
		Carry.FromWorld.Empty();
		++GI->Alpha.hops;
	}
	else
	{
		UE_LOG(LogForgottenThird, Display, TEXT("Overworld: entering %s."), *WorldName(World));
	}
	SetBanner(FString::Printf(TEXT("Entering %s"), *WorldName(World)));
	UGameplayStatics::SetGlobalTimeDilation(this, 1.f);
	FTStep::OpenMap(this, Map);
}

void AFTExploreDirector::NoteStepWalk(AFTExploreCharacter& Player)
{
	const FVector At = Player.GetActorLocation();
	if (bStepLeadSeen)
	{
		StepLeadWalkedCm += FVector::Dist2D(At, StepLeadLast);
	}
	StepLeadLast = At;
	bStepLeadSeen = true;
	if (Followers.Num() > 0 && Followers[0])
	{
		StepFollowMaxCm = FMath::Max(StepFollowMaxCm, FVector::Dist2D(At, Followers[0]->GetActorLocation()));
		++StepFollowFrames;
	}
	for (int32 I = 0; I < FMath::Min(Followers.Num(), kStepFollowNotes); ++I)
	{
		const AFTPartyFollower* Follower = Followers[I];
		if (!Follower)
		{
			continue;
		}
		FFTStepFollowNote& Note = StepFollowNotes[I];
		const FVector Them = Follower->GetActorLocation();
		const double GapCm = FVector::Dist2D(At, Them);
		const bool bFollowerHidden = Follower->IsHidden();
		++Note.Frames;
		if (GapCm > Note.RawMaxCm)
		{
			Note.RawMaxCm = GapCm;
			Note.RawAt = FieldElapsed;
			Note.RawLead = At;
			Note.RawFollower = Them;
			Note.bRawHeld = bPartyHeld;
			Note.bRawHidden = bFollowerHidden;
		}
		if (bPartyHeld)
		{
			++Note.SkippedHeld;
		}
		else if (bFollowerHidden)
		{
			++Note.SkippedHidden;
		}
		else if (GapCm > Note.ShownMaxCm)
		{
			Note.ShownMaxCm = GapCm;
			Note.ShownAt = FieldElapsed;
			Note.ShownLead = At;
			Note.ShownFollower = Them;
		}
	}
	// -LeadSwitchTest (row 2.15): half a second into a field step it presses the lead switch (the switch logs "ExploreDemo:
	// lead is <name>."); a step with no other playable lead tries again on the next one, up to five. Half a second after
	// a switch it presses on until the first lead is back, so the rest of the run plays as before.
	static const bool bSwitchTest = FParse::Param(FCommandLine::Get(), TEXT("LeadSwitchTest"));
	static int32 SwitchStage = 0; // 0 to press, 1 switched (to press back), 2 done
	static int32 SwitchTries = 0;
	static FString SwitchFirst;   // the lead before the press (one string, set once)
	UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
	if (!bSwitchTest || SwitchStage >= 2 || !GI || FieldElapsed <= 0.5f)
	{
		return;
	}
	if (SwitchStage == 0 && !bStepSwitchPressed)
	{
		bStepSwitchPressed = true;
		SwitchFirst = GI->ExploreLead;
		if (SwitchFirst.IsEmpty())
		{
			// The first lead's name is set at the party's first look; empty, the switch back has nothing to find.
			SwitchStage = 2;
			UE_LOG(LogForgottenThird, Warning, TEXT("Party: -LeadSwitchTest: FAULT: the first lead has no name; no switch tried."));
			return;
		}
		Player.SwitchLeadForTest();
		if (GI->ExploreLead != SwitchFirst)
		{
			SwitchStage = 1;
			StepSwitchAt = FieldElapsed;
			UE_LOG(LogForgottenThird, Display, TEXT("Party: -LeadSwitchTest switched the lead from %s to %s."), *SwitchFirst, *GI->ExploreLead);
		}
		else if (++SwitchTries >= 5)
		{
			SwitchStage = 2;
			UE_LOG(LogForgottenThird, Warning, TEXT("Party: -LeadSwitchTest found no other playable lead in %d field steps; no switch proven."), SwitchTries);
		}
		else
		{
			UE_LOG(LogForgottenThird, Display, TEXT("Party: -LeadSwitchTest: no other playable lead on this step (%s stays); tries the next."), *SwitchFirst);
		}
		return;
	}
	if (SwitchStage == 1 && (!bStepSwitchPressed || FieldElapsed > StepSwitchAt + 0.5f))
	{
		for (int32 Press = 0; Press < 4 && GI->ExploreLead != SwitchFirst; ++Press)
		{
			Player.SwitchLeadForTest();
		}
		SwitchStage = 2;
		UE_LOG(LogForgottenThird, Display, TEXT("Party: -LeadSwitchTest switched back: the lead is %s (%s)."), *GI->ExploreLead,
			GI->ExploreLead == SwitchFirst ? TEXT("the first again") : TEXT("NOT the first"));
	}
}
