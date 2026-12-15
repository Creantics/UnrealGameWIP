#include "FTArenaHost.h"

#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "TimerManager.h"
#include "UnrealClient.h"

#include "ForgottenThird.h"
#include "FTArenaFighter.h"
#include "FTArenaHUD.h"
#include "FTArenaRunner.h"
#include "FTExploreCharacter.h"
#include "FTExploreDirector.h"
#include "FTGameInstance.h"
#include "FTPartyFollower.h"
#include "FTStepHost.h"
#include "FTText.h"

#include "ftcore/ArenaLineup.h"
#include "ftcore/SceneStart.h"
#include "ftcore/WorldLayout.h"

#include <cmath>
#include <string>
#include <vector>

namespace
{
// How long the result stays on the screen before the explore character comes back: ftcore::arenaHostHoldDone (the
// autopilot's runs: shorter, but long enough for the last knockout's ragdoll to settle, within a cap).
// -ArenaStepShot: seconds of a story step's fight before its one still.
constexpr float kArenaStepShotAfter = 4.f;
// How far inside the zone's walls a follower stands (metres).
constexpr float kParkMargin = 0.4f;
// The line-up when arenas.json can't give one.
const char* const kHostWave[] = {"brute", "skirmisher", "breaker"};

bool ReadData(const TCHAR* Relative, TArray<uint8>& Bytes)
{
	const FString File = FPaths::ProjectDir() / Relative;
	return IFileManager::Get().FileExists(*File) && FFileHelper::LoadFileToArray(Bytes, *File);
}
} // namespace

AFTArenaHost::AFTArenaHost()
{
	PrimaryActorTick.bCanEverTick = true;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
}

void AFTArenaHost::HostSteps(AFTExploreDirector* Explore)
{
	ExploreDirector = Explore;
	UFTStepHostSubsystem* Hosts = GetWorld() ? GetWorld()->GetSubsystem<UFTStepHostSubsystem>() : nullptr;
	if (Hosts)
	{
		Hosts->Register(EFTStepHost::Arena, FFTStartStepHere::CreateUObject(this, &AFTArenaHost::StartStepHere));
		bRegistered = true;
	}
}

const UFTArenaRunner* AFTArenaHost::GetRunner() const
{
	return (bFighting && Runner && Runner->IsBegun()) ? Runner.Get() : nullptr;
}

void AFTArenaHost::EndPlay(const EEndPlayReason::Type Reason)
{
	if (bRegistered)
	{
		if (UFTStepHostSubsystem* Hosts = GetWorld() ? GetWorld()->GetSubsystem<UFTStepHostSubsystem>() : nullptr)
		{
			Hosts->Unregister(EFTStepHost::Arena, this);
		}
		bRegistered = false;
	}
	// Destroyed mid-fight on a map that stays: the lead gets its body, view and party back. A world being torn down
	// (the director destroys this on its way out, a quit) gets nothing back: nothing may spawn then, the HUD included.
	if (bFighting && Reason == EEndPlayReason::Destroyed && GetWorld() && !GetWorld()->bIsTearingDown)
	{
		EndInPlace();
	}
	else if (bFighting && Runner)
	{
		bFighting = false;
		Runner->End();
	}
	Super::EndPlay(Reason);
}

bool AFTArenaHost::LoadTables()
{
	if (bTablesTried)
	{
		return bTablesLoaded;
	}
	bTablesTried = true;
	TArray<uint8> Bytes;
	std::string Error;
	std::vector<std::string> Warnings;
	if (!ReadData(TEXT("Data/Battle/arena.json"), Bytes) || !ftcore::importArenaTable(FT::BytesAsText(Bytes), Table, &Error, &Warnings))
	{
		// The loader's errors name paths and keys only.
		UE_LOG(LogForgottenThird, Warning, TEXT("Arena: no usable Data/Battle/arena.json for the arena host; the fight uses the built-in one.\n%s"),
			*FT::ToFString(Error));
		Table = ftcore::ArenaTable();
		return false;
	}
	for (const std::string& W : Warnings)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Arena: %s"), *FT::ToFString(W));
	}
	bTablesLoaded = true;
	const UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
	Bytes.Reset();
	Error.clear();
	Warnings.clear();
	if (GI && ReadData(TEXT("Data/Battle/arenas.json"), Bytes)
		&& !ftcore::importArenaZoneTable(FT::BytesAsText(Bytes), Table, GI->GetWorlds(), Zones, &Error, &Warnings))
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Arena: Data/Battle/arenas.json refused; the arena host uses the default line-up:\n%s"),
			*FT::ToFString(Error));
		Zones = ftcore::ArenaZoneTable();
	}
	return true;
}

bool AFTArenaHost::BuildFight(const AFTExploreCharacter& Body, int32 District, const FString& World, ftcore::ArenaDef& Def,
	ftcore::ArenaZoneFit& Fit, std::string& ZoneId, FString& KitId) const
{
	const UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
	// A field patrol's fight is no story step's.
	const FFTStoryCarry* Carry = (!bFieldFight && !bOptionalFight && GI && GI->StoryCarry.bValid && !GI->StoryCarry.bDone) ? &GI->StoryCarry : nullptr;
	// A fight at a scene's start plays in a plain zone about the lead: the generated district's plaza is not on a
	// map built from the world's own plan. So does a field patrol's, where the guard caught the lead, and an optional
	// fight's, on its arena's floor.
	const bool bAtStart = bFieldFight || bOptionalFight || (Carry && Carry->bHasStart);
	const std::string WorldId = bAtStart ? std::string() : FT::ToUtf8(World);
	const AFTExploreDirector* Explore = ExploreDirector.Get();
	const ftcore::WorldLayout* Layout = (Explore && !bAtStart) ? Explore->GetWorldLayout() : nullptr;

	// The zone: the one arenas.json anchors on this district of this world, else the plaza's own, with the default
	// zone's line-up; off a big world, a plain zone about the lead.
	ftcore::ArenaZoneSpec Spec;
	const ftcore::ArenaZoneSpec* Named = nullptr;
	for (const ftcore::ArenaZoneSpec& Z : Zones.zones)
	{
		if (!WorldId.empty() && Z.world == WorldId && Z.district == District)
		{
			Named = &Z;
			break;
		}
	}
	const FVector Feet = Body.GetActorLocation();
	if (Named)
	{
		Spec = *Named;
	}
	else
	{
		Spec.id = Layout && District >= 0 ? WorldId + "_d" + std::to_string(District) : std::string("here");
		Spec.world = Layout ? WorldId : std::string();
		Spec.district = Layout ? District : -1;
		Spec.at = ftcore::Vec2{static_cast<float>(Feet.X / 100.0), static_cast<float>(Feet.Y / 100.0)};
		if (const ftcore::ArenaZoneSpec* Default = Zones.defaultZone())
		{
			Spec.bosses = Default->bosses;
		}
	}
	if (bOptionalFight)
	{
		// Named by its fight, sized to its arena (a hall's walls or a square's edge); 0 sizes it by its foes.
		Spec.id = FT::ToUtf8(OptionalId);
		Spec.ring = OptionalRing;
		// On the arena's floor, not about the lead: the lead pressed Interact at its mark, near the ring's edge.
		Spec.at = ftcore::Vec2{static_cast<float>(OptionalCentreCm.X / 100.0), static_cast<float>(OptionalCentreCm.Y / 100.0)};
	}
	// A story fight at a places row its room's fit sized (the ring column): that ring, centred on the row's point.
	const bool bRoomRing = !bFieldFight && !bOptionalFight && Carry && Carry->bHasStart && Carry->StartRing > 0.f;
	if (bRoomRing)
	{
		Spec.ring = Carry->StartRing;
		Spec.at = ftcore::Vec2{static_cast<float>(Carry->StartAt.X / 100.0), static_cast<float>(Carry->StartAt.Y / 100.0)};
	}

	// The lead's own kit (its attacks and its blocks), as the arena demo picks it.
	Def = bTablesLoaded ? Table.fallback : ftcore::defaultArenaDef();
	const TArray<FFTLeadLook>& Party = Body.PartyLooks;
	const int32 LeadIndex = Body.GetLeadIndex();
	const FString Want = Party.IsValidIndex(LeadIndex) ? Party[LeadIndex].Name.ToLower() : FString(TEXT("default"));
	KitId = bTablesLoaded ? FString(TEXT("default")) : FString(TEXT("built-in"));
	if (bTablesLoaded)
	{
		const std::string WantId = FT::ToUtf8(Want);
		Def.fighter = Table.fighter(WantId);
		for (const std::string& Id : Table.fighterIds)
		{
			KitId = Id == WantId ? Want : KitId;
		}
		// The line-up (route B, ftcore::pickArenaLineup): the story step's own, whole or not at all; else the zone's
		// bosses, else the three-kind wave.
		const std::string StepKinds = (bFieldFight || bOptionalFight) ? FT::ToUtf8(FieldLineup) : (Carry ? FT::ToUtf8(Carry->Lineup) : std::string());
		const ftcore::ArenaLineupPick Pick = ftcore::pickArenaLineup(StepKinds, Spec.bosses, kHostWave, Table.enemyIds,
			static_cast<size_t>(UFTArenaRunner::MaxEnemies));
		if (Pick.refusal != ftcore::LineupRefusal::None && Pick.from == ftcore::LineupFrom::Step && !Carry)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("Arena: the %s fight is refused: its line-up %s (%s); it does not play."),
				bOptionalFight ? TEXT("optional") : TEXT("field patrol's"), *FT::ToFString(ftcore::lineupRefusalName(Pick.refusal)),
				*FT::ToFString(Pick.missing));
			return false;
		}
		if (Pick.refusal != ftcore::LineupRefusal::None && Pick.from == ftcore::LineupFrom::Step)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("Arena: the fight at %s beat %d step %d (fight id %s) is refused: its line-up %s (%s); it does not play."),
				*Carry->Scene, Carry->Beat, Carry->Step, Carry->FightId.IsEmpty() ? TEXT("none") : *Carry->FightId,
				*FT::ToFString(ftcore::lineupRefusalName(Pick.refusal)), *FT::ToFString(Pick.missing));
			return false;
		}
		const int32 Count = static_cast<int32>(Pick.count);
		for (int32 I = 0; I < Count; ++I)
		{
			const size_t K = Pick.kind[static_cast<size_t>(I)];
			Def.enemies[static_cast<size_t>(I)] = Table.enemies[K];
			Def.enemyKind[static_cast<size_t>(I)] = static_cast<uint8>(K);
		}
		if (Count > 0)
		{
			Def.enemyCount = static_cast<uint8>(Count);
			Def.attackers = static_cast<uint8>(FMath::Clamp(Spec.attackers > 0 ? Spec.attackers : 1, 1, Count));
		}
	}
	if (Def.enemyCount == 0)
	{
		return false;
	}

	// Fitted to the world's real layout; a district with no room gives a plain zone about the lead.
	std::string FitError;
	std::vector<std::string> FitWarnings;
	if (!ftcore::fitArenaZone(Spec, Spec.world.empty() ? nullptr : Layout, Def, Fit, &FitError, &FitWarnings))
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Arena: %s\nArena: the fight uses a plain zone about the lead instead."), *FT::ToFString(FitError));
		Spec.id = "here";
		Spec.world.clear();
		Spec.district = -1;
		Spec.at = ftcore::Vec2{static_cast<float>(Feet.X / 100.0), static_cast<float>(Feet.Y / 100.0)};
		Spec.offset = ftcore::Vec2{};
		Spec.kind = ftcore::ZoneKind::Circle;
		Spec.water.clear();
		Spec.cover.clear();
		FitWarnings.clear();
		if (!ftcore::fitArenaZone(Spec, nullptr, Def, Fit, nullptr, nullptr))
		{
			return false;
		}
	}
	for (const std::string& W : FitWarnings)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Arena: %s"), *FT::ToFString(W));
	}
	Fit.apply(Def);
	ZoneId = Spec.id;
	return true;
}

void AFTArenaHost::StartFieldFight(const FString& Lineup)
{
	if (bFighting)
	{
		// The director waits on the fight's end: tell it this one won't play, so the walk is not held for good.
		UE_LOG(LogForgottenThird, Error, TEXT("Arena: a field patrol's fight began while a fight was on; it does not play."));
		if (AFTExploreDirector* Director = ExploreDirector.Get())
		{
			Director->FieldFightEnded(false, true);
		}
		return;
	}
	bFieldFight = true;
	FieldLineup = Lineup;
	StartStepHere();
	if (!bFighting && bFieldFight)
	{
		// Nothing could be fought: the director opens the way (with an error) rather than leave the walk held.
		bFieldFight = false;
		if (AFTExploreDirector* Director = ExploreDirector.Get())
		{
			Director->FieldFightEnded(false, true);
		}
	}
}

const std::vector<std::string>* AFTArenaHost::ArenaKinds()
{
	return LoadTables() ? &Table.enemyIds : nullptr;
}

void AFTArenaHost::StartOptionalFight(const FString& FightId, const FString& Lineup, const FString& Boss, const FString& World, float RingM, double FloorCm,
	const FVector2D& CentreCm)
{
	if (bFighting)
	{
		// The director waits on the fight's end: tell it this one won't play.
		UE_LOG(LogForgottenThird, Error, TEXT("Arena: the optional fight %s began while a fight was on; it does not play."), *FightId);
		if (AFTExploreDirector* Director = ExploreDirector.Get())
		{
			Director->OptionalFightEnded(false, true, false);
		}
		return;
	}
	bOptionalFight = true;
	OptionalId = FightId;
	OptionalBoss = Boss;
	OptionalWorld = World;
	OptionalRing = RingM;
	OptionalFloorCm = FloorCm;
	OptionalCentreCm = CentreCm;
	FieldLineup = Lineup;
	StartStepHere();
	if (!bFighting && bOptionalFight)
	{
		bOptionalFight = false;
		if (AFTExploreDirector* Director = ExploreDirector.Get())
		{
			Director->OptionalFightEnded(false, true, false);
		}
	}
}

void AFTArenaHost::StartStepHere()
{
	if (bFighting)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Arena: an arena step began while a fight was on; ignored."));
		return;
	}
	bFinished = false;
	UWorld* World = GetWorld();
	UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
	// The story step this map holds; a field patrol's fight plays during it but is not it.
	const FFTStoryCarry* Story = (GI && GI->StoryCarry.bValid && !GI->StoryCarry.bDone) ? &GI->StoryCarry : nullptr;
	const FFTStoryCarry* Carry = (bFieldFight || bOptionalFight) ? nullptr : Story;
	bHasStep = Carry != nullptr;
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	AFTExploreCharacter* Body = Cast<AFTExploreCharacter>(UGameplayStatics::GetPlayerPawn(this, 0));
	if (!PC || !Body)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Arena: no explore character to fight from; the step is left undone."));
		return;
	}
	LoadTables();

	// The district: the step's, else the one the lead stands in.
	const AFTExploreDirector* Explore = ExploreDirector.Get();
	const ftcore::WorldLayout* Layout = Explore ? Explore->GetWorldLayout() : nullptr;
	int32 District = Carry ? Carry->District : -1;
	FString WorldName = Carry ? Carry->World : (bOptionalFight ? OptionalWorld : FString());
	if (District < 0 && Layout)
	{
		const FVector At = Body->GetActorLocation();
		District = Layout->districtAt(ftcore::Vec2{static_cast<float>(At.X / 100.0), static_cast<float>(At.Y / 100.0)});
	}
	if (WorldName.IsEmpty() && Layout && GI)
	{
		// The world whose map this is.
		const FString Map = UGameplayStatics::GetCurrentLevelName(this, true);
		for (const ftcore::WorldSpec& Spec : GI->GetWorlds().worlds)
		{
			WorldName = FT::ToFString(Spec.map) == Map ? FT::ToFString(Spec.id) : WorldName;
		}
	}

	FFTArenaRunSetup Setup;
	std::string ZoneId;
	if (!BuildFight(*Body, District, WorldName, Setup.Def, Setup.Fit, ZoneId, Setup.KitId))
	{
		if (Carry)
		{
			// Never a story step left stranded in the district: it goes back as a refused step does.
			UE_LOG(LogForgottenThird, Error, TEXT("Arena: no fight for the arena step at %s beat %d step %d (fight id %s); the step goes back."),
				*Carry->Scene, Carry->Beat, Carry->Step, Carry->FightId.IsEmpty() ? TEXT("none") : *Carry->FightId);
			FTStep::QuitToTitle(this, Carry->ReturnMap, TEXT("The arena host"));
			return;
		}
		UE_LOG(LogForgottenThird, Warning, TEXT("Arena: no line-up for the arena step; the step is left undone."));
		return;
	}
	Setup.Table = bTablesLoaded ? &Table : nullptr;
	Setup.ZoneId = ZoneId;
	// An optional fight stands on its arena's floor (a deck or a hall over the ground), and a fight at a sized places row on
	// its room's floor (under a roof, where the ground found could be the roof): the floor the scene-start set-down measured
	// under the row's point, else the row's own z. The others, a field patrol's fight among them, on the ground found under
	// the zone; a patrol keeps its catch (the lead's point and the floor under its feet, the partners' spots) for the
	// hand-back.
	const bool bRowFloor = !bFieldFight && !bOptionalFight && Carry && Carry->bHasStart && Carry->StartRing > 0.f;
	double MeasuredCm = 0.0;
	const AFTExploreDirector* SetDown = ExploreDirector.Get();
	const bool bMeasuredFloor = bRowFloor && SetDown && SetDown->MeasuredStartFloor(Carry->StartAt, MeasuredCm);
	if (bFieldFight)
	{
		const FVector At = Body->GetActorLocation();
		const double FeetCm = At.Z - Body->GetSimpleCollisionHalfHeight();
		const FVector Under(At.X, At.Y, FeetCm - ftcore::kStartFloorBelow * 100.0);
		FHitResult Down;
		FCollisionQueryParams Params(SCENE_QUERY_STAT(FTFieldFightFloor), false, Body);
		bool bHit = World->LineTraceSingleByChannel(Down, FVector(At.X, At.Y, FeetCm + ftcore::kStartFloorAbove * 100.0), Under, ECC_Visibility, Params);
		if (bHit && Down.bStartPenetrating)
		{
			// The trace began inside something over the feet: from the feet instead, as the set-down does.
			bHit = World->LineTraceSingleByChannel(Down, FVector(At.X, At.Y, FeetCm), Under, ECC_Visibility, Params) && !Down.bStartPenetrating;
		}
		CatchFloor = ftcore::patrolCatchFloorPick(FeetCm / 100.0, bHit, bHit ? Down.ImpactPoint.Z / 100.0 : 0.0);
		CatchAt = At;
		CatchYaw = Body->GetActorRotation().Yaw;
		CatchPartners = 0;
		if (const AFTExploreDirector* Party = ExploreDirector.Get())
		{
			for (AFTPartyFollower* Partner : Party->GetFollowers())
			{
				if (Partner && CatchPartners < kCatchPartners)
				{
					CatchPartner[CatchPartners] = Partner;
					CatchPartnerAt[CatchPartners] = Partner->GetActorLocation();
					CatchPartnerRot[CatchPartners] = Partner->GetActorRotation();
					++CatchPartners;
				}
			}
		}
	}
	Setup.ZoneZ = bOptionalFight ? OptionalFloorCm
		: bMeasuredFloor ? MeasuredCm
		: bRowFloor ? Carry->StartAt.Z
		: UFTArenaRunner::SampleGround(World, Setup.Fit.zone.centre);
	Setup.ZoneStyle = WorldName == TEXT("solhaven") ? 1 : (WorldName == TEXT("lattice") ? 2 : (WorldName == TEXT("unwritten") ? 3 : 0));
	const int32 LeadIndex = Body->GetLeadIndex();
	Setup.Lead = Body->PartyLooks.IsValidIndex(LeadIndex) ? &Body->PartyLooks[LeadIndex] : nullptr;
	const TCHAR* Cmd = FCommandLine::Get();
	Setup.bAutoPlay = (Story && Story->bAutoPlay) || FParse::Param(Cmd, TEXT("ArenaAutoPlay"));
	Setup.bIdle = !Setup.bAutoPlay && FParse::Param(Cmd, TEXT("ArenaIdle"));
#if !UE_BUILD_SHIPPING
	// -ArenaStoryIdle=<fight id> (a test flag): that story fight's first attempt plays idle, so it is lost (a retry plays
	// as the run does). With -DefeatAskTest the defeat prompt shows and picks with no one at the keys.
	FString IdleFight;
	if (Carry && GI && GI->StepRetries == 0 && FParse::Value(Cmd, TEXT("ArenaStoryIdle="), IdleFight) && IdleFight == Carry->FightId)
	{
		Setup.bAutoPlay = false;
		Setup.bIdle = true;
		UE_LOG(LogForgottenThird, Display, TEXT("Arena: -ArenaStoryIdle: the fight %s plays idle on its first attempt."), *IdleFight);
	}
#endif
	// Only a standalone fight may end the process; a story step hands back to the story.
	Setup.bQuitOnFinish = !Story && FParse::Param(Cmd, TEXT("ArenaQuitOnFinish"));
	Setup.bFightAgain = false;
	Setup.bReplacePawn = false;
	Setup.bFieldFight = bFieldFight;
	Setup.BossScript = bOptionalFight ? OptionalBoss : FString();
	uint32 Seed = 1;
	for (const ftcore::ArenaZoneSpec& Z : Zones.zones)
	{
		Seed = Z.id == ZoneId ? Z.seed : Seed;
	}
	Setup.Seed = Seed;

	const ftcore::ArenaZoneFit& Fit = Setup.Fit;
	UE_LOG(LogForgottenThird, Display,
		TEXT("Arena: in place on %s, district %d: zone %s, kit %s, %d enemies, ring %.1f m (asked %.1f m), ground at %.2f m, %s%s."),
		*UGameplayStatics::GetCurrentLevelName(this, true), District, *FT::ToFString(ZoneId), *Setup.KitId, static_cast<int32>(Setup.Def.enemyCount),
		Fit.ring.radius, Fit.askedRing, Setup.ZoneZ / 100.0, UFTArenaRunner::PilotName(Setup.bAutoPlay, Setup.bIdle),
		bFieldFight ? TEXT(", a field patrol's fight") : (bOptionalFight ? TEXT(", an optional fight") : TEXT("")));
	// Where it stands, for the room checks (engine metres): a fight moved into a room must stand at the room's fitted centre.
	UE_LOG(LogForgottenThird, Display, TEXT("Arena: its zone's centre at (%.2f, %.2f) m, its floor at %.2f m%s."), Fit.zone.centre.x, Fit.zone.centre.y,
		Setup.ZoneZ / 100.0,
		bMeasuredFloor ? TEXT(" (its places row's ring, the floor the set-down measured)")
		: bRowFloor ? TEXT(" (its places row's ring and floor)") : TEXT(""));
	if (bFieldFight)
	{
		// Each kind the patrol puts up, as fought (the run's check that every kind is met).
		for (int32 I = 0; I < static_cast<int32>(Setup.Def.enemyCount); ++I)
		{
			const size_t K = Setup.Def.enemyKind[static_cast<size_t>(I)];
			UE_LOG(LogForgottenThird, Display, TEXT("Arena: the patrol's foe %d is a %s."), I + 1,
				K < Table.enemyIds.size() ? *FT::ToFString(Table.enemyIds[K]) : TEXT("(built-in)"));
		}
	}

	Lead = Body;
	if (AFTExploreDirector* Director = ExploreDirector.Get())
	{
		// A scene start whose set-down goes straight into this fight: its feet check would read the floor the fight ends
		// on, so it is closed here, with its line, before the body steps out.
		Director->EndStartCheckForFight();
	}
	StepOut(*Body);
	if (AFTExploreDirector* Director = ExploreDirector.Get())
	{
		Director->SetPartyHeld(true);
	}
	ParkFollowers(Fit);
	ExploreHUD = PC->GetHUD() ? PC->GetHUD()->GetClass() : nullptr;
	PC->ClientSetHUD(AFTArenaHUD::StaticClass());

	// A fresh runner per fight: its counts and clocks start at zero.
	if (Runner)
	{
		Runner->DestroyComponent();
	}
	Runner = NewObject<UFTArenaRunner>(this, TEXT("Runner"));
	Runner->RegisterComponent();
	bFighting = true;
	StepShotClock = 0.f;
	bStepShotTaken = false;
	StepShot.Reset();
	FParse::Value(Cmd, TEXT("ArenaStepShot="), StepShot);
	Runner->Begin(Setup);
}

void AFTArenaHost::StepOut(AFTExploreCharacter& Body)
{
	// The figure fights in the body's place: the body waits out of sight, out of the way and still.
	Body.SetActorHiddenInGame(true);
	Body.SetActorEnableCollision(false);
	if (UCharacterMovementComponent* Move = Body.GetCharacterMovement())
	{
		Move->StopMovementImmediately();
		Move->DisableMovement();
	}
}

void AFTArenaHost::ParkFollowers(const ftcore::ArenaZoneFit& Fit)
{
	const AFTExploreDirector* Explore = ExploreDirector.Get();
	if (!Explore)
	{
		return;
	}
	// Core's spots just outside the ring behind the lead's start, pulled back inside the zone's walls (the ring is the
	// zone's bounding circle, which a building may cut), facing the way the lead does.
	const FRotator Facing(0.f, FMath::RadiansToDegrees(std::atan2(Fit.playerFacing.y, Fit.playerFacing.x)), 0.f);
	size_t Slot = 0;
	for (AFTPartyFollower* Follower : Explore->GetFollowers())
	{
		if (!Follower)
		{
			continue;
		}
		const ftcore::Vec2 At = Fit.zone.clamp(ftcore::arenaParkSpot(Fit.ring, Fit.playerStart, Slot), kParkMargin);
		const double Ground = UFTArenaRunner::SampleGround(GetWorld(), At);
		const FVector Location(At.x * 100.0, At.y * 100.0, Ground + Follower->GetSimpleCollisionHalfHeight() + 2.0);
		Follower->SetActorLocationAndRotation(Location, Facing, false, nullptr, ETeleportType::TeleportPhysics);
		++Slot;
	}
}

void AFTArenaHost::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bFighting || !Runner)
	{
		return;
	}
	Runner->TickFight(DeltaSeconds, false);
	if (bHasStep && !StepShot.IsEmpty() && !bStepShotTaken)
	{
		StepShotClock += DeltaSeconds;
		if (StepShotClock >= kArenaStepShotAfter)
		{
			bStepShotTaken = true;
			FScreenshotRequest::RequestScreenshot(StepShot, false, false);
			UE_LOG(LogForgottenThird, Display, TEXT("Arena: step shot requested, %s."), *StepShot);
		}
	}
	if (Runner->IsFinished() && ftcore::arenaHostHoldDone(Runner->GetResultAge(), Runner->IsAutoPlay(), Runner->IsKoSettling()) && !bFinished
		&& !Runner->IsDefeatAsking())
	{
		if (Runner->GetDefeatChoice() == ftcore::DefeatChoice::QuitToTitle)
		{
			// The defeat prompt's Quit to Title: the step rolls back, the way the pause menu's does.
			bFinished = true;
			EndInPlace();
			UGameplayStatics::SetGlobalTimeDilation(this, 1.f);
			const UFTGameInstance* QuitGI = GetGameInstance<UFTGameInstance>();
			FTStep::QuitToTitle(this, QuitGI ? QuitGI->StoryCarry.ReturnMap : FString(), TEXT("the arena host's defeat prompt"));
			return;
		}
		Finish();
	}
}

void AFTArenaHost::EndInPlace()
{
	bFighting = false;
	UWorld* World = GetWorld();
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	AFTExploreCharacter* Body = Lead.Get();
	if (Body)
	{
		// Back where the figure stands, facing the way the camera looks.
		FVector At = Body->GetActorLocation();
		float Yaw = Body->GetActorRotation().Yaw;
		if (Runner && Runner->IsBegun())
		{
			const ftcore::Vec2 P = Runner->GetPlayerPosition();
			At = FVector(P.x * 100.0, P.y * 100.0, Runner->GetZoneZ() + Body->GetSimpleCollisionHalfHeight() + 2.0);
			Yaw = PC ? static_cast<float>(PC->GetControlRotation().Yaw) : Yaw;
			if (bFieldFight)
			{
				// A field patrol's fight stood on the ground under its zone (inside a building, when that is where the ground
				// lies): the lead goes back to its catch point, on the floor found under its feet there, facing as it did. Its
				// capsule's own half-height: the body's collision is still off here (StepOut), and GetSimpleCollisionHalfHeight
				// then reads every component's bounds (AActor::GetSimpleCollisionCylinder), not the capsule it stands on.
				At = FVector(CatchAt.X, CatchAt.Y, CatchFloor.z * 100.0 + Body->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 2.0);
				Yaw = CatchYaw;
			}
		}
		Body->SetActorLocationAndRotation(At, FRotator(0.f, Yaw, 0.f), false, nullptr, ETeleportType::TeleportPhysics);
		Body->SetActorHiddenInGame(false);
		Body->SetActorEnableCollision(true);
		if (UCharacterMovementComponent* Move = Body->GetCharacterMovement())
		{
			Move->SetMovementMode(MOVE_Walking);
		}
		if (PC)
		{
			PC->Possess(Body);
			PC->SetControlRotation(FRotator(-10.f, Yaw, 0.f));
			PC->SetViewTarget(Body);
		}
		Body->ResetHeldInput();
	}
	if (Runner)
	{
		Runner->End();
	}
	if (PC && ExploreHUD)
	{
		PC->ClientSetHUD(ExploreHUD);
	}
	if (bFieldFight && Body)
	{
		// The partners go back where each stood at the catch (they were parked on the ground for the fight), before the
		// party is let go, so the trail starts again from there. One line: the catch floor and where each of the party is put.
		FString Partners;
		for (int32 I = 0; I < CatchPartners; ++I)
		{
			if (AFTPartyFollower* Partner = CatchPartner[I].Get())
			{
				Partner->SetActorLocationAndRotation(CatchPartnerAt[I], CatchPartnerRot[I], false, nullptr, ETeleportType::TeleportPhysics);
				Partners += FString::Printf(TEXT("; partner %d at (%.2f, %.2f, %.2f) m, its feet at %.2f m"), I, CatchPartnerAt[I].X / 100.0,
					CatchPartnerAt[I].Y / 100.0, CatchPartnerAt[I].Z / 100.0, (CatchPartnerAt[I].Z - Partner->GetSimpleCollisionHalfHeight()) / 100.0);
			}
		}
		const FVector LeadAt = Body->GetActorLocation();
		UE_LOG(LogForgottenThird, Display, TEXT("Arena: the patrol's hand-back to its catch: the catch floor %.2f m (%s); the lead at (%.2f, %.2f, %.2f) m, its feet at %.2f m%s."),
			CatchFloor.z, CatchFloor.found ? TEXT("found under the lead's feet") : TEXT("none in reach: the feet's own height"), LeadAt.X / 100.0, LeadAt.Y / 100.0,
			LeadAt.Z / 100.0, (LeadAt.Z - Body->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()) / 100.0, CatchPartners > 0 ? *Partners : TEXT("; no partners"));
		// One frame on, after CharacterMovement has run on the put-back: the lead's movement mode and its floor result.
		const uint64 PutBackFrame = GFrameCounter;
		GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this, PutBackFrame]()
		{
			const AFTExploreCharacter* After = Lead.Get();
			const UCharacterMovementComponent* AfterMove = After ? After->GetCharacterMovement() : nullptr;
			if (!AfterMove)
			{
				UE_LOG(LogForgottenThird, Display, TEXT("Arena: the patrol's hand-back, a frame on: no lead to read."));
				return;
			}
			const FFindFloorResult& Floor = AfterMove->CurrentFloor;
			const FVector AfterAt = After->GetActorLocation();
			UE_LOG(LogForgottenThird, Display, TEXT("Arena: the patrol's hand-back, %llu frame(s) on: the lead's mode %s, at (%.2f, %.2f, %.2f) m, its feet at %.2f m; its floor: blocking hit %d, floor dist %.2f cm, walkable %d, start penetrating %d."),
				GFrameCounter - PutBackFrame, *AfterMove->GetMovementName(), AfterAt.X / 100.0, AfterAt.Y / 100.0, AfterAt.Z / 100.0,
				(AfterAt.Z - After->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()) / 100.0, Floor.bBlockingHit ? 1 : 0, Floor.FloorDist, Floor.IsWalkableFloor() ? 1 : 0,
				Floor.HitResult.bStartPenetrating ? 1 : 0);
		}));
	}
	if (AFTExploreDirector* Explore = ExploreDirector.Get())
	{
		Explore->SetPartyHeld(false);
	}
}

void AFTArenaHost::Finish()
{
	bFinished = true;
	const bool bWon = Runner && Runner->GetFight().phase() == ftcore::ArenaPhase::Victory;
	const bool bBossScripted = Runner && Runner->BossScriptStarted();
	EndInPlace();
	if (bOptionalFight)
	{
		// An optional fight: no story step is held; the director runs the next one, or ends the run.
		bOptionalFight = false;
		UE_LOG(LogForgottenThird, Display, TEXT("Arena: the optional fight %s is %s (boss script %s %s)."), *OptionalId, bWon ? TEXT("won") : TEXT("lost"),
			*OptionalBoss, bBossScripted ? TEXT("played") : TEXT("NOT played"));
		if (AFTExploreDirector* Director = ExploreDirector.Get())
		{
			Director->OptionalFightEnded(bWon, false, bBossScripted);
		}
		return;
	}
	if (bFieldFight)
	{
		// A field patrol's fight: the story step goes on where it was; the director hears how it went.
		bFieldFight = false;
		UE_LOG(LogForgottenThird, Display, TEXT("Arena: the field patrol's fight is %s."), bWon ? TEXT("won") : TEXT("lost"));
		if (AFTExploreDirector* Director = ExploreDirector.Get())
		{
			Director->FieldFightEnded(bWon, false);
		}
		return;
	}
	UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
	if (!bHasStep || !GI || !GI->StoryCarry.bValid)
	{
		return; // a standalone fight: stay on the map
	}
	FFTStoryCarry& Carry = GI->StoryCarry;
	Carry.bDone = true;
	Carry.bWon = bWon;
	if (FTStep::ContinueHere(this))
	{
		return; // the beat's next step plays on this map
	}
	UGameplayStatics::SetGlobalTimeDilation(this, 1.f);
	FTStep::OpenMap(this, Carry.ReturnMap);
}
