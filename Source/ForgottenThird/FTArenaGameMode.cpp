#include "FTArenaGameMode.h"

#include "Camera/CameraActor.h"
#include "Camera/PlayerCameraManager.h"
#include "DrawDebugHelpers.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "FTSceneLook.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Camera/CameraComponent.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "FTExploreCharacter.h"
#include "FTExploreDirector.h"
#include "Engine/GameViewportClient.h"
#include "UnrealClient.h"
#include "Engine/World.h"
#include "FTArenaFighter.h"
#include "FTArenaHUD.h"
#include "FTArenaRunner.h"
#include "FTText.h"
#include "ForgottenThird.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "FTFightSession.h"
#include "FTGameInstance.h"
#include "FTGameMode.h"
#include "FTNpcSubsystem.h"
#include "FTStepHost.h"
#include "FTStoryStateSubsystem.h"

#include <cmath>
#include <cstring>
#include <string>
#include <vector>

static_assert(AFTArenaFighter::TellSegments == 14, "Tell[14] in FTArenaFighter.h must follow TellSegments");

namespace
{
#if !UE_BUILD_SHIPPING
// -ArenaStoryProbe: the arena's story wiring, headless. The fight is handed off as the story's (a carry, the
// registry's first scene open, no step marked: as a reload into the fight), one gift press is counted, the arena
// restarts the fight (UFTArenaRunner::Restart), and one more press is counted; each stage logs the press counters
// and the retries count, then the game quits. Expected: presses 0 -> 1 -> 0 (rolled back) -> 1; retries +1.
UFTStoryStateSubsystem* StoryProbeState(const UObject* Context)
{
	const UWorld* World = Context ? Context->GetWorld() : nullptr;
	UFTGameInstance* GI = World ? World->GetGameInstance<UFTGameInstance>() : nullptr;
	return GI ? GI->GetSubsystem<UFTStoryStateSubsystem>() : nullptr;
}

void PrepareStoryProbe(const UObject* Context)
{
	const UWorld* World = Context ? Context->GetWorld() : nullptr;
	UFTGameInstance* GI = World ? World->GetGameInstance<UFTGameInstance>() : nullptr;
	UFTStoryStateSubsystem* Story = StoryProbeState(Context);
	const ftcore::FactRegistry* Reg = Story ? Story->GetRegistry() : nullptr;
	if (!GI || !Reg || Reg->sceneCount == 0)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("Arena: story probe: no story registry with a scene; the probe can't run."));
		return;
	}
	Story->NewGame();
	if (UFTNpcSubsystem* Npcs = GI->GetSubsystem<UFTNpcSubsystem>())
	{
		// As StartStory: a new game drops any held NPC save block, so the probe's story writes or applies nothing of
		// an earlier game.
		Npcs->NewGame();
	}
	const auto& Code = Reg->sceneCodes[0];
	const FString Scene(static_cast<int32>(strnlen(Code.data(), Code.size())), Code.data());
	const bool bOpen = Story->BeginScene(Scene);
	GI->StoryCarry = FFTStoryCarry();
	GI->StoryCarry.bValid = true;
	GI->StoryCarry.bDone = false;
	GI->StoryCarry.Combat = ftcore::CombatKind::Arena;
	GI->StoryCarry.WantedCombat = ftcore::CombatKind::Arena;
	GI->StoryCarry.Scene = Scene;
	GI->StoryCarry.Beat = 0;
	UE_LOG(LogForgottenThird, Display, TEXT("Arena: story probe: scene %s %s, no step marked (as a reload into the fight)."), *Scene,
		bOpen ? TEXT("open") : TEXT("NOT OPEN"));
}

void LogStoryProbe(const UObject* Context, const UFTArenaRunner* Runner, const TCHAR* Stage)
{
	UFTStoryStateSubsystem* Story = StoryProbeState(Context);
	const ftcore::StoryState* State = Story ? Story->GetState() : nullptr;
	const ftcore::FactRegistry* Reg = Story ? Story->GetRegistry() : nullptr;
	if (!State || !Reg)
	{
		return;
	}
	uint32 Presses = 0;
	for (const auto& Side : Reg->roles.pressCounters)
	{
		for (const std::uint8_t Slot : Side)
		{
			Presses += ftcore::storyWide(*State, Slot);
		}
	}
	const UFTFightSession* Session = Runner ? Runner->GetSession() : nullptr;
	UE_LOG(LogForgottenThird, Display, TEXT("Arena: story probe %s: bound %d, presses %u, retries %u."), Stage,
		Session && Session->IsStoryBound() ? 1 : 0, Presses, ftcore::storyWide(*State, Reg->roles.retries));
}

void PressStoryProbe(UFTArenaRunner* Runner)
{
	if (UFTFightSession* Session = Runner ? Runner->GetSession() : nullptr)
	{
		Session->Get().selectGift(ftcore::Gift::Heal);
		Session->Get().giveGift(Runner->GetSessionLead()); // counted given or refused
	}
}
#endif

// The shortest tell the arena allows (s): an enemy's startup is its telegraph.
constexpr float kArenaMinTell = 0.4f;
// After a view is taken, the fight holds this long (wall seconds) so the frame it renders is that moment.
constexpr double kArenaShotHold = 1.0;
// -ArenaShotStrikes: an attack's view frame is FFTLeadWeapons::GetViewTime (fight seconds, on the clock the figures
// are drawn by). The fight's clock is brought to that mark exactly (within kArenaStrikeSlack) and held,
// and the lead's effects are run to their age there and paused (FFTLeadWeapons::Freeze): Niagara keeps the world's
// clock, which runs on while the fight holds and in the frames before the view.
constexpr double kArenaStrikeSlack = 1e-4;
// -ArenaShotClose: the strike view's camera distance from the striking limb and the forearms view's from their middle
// (cm), its field of view (degrees), and the settle after each cut (wall seconds, for the image's history and exposure).
constexpr double kArenaCloseDistance = 65.0;
// The fist's front view (from ahead of it, off to its side and a little above) and the pistol's views, cm.
constexpr double kArenaFrontDistance = 55.0;
constexpr double kArenaGunDistance = 60.0;
constexpr double kArenaArmsDistance = 140.0;
constexpr float kArenaCloseFov = 55.f;
// -ArenaShotAllyStrikes: the partner's close views, cm off the casting hand, the hit point or (its side views) the
// partner, and the side views' aim above its feet: its chest, or low with -ArenaShotWard (the ward on the ground).
constexpr double kArenaAllyCloseDistance = 100.0;
constexpr double kArenaAllySideAim = 130.0;
constexpr double kArenaAllyWardAim = 35.0;
// -ArenaShotWard's hold (s): the ward up long enough for its rise, its held look and (after) its drop.
constexpr double kArenaShotWardHold = 1.2;
constexpr double kArenaCloseSettle = 0.6;
// A -ArenaShot run gives up this long after the first view (wall seconds).
constexpr double kArenaShotGiveUp = 200.0;

// The demo's lineup without -ArenaLineup: arena.json's enemy kind ids.
const TCHAR* const kArenaDefaultWave = TEXT("brute,skirmisher,breaker");
} // namespace

FVector AFTArenaGameMode::PlayerStartFor(float Radius)
{
	return FVector(-0.35 * static_cast<double>(Radius) * 100.0, 0.0, 0.0);
}

AFTArenaGameMode::AFTArenaGameMode()
{
	HUDClass = AFTArenaHUD::StaticClass();
	DefaultPawnClass = AFTArenaFighter::StaticClass();
	bHostsStory = false;
	PrimaryActorTick.bCanEverTick = true;
	Runner = CreateDefaultSubobject<UFTArenaRunner>(TEXT("Runner"));
}

void AFTArenaGameMode::StartPlay()
{
	const TCHAR* Cmd = FCommandLine::Get();
	FString Shot;
	if (FParse::Value(Cmd, TEXT("ArenaShot="), Shot) && !Shot.IsEmpty())
	{
		ShotPrefix = Shot;
		float Delay = ShotDelay;
		if (FParse::Value(Cmd, TEXT("ArenaShotDelay="), Delay))
		{
			ShotDelay = FMath::Clamp(Delay, 0.f, 60.f);
		}
		// The list has commas: read it to the next space.
		FString At;
		if (FParse::Value(Cmd, TEXT("ArenaShotAt="), At, false))
		{
			TArray<FString> Times;
			At.ParseIntoArray(Times, TEXT(","));
			for (const FString& Time : Times)
			{
				const double Seconds = FCString::Atod(*Time);
				if (Seconds >= 0.0)
				{
					ShotAt.Add(Seconds);
				}
			}
			ShotAt.Sort();
		}
		int32 Strikes = 0;
		if (FParse::Value(Cmd, TEXT("ArenaShotStrikes="), Strikes))
		{
			ShotStrikes = FMath::Clamp(Strikes, 0, 32);
		}
		bShotClose = FParse::Param(Cmd, TEXT("ArenaShotClose"));
		bShotSide = FParse::Param(Cmd, TEXT("ArenaShotSide"));
		bShotWorld = FParse::Param(Cmd, TEXT("ArenaShotWorld"));
		bShotQuarter = FParse::Param(Cmd, TEXT("ArenaShotQuarter"));
		bShotAlly = FParse::Param(Cmd, TEXT("ArenaShotAlly"));
#if !UE_BUILD_SHIPPING
		bShotUi = FParse::Param(Cmd, TEXT("ArenaShotUi")); // a capture flag: never in a shipping build
		bShotAllyStrikes = FParse::Param(Cmd, TEXT("ArenaShotAllyStrikes")); // a capture flag too
		FParse::Value(Cmd, TEXT("ArenaShotWard="), ShotWardAt); // and this
		FString HitAges;
		if (FParse::Value(Cmd, TEXT("ArenaShotHit="), HitAges, false)) // a capture switch, read once: never in a shipping build
		{
			TArray<FString> Ages;
			HitAges.ParseIntoArray(Ages, TEXT(","));
			for (const FString& Age : Ages)
			{
				const double Seconds = FCString::Atod(*Age);
				if (Seconds >= 0.0 && Seconds <= 2.0)
				{
					ShotHit.Add(Seconds);
				}
			}
			ShotHit.Sort();
		}
		if (FParse::Value(Cmd, TEXT("ArenaShotHitStrip="), ShotStripPost) && ShotStripPost > 0)
		{
			ShotStripPost = FMath::Min(ShotStripPost, 12); // the strip stops at the hit plus 12 views
			ShotHit.Reset();
			ShotHit.Add(0.0); // one entry, so the strip runs; the frames are its own
		}
		else
		{
			ShotStripPost = 0;
		}
#endif
		bShotSide = bShotSide || bShotWorld;
	}
#if !UE_BUILD_SHIPPING
	bIdle = FParse::Param(Cmd, TEXT("ArenaIdle")); // a test flag: the fight must be lost
#endif
	// A staged story fight in a headless hand-off run plays itself, as the in-world host's does.
	const FFTStoryCarry* Staged = StagedCarry();
	bAutoPlay = !bIdle && (FParse::Param(Cmd, TEXT("ArenaAutoPlay")) || !ShotPrefix.IsEmpty() || (Staged && Staged->bAutoPlay));
#if !UE_BUILD_SHIPPING
	// -ArenaStoryIdle=<fight id> (a test flag, as the in-world host reads it): that staged story fight's first attempt plays
	// idle, so it is lost (a retry plays as the run does). With -DefeatAskTest the defeat prompt shows and picks itself.
	{
		const UFTGameInstance* IdleGI = GetGameInstance<UFTGameInstance>();
		FString IdleFight;
		if (Staged && IdleGI && IdleGI->StepRetries == 0 && FParse::Value(Cmd, TEXT("ArenaStoryIdle="), IdleFight) && IdleFight == Staged->FightId)
		{
			bIdle = true;
			bAutoPlay = false;
			UE_LOG(LogForgottenThird, Display, TEXT("Arena: -ArenaStoryIdle: the fight %s plays idle on its first attempt."), *IdleFight);
		}
	}
#endif
	bStoryStaged = Staged != nullptr;
	// Only a standalone fight may end the process; a story fight hands back to the story.
	bQuitOnFinish = !bStoryStaged && FParse::Param(Cmd, TEXT("ArenaQuitOnFinish"));
#if !UE_BUILD_SHIPPING
	if (bStoryStaged && FParse::Value(Cmd, TEXT("ArenaStoryQuitAt="), StoryQuitAt) && !FParse::Param(Cmd, TEXT("NullRHI")))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("Arena: -ArenaStoryQuitAt runs only headless (-NullRHI); ignored."));
		StoryQuitAt = -1.f;
	}
#endif
	bOverview = FParse::Param(Cmd, TEXT("ArenaOverview"));
	bWorldView = !bOverview && FParse::Param(Cmd, TEXT("ArenaWorldView"));
	bHoldLoad = FParse::Param(Cmd, TEXT("ArenaHoldLoad"));
	bNoLock = FParse::Param(Cmd, TEXT("ArenaNoLock"));
#if !UE_BUILD_SHIPPING
	bAutoShoot = FParse::Param(Cmd, TEXT("ArenaAutoShoot")); // a test switch: never in a shipping build
#endif
	bSharedCount = FParse::Param(Cmd, TEXT("ArenaSharedCount"));
	FParse::Value(Cmd, TEXT("ArenaParryHold="), ParryHold);
	ParryHold = FMath::Clamp(ParryHold, 0.f, 10.f);
	FParse::Value(Cmd, TEXT("ArenaBossLoop="), BossLoop);
	BossLoop = BossLoop.TrimStartAndEnd();
	bBossSplit = FParse::Param(Cmd, TEXT("ArenaBossSplit"));
	bBossCam = FParse::Param(Cmd, TEXT("ArenaBossCam"));
	int32 SeedValue = 1;
	if (FParse::Value(Cmd, TEXT("ArenaSeed="), SeedValue))
	{
		Seed = static_cast<uint32>(SeedValue);
	}

	const bool bTable = LoadTable();
	LoadZones(bTable);

	// A zone in a world is held in that world's map. From another map (Demo_Arena), open it with this game mode on
	// the first tick; on it, the explore director that map carries is taken out before it begins play.
	if (bZoneFromFile && !Spec.world.empty() && GetWorld())
	{
		const FString Want = FT::ToFString(Worlds.worlds[Spec.worldIndex].map);
		if (UWorld::RemovePIEPrefix(GetWorld()->GetMapName()) != Want)
		{
			bTravelPending = true;
			UE_LOG(LogForgottenThird, Display, TEXT("Arena: zone %s is in %s; opening that map."), *FT::ToFString(Spec.id), *Want);
			AGameModeBase::StartPlay();
			return;
		}
		for (TActorIterator<AFTExploreDirector> It(GetWorld()); It; ++It)
		{
			It->Destroy();
		}
	}
	// Skips AFTGameMode::StartPlay on purpose, as the other fight screens do: the story must not start here.
	AGameModeBase::StartPlay();

	BuildDef(bTable);
	if (bNoPlayableLead)
	{
		LeadRefusal = TEXT("no look in PartyLooks is playable (a kit in arena.json with playable true)");
	}
	if (!LeadRefusal.IsEmpty())
	{
		if (bStoryStaged)
		{
			StoryRefusal = LeadRefusal; // RefuseStory's one error line, and the step leaves for the title
		}
		else
		{
			UE_LOG(LogForgottenThird, Error, TEXT("Arena: the fight is refused: %s; no fight begins."), *LeadRefusal);
		}
	}

	// The enemies' tells: every startup at least kArenaMinTell (the data's loader doesn't hold it to that).
	float Shortest = 1e9f;
	for (int32 E = 0; E < static_cast<int32>(Def.enemyCount); ++E)
	{
		const ftcore::ArenaEnemyKind& Kind = Def.enemies[static_cast<size_t>(E)];
		for (int32 M = 0; M < static_cast<int32>(Kind.moveCount); ++M)
		{
			Shortest = FMath::Min(Shortest, Kind.moves[static_cast<size_t>(M)].attack.startup);
		}
	}
	if (Shortest < kArenaMinTell)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Arena: an enemy move's tell is %.2f s, under the %.1f s floor."), Shortest, kArenaMinTell);
	}

	FString Kinds;
	for (int32 E = 0; E < static_cast<int32>(Def.enemyCount); ++E)
	{
		const uint8 Kind = Def.enemyKind[static_cast<size_t>(E)];
		Kinds += E > 0 ? TEXT(", ") : TEXT("");
		Kinds += Kind < Table.enemyIds.size() ? FT::ToFString(Table.enemyIds[Kind]) : FString(TEXT("built-in"));
	}
	UE_LOG(LogForgottenThird, Display, TEXT("Arena: zone %s, kit %s, %d enemies (%s), ring %.1f m, spawn %.1f m, %d attacking at once, seed %u, %s; shortest tell %.2f s."),
		*FT::ToFString(Spec.id), *KitId, static_cast<int32>(Def.enemyCount), *Kinds, Def.ringRadius, Def.spawnDistance,
		static_cast<int32>(Def.attackers), Seed, UFTArenaRunner::PilotName(bAutoPlay, bIdle), Shortest);
}

const FFTStoryCarry* AFTArenaGameMode::StagedCarry() const
{
	const UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
	const FFTStoryCarry* Carry = GI ? &GI->StoryCarry : nullptr;
	return Carry && Carry->bValid && !Carry->bDone && Carry->Combat == ftcore::CombatKind::Arena && !Carry->Stage.IsEmpty() ? Carry : nullptr;
}

FString AFTArenaGameMode::StoryStage() const
{
	const FFTStoryCarry* Carry = StagedCarry();
	return Carry ? Carry->Stage : FString();
}

FString AFTArenaGameMode::StoryLineup() const
{
	const FFTStoryCarry* Carry = StagedCarry();
	return Carry ? Carry->Lineup : FString();
}

bool AFTArenaGameMode::LoadTable()
{
	const FString File = FPaths::ProjectDir() / TEXT("Data/Battle/arena.json");
	if (!IFileManager::Get().FileExists(*File))
	{
		UE_LOG(LogForgottenThird, Log, TEXT("Arena: no Data/Battle/arena.json; using the built-in fight."));
		return false;
	}
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *File))
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Arena: couldn't read Data/Battle/arena.json; using the built-in fight."));
		return false;
	}
	std::string Error;
	std::vector<std::string> Warnings;
	if (!ftcore::importArenaTable(FT::BytesAsText(Bytes), Table, &Error, &Warnings))
	{
		// The loader's errors name paths and keys only.
		UE_LOG(LogForgottenThird, Warning, TEXT("Arena: Data/Battle/arena.json refused; using the built-in fight:\n%s"), *FT::ToFString(Error));
		return false;
	}
	for (const std::string& W : Warnings)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Arena: %s"), *FT::ToFString(W));
	}
	return true;
}

void AFTArenaGameMode::LoadZones(bool bTable)
{
	bZoneFromFile = false;
	Zones = ftcore::ArenaZoneTable();
	Worlds = ftcore::WorldTable();
	// The zone when the files can't give one: the plain 12 m ring of the old demo.
	Spec = ftcore::ArenaZoneSpec();
	Spec.id = "built-in";
	Spec.ring = MapRingRadius;
	Spec.spawn = 7.f;

	FString Want;
	FParse::Value(FCommandLine::Get(), TEXT("ArenaStage="), Want, false);
	Want = Want.TrimStartAndEnd();
	bool bStoryStage = false;
	if (Want.IsEmpty())
	{
		Want = StoryStage(); // a staged story fight's stage
		bStoryStage = !Want.IsEmpty();
	}

	const auto ReadData = [](const TCHAR* Relative, TArray<uint8>& Bytes)
	{
		const FString File = FPaths::ProjectDir() / Relative;
		return IFileManager::Get().FileExists(*File) && FFileHelper::LoadFileToArray(Bytes, *File);
	};
	TArray<uint8> Bytes;
	if (!bTable || !ReadData(TEXT("Data/Battle/arenas.json"), Bytes))
	{
		UE_LOG(LogForgottenThird, Log, TEXT("Arena: no usable Data/Battle/arenas.json; using the built-in zone."));
		if (bStoryStage)
		{
			StoryRefusal = FString::Printf(TEXT("no usable arena data for stage %s"), *Want);
		}
		return;
	}
	std::string Error;
	std::vector<std::string> Warnings;
	{
		TArray<uint8> WorldBytes;
		if (ReadData(TEXT("Data/Field/worlds.json"), WorldBytes) && !ftcore::importWorldTable(FT::BytesAsText(WorldBytes), Worlds, &Error))
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("Arena: Data/Field/worlds.json refused:\n%s"), *FT::ToFString(Error));
			Worlds = ftcore::WorldTable();
		}
	}
	if (!ftcore::importArenaZoneTable(FT::BytesAsText(Bytes), Table, Worlds, Zones, &Error, &Warnings))
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Arena: Data/Battle/arenas.json refused; using the built-in zone:\n%s"), *FT::ToFString(Error));
		Zones = ftcore::ArenaZoneTable();
		if (bStoryStage)
		{
			StoryRefusal = FString::Printf(TEXT("arenas.json refused, so no stage %s"), *Want);
		}
		return;
	}
	for (const std::string& W : Warnings)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Arena: %s"), *FT::ToFString(W));
	}
	const ftcore::ArenaZoneSpec* Found = Want.IsEmpty() ? Zones.defaultZone() : Zones.find(FT::ToUtf8(Want));
	if (!Found && bStoryStage)
	{
		StoryRefusal = FString::Printf(TEXT("no stage \"%s\" in arenas.json"), *Want);
		return; // a story fight never plays on another stage
	}
	if (!Found)
	{
		FString Ids;
		for (const ftcore::ArenaZoneSpec& Z : Zones.zones)
		{
			Ids += (Ids.IsEmpty() ? TEXT("") : TEXT(", ")) + FT::ToFString(Z.id);
		}
		UE_LOG(LogForgottenThird, Warning, TEXT("Arena: -ArenaStage: no zone \"%s\" in arenas.json (%s); using the default."), *Want, *Ids);
		Found = Zones.defaultZone();
	}
	if (Found)
	{
		Spec = *Found;
		bZoneFromFile = true;
	}
}

void AFTArenaGameMode::BuildDef(bool bTable)
{
	Def = bTable ? Table.fallback : ftcore::defaultArenaDef();
	if (bTable)
	{
		// The lead's own kit (its attacks and its blocks): one lookup, no fallback, as the pickers do. An id the table
		// lacks, or a kit not playable, refuses the fight (StartPlay).
		const FString Want = FindKitId();
		KitId = Want;
		if (const ftcore::ArenaFighter* Kit = Table.findFighter(FT::ToUtf8(Want)))
		{
			Def.fighter = *Kit;
			if (!ftcore::arenaPlayable(*Kit))
			{
				LeadRefusal = FString::Printf(TEXT("the lead's kit \"%s\" is not playable"), *Want);
			}
		}
		else
		{
			LeadRefusal = FString::Printf(TEXT("no fighter kit \"%s\" in arena.json"), *Want);
		}
	}
	else
	{
		KitId = TEXT("built-in");
		if (bStoryStaged)
		{
			StoryRefusal = TEXT("no usable Data/Battle/arena.json");
		}
	}
	int32 Attackers = 0;
	const bool bAttackersFlag = FParse::Value(FCommandLine::Get(), TEXT("ArenaAttackers="), Attackers);
	if (bTable)
	{
		// The lineup: -ArenaLineup's enemy kinds, else the zone's bosses (the sand ring's are the three-kind wave:
		// one of each shipped kind, one attacking at a time), so Load, the Release and the Read all come up without
		// a flag.
		FString Lineup;
		bool bStoryLineup = false;
		if (!FParse::Value(FCommandLine::Get(), TEXT("ArenaLineup="), Lineup, false) || Lineup.TrimStartAndEnd().IsEmpty())
		{
			Lineup = StoryLineup(); // a staged story fight's line-up
			bStoryLineup = bStoryStaged;
		}
		if (bStoryLineup && Lineup.TrimStartAndEnd().IsEmpty())
		{
			StoryRefusal = TEXT("its line-up is empty");
		}
		if (Lineup.TrimStartAndEnd().IsEmpty())
		{
			Lineup = kArenaDefaultWave;
			if (bZoneFromFile && !Spec.bosses.empty())
			{
				Lineup.Empty();
				for (const std::string& Boss : Spec.bosses)
				{
					Lineup += (Lineup.IsEmpty() ? TEXT("") : TEXT(",")) + FT::ToFString(Boss);
				}
			}
		}
		TArray<FString> Ids;
		Lineup.ParseIntoArray(Ids, TEXT(","), true);
		int32 Count = 0;
		for (const FString& Id : Ids)
		{
			const std::string Want = FT::ToUtf8(Id.TrimStartAndEnd());
			int32 Found = -1;
			for (int32 K = 0; K < static_cast<int32>(Table.enemyIds.size()); ++K)
			{
				if (Table.enemyIds[static_cast<size_t>(K)] == Want)
				{
					Found = K;
					break;
				}
			}
			if (Found < 0 && bStoryLineup)
			{
				StoryRefusal = FString::Printf(TEXT("no arena kind \"%s\" in arena.json"), *Id.TrimStartAndEnd());
				break; // a story fight never plays with part of its line-up
			}
			if (Count >= MaxEnemies && bStoryLineup)
			{
				StoryRefusal = FString::Printf(TEXT("its line-up has more than %d enemies"), MaxEnemies);
				break;
			}
			if (Found < 0)
			{
				UE_LOG(LogForgottenThird, Warning, TEXT("Arena: -ArenaLineup: no enemy kind \"%s\" in arena.json; skipped."), *Id);
				continue;
			}
			if (Count >= MaxEnemies)
			{
				UE_LOG(LogForgottenThird, Warning, TEXT("Arena: -ArenaLineup: more than %d enemies; the rest are left out."), MaxEnemies);
				break;
			}
			Def.enemies[static_cast<size_t>(Count)] = Table.enemies[static_cast<size_t>(Found)];
			Def.enemyKind[static_cast<size_t>(Count)] = static_cast<uint8>(Found);
			++Count;
		}
		if (Count > 0)
		{
			Def.enemyCount = static_cast<uint8>(Count);
			Def.attackers = 1;
		}
	}
	if (bAttackersFlag)
	{
		Def.attackers = static_cast<uint8>(FMath::Clamp(Attackers, 1, static_cast<int32>(Def.enemyCount)));
		Spec.attackers = Def.attackers; // the fit would otherwise put the zone's own back
	}
#if !UE_BUILD_SHIPPING
	// A capture switch: -ArenaOnlyMove=<slot>:<move> leaves the lineup slot's enemy only that move of its kind, so a
	// move the weighted pick seldom chooses can be shown in full. Never in a shipping build.
	FString OnlyMove;
	if (FParse::Value(FCommandLine::Get(), TEXT("ArenaOnlyMove="), OnlyMove, false))
	{
		FString SlotText, MoveText;
		if (OnlyMove.Split(TEXT(":"), &SlotText, &MoveText))
		{
			const int32 Slot = FCString::Atoi(*SlotText);
			const int32 Move = FCString::Atoi(*MoveText);
			if (Slot >= 0 && Slot < static_cast<int32>(Def.enemyCount))
			{
				ftcore::ArenaEnemyKind& Kind = Def.enemies[static_cast<size_t>(Slot)];
				if (Move >= 0 && Move < static_cast<int32>(Kind.moveCount))
				{
					Kind.moves[0] = Kind.moves[static_cast<size_t>(Move)];
					Kind.moveCount = 1;
					UE_LOG(LogForgottenThird, Display, TEXT("Arena: -ArenaOnlyMove: enemy %d keeps only its move %d."), Slot, Move);
				}
			}
		}
	}
#endif

	// The zone, fitted to these enemies in its world's real layout: its walls, obstacles, ring and spawn. A world
	// that can't give the zone room falls back to the plain zone, with a warning.
	WorldData.reset();
	if (!Spec.world.empty() && Spec.worldIndex < Worlds.worlds.size())
	{
		std::string LayoutError;
		WorldData = std::make_unique<ftcore::WorldLayout>();
		if (!ftcore::generateWorldLayout(Worlds.worlds[Spec.worldIndex], *WorldData, &LayoutError))
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("Arena: world %s has no layout:\n%s"), *FT::ToFString(Spec.world), *FT::ToFString(LayoutError));
			WorldData.reset();
		}
	}
	std::string FitError;
	std::vector<std::string> FitWarnings;
	if (!ftcore::fitArenaZone(Spec, WorldData.get(), Def, Fit, &FitError, &FitWarnings))
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Arena: %s\nArena: using the plain zone instead."), *FT::ToFString(FitError));
		WorldData.reset();
		Spec.world.clear();
		Spec.district = -1;
		Spec.offset = ftcore::Vec2{};
		Spec.yaw = 0.f;
		Spec.kind = ftcore::ZoneKind::Circle;
		Spec.ring = MapRingRadius;
		Spec.spawn = 7.f;
		FitWarnings.clear();
		ftcore::fitArenaZone(Spec, nullptr, Def, Fit, nullptr, nullptr);
	}
	for (const std::string& W : FitWarnings)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Arena: %s"), *FT::ToFString(W));
	}
	Fit.apply(Def);
}

void AFTArenaGameMode::BuildPlainGround()
{
	UWorld* World = GetWorld();
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	// The shared look: the sun, sky, air and the camera finish.
	FTScene::SpawnLook(World, Spawn, ftcore::SceneLook{}, FRotator(-38, 35, 0));
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (!Cube || !World)
	{
		return;
	}
	// A slab 200 m across, its top at z = 0.
	AStaticMeshActor* Ground = World->SpawnActor<AStaticMeshActor>(FVector(0.0, 0.0, -50.0), FRotator::ZeroRotator, Spawn);
	if (!Ground)
	{
		return;
	}
	UStaticMeshComponent* Mesh = Ground->GetStaticMeshComponent();
	Mesh->SetMobility(EComponentMobility::Movable);
	Mesh->SetStaticMesh(Cube);
	if (Base)
	{
		UMaterialInstanceDynamic* Paint = UMaterialInstanceDynamic::Create(Base, World);
		Paint->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.34f, 0.32f, 0.29f));
		Mesh->SetMaterial(0, Paint);
	}
	Mesh->SetCastShadow(false);
	Ground->SetActorScale3D(FVector(200.0, 200.0, 1.0));
}

void AFTArenaGameMode::BuildZoneDressing()
{
	UWorld* World = GetWorld();
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UStaticMesh* Cylinder = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Rendering/M_WorldSurface.M_WorldSurface"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Base)
	{
		Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	}
	if (!World || !Cube || !Cylinder || !Base)
	{
		return;
	}
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	// Water and the stuff built for the zone, in the world's tints: a wet dark sheet, dark concrete.
	static const FLinearColor WaterTint[4] = {FLinearColor(0.06f, 0.08f, 0.1f), FLinearColor(0.06f, 0.1f, 0.15f), FLinearColor(0.05f, 0.22f, 0.4f), FLinearColor(0.02f, 0.03f, 0.04f)};
	static const FLinearColor StuffTint[4] = {FLinearColor(0.2f, 0.19f, 0.17f), FLinearColor(0.07f, 0.07f, 0.09f), FLinearColor(0.4f, 0.5f, 0.65f), FLinearColor(0.14f, 0.14f, 0.15f)};
	const int32 Style = FMath::Clamp(ZoneStyle, 0, 3);
	const auto Paint = [&](const FLinearColor& Color, float Roughness, float Metallic)
	{
		UMaterialInstanceDynamic* Instance = UMaterialInstanceDynamic::Create(Base, World);
		Instance->SetVectorParameterValue(TEXT("Color"), Color);
		Instance->SetScalarParameterValue(TEXT("Roughness"), Roughness);
		Instance->SetScalarParameterValue(TEXT("Metallic"), Metallic);
		return Instance;
	};
	UMaterialInstanceDynamic* Water = Paint(WaterTint[Style], 0.06f, 0.4f);
	UMaterialInstanceDynamic* Stuff = Paint(StuffTint[Style], 0.8f, 0.f);
	const auto Place = [&](UStaticMesh* Mesh, UMaterialInterface* Material, const FVector& At, const FRotator& Turn, const FVector& Size, bool bBlocks)
	{
		AStaticMeshActor* Prop = World->SpawnActor<AStaticMeshActor>(At, Turn, Spawn);
		if (!Prop)
		{
			return;
		}
		UStaticMeshComponent* Component = Prop->GetStaticMeshComponent();
		Component->SetMobility(EComponentMobility::Movable);
		Component->SetStaticMesh(Mesh);
		Component->SetMaterial(0, Material);
		if (!bBlocks)
		{
			Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Component->SetCastShadow(false);
		}
		Component->SetCanEverAffectNavigation(false);
		Prop->SetActorScale3D(Size); // both shapes are 1 m across and 1 m tall
	};
	const auto Cm = [this](const ftcore::Vec2& P, double HeightM) { return FVector(P.x * 100.0, P.y * 100.0, ZoneZ + HeightM * 100.0); };

	// Shallow sheets: a plaza's paving stands 3 cm over its pad, so these lie 2 cm over that.
	for (int32 W = 0; W < static_cast<int32>(Fit.waterCount); ++W)
	{
		const ftcore::ZoneWater& Sheet = Fit.water[static_cast<size_t>(W)];
		Place(Cylinder, Water, Cm(Sheet.at, 0.04), FRotator::ZeroRotator, FVector(Sheet.radius * 2.0, Sheet.radius * 2.0, 0.02), false);
	}
	// The zone's own cover.
	for (int32 O = 0; O < static_cast<int32>(Fit.zone.obstacleCount); ++O)
	{
		const ftcore::ZoneObstacle& Piece = Fit.zone.obstacles[static_cast<size_t>(O)];
		if (!Piece.authored)
		{
			continue;
		}
		if (Piece.box)
		{
			Place(Cube, Stuff, Cm(Piece.at, 0.55), FRotator(0.0, FMath::RadiansToDegrees(Piece.yaw), 0.0), FVector(Piece.half.x * 2.0, Piece.half.y * 2.0, 1.1), true);
		}
		else
		{
			Place(Cylinder, Stuff, Cm(Piece.at, 0.5), FRotator::ZeroRotator, FVector(Piece.radius * 2.0, Piece.radius * 2.0, 1.0), true);
		}
	}
	// A barrier across each road the wall crosses, just outside it: crates in a row, the way the wall runs.
	int32 Plugs = 0;
	for (int32 M = 0; M < static_cast<int32>(Fit.mouthCount); ++M)
	{
		const ftcore::ZoneMouth& Mouth = Fit.mouths[static_cast<size_t>(M)];
		const ftcore::Vec2 Along{-Mouth.out.y, Mouth.out.x};
		const float Yaw = FMath::RadiansToDegrees(FMath::Atan2(Along.y, Along.x));
		const int32 Count = FMath::Max(2, FMath::CeilToInt((Mouth.width + 1.f) / 1.4f));
		for (int32 K = 0; K < Count; ++K)
		{
			const float Off = (static_cast<float>(K) - 0.5f * static_cast<float>(Count - 1)) * 1.4f;
			const double Tall = (K % 2 == 0) ? 1.1 : 1.6;
			const ftcore::Vec2 At{Mouth.at.x + Mouth.out.x * 0.9f + Along.x * Off, Mouth.at.y + Mouth.out.y * 0.9f + Along.y * Off};
			Place(Cube, Stuff, Cm(At, Tall * 0.5), FRotator(0.0, Yaw, 0.0), FVector(1.3, 0.7, Tall), true);
			++Plugs;
		}
	}
	UE_LOG(LogForgottenThird, Display, TEXT("Arena: dressed the zone: %d water sheets, %d road barriers across %d mouths."), static_cast<int32>(Fit.waterCount), Plugs,
		static_cast<int32>(Fit.mouthCount));
}

void AFTArenaGameMode::Begin()
{
	if (Spec.world.empty())
	{
		BuildPlainGround();
		ZoneZ = 0.0;
	}
	else
	{
		ZoneZ = UFTArenaRunner::SampleGround(GetWorld(), Fit.zone.centre);
	}
	if (WorldData && Fit.district >= 0)
	{
		const ftcore::WorldDistrict& Home = WorldData->district(static_cast<size_t>(Fit.district));
		UE_LOG(LogForgottenThird, Display, TEXT("Arena: zone anchored on district %d of %s: plaza centre (%.1f, %.1f) m, facing %.1f degrees, landmark at (%.1f, %.1f) m."),
			Fit.district, *FT::ToFString(Spec.world), Home.centre.x, Home.centre.y, FMath::RadiansToDegrees(FMath::Atan2(Home.forward.y, Home.forward.x)),
			Home.landmark.x, Home.landmark.y);
	}
	ZoneStyle = Spec.world == "solhaven" ? 1 : (Spec.world == "lattice" ? 2 : (Spec.world == "unwritten" ? 3 : 0));
	BuildZoneDressing();
	const ftcore::ArenaZone& Z = Fit.zone;
	UE_LOG(LogForgottenThird, Display,
		TEXT("Arena: zone %s%s%s: %s of %d vertices, %d obstacles, ring %.1f m (asked %.1f m, %.0f%%), area %.0f m2, ground at %.2f m; camera arm %.1f m."),
		*FT::ToFString(Fit.id), Spec.world.empty() ? TEXT("") : TEXT(" in "), *FT::ToFString(Spec.world),
		Z.shape == ftcore::ZoneShape::Circle ? TEXT("a circle") : TEXT("a polygon"), static_cast<int32>(Z.vertCount),
		static_cast<int32>(Z.obstacleCount), Fit.ring.radius, Fit.askedRing, Fit.scale * 100.f, Z.area(), ZoneZ / 100.0, Fit.camera.arm);

	FFTArenaRunSetup Setup;
	Setup.Table = &Table;
	Setup.Def = Def;
	Setup.Fit = Fit;
	Setup.ZoneId = Spec.id;
	Setup.ZoneZ = ZoneZ;
	Setup.ZoneYaw = Spec.yaw;
	Setup.ZoneStyle = ZoneStyle;
	Setup.KitId = KitId;
	Setup.Lead = FindLead();
	// The ally a carrying run shows (the runner spawns it only under its switches): the first other look in the party, or
	// the one -ArenaAllyLook=<name> names (review stills of a given partner's mark; a review switch, so not in Shipping,
	// where the ally is always the first other look).
	const TArray<FFTLeadLook>& Party = GetDefault<AFTExploreCharacter>()->PartyLooks;
	FString WantAlly;
#if !UE_BUILD_SHIPPING
	FParse::Value(FCommandLine::Get(), TEXT("ArenaAllyLook="), WantAlly, false);
#endif
	for (const FFTLeadLook& Member : Party)
	{
		if (&Member != Setup.Lead && (WantAlly.IsEmpty() || Member.Name.Equals(WantAlly, ESearchCase::IgnoreCase)))
		{
			Setup.Ally = &Member;
			break;
		}
	}
	// A look's seat is its place in PartyLooks (at most 2). The place is found by address, never by pointer subtraction: a
	// look that is not in the party (none should be) takes seat 0, logged.
	auto SeatOf = [&Party](const FFTLeadLook* Look) -> uint8
	{
		if (!Look)
		{
			return 0;
		}
		const int32 I = Party.IndexOfByPredicate([Look](const FFTLeadLook& Member) { return &Member == Look; });
		if (I == INDEX_NONE)
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("Arena: look %s is not in PartyLooks; it takes seat 0."), *Look->Name);
			return 0;
		}
		return static_cast<uint8>(FMath::Min(I, 2));
	};
	Setup.LeadSeat = SeatOf(Setup.Lead);
	Setup.AllySeat = SeatOf(Setup.Ally);
	Setup.Seed = Seed;
	Setup.bAutoPlay = bAutoPlay;
	Setup.bIdle = bIdle;
	Setup.bHoldLoad = bHoldLoad;
	Setup.bNoLock = bNoLock;
	Setup.bAutoShoot = bAutoShoot;
	Setup.bSharedCount = bSharedCount;
	Setup.ParryHold = ParryHold;
	Setup.BossLoop = BossLoop;
	Setup.bBossSplitAtStart = bBossSplit;
	Setup.bQuitOnFinish = bQuitOnFinish;
	Setup.bFightAgain = !bStoryStaged;
	Setup.bShots = !ShotPrefix.IsEmpty();
#if !UE_BUILD_SHIPPING
	// The probe resets the live story state (NewGame): headless only, where autosave is off (IsHeadlessRun).
	bool bStoryProbe = FParse::Param(FCommandLine::Get(), TEXT("ArenaStoryProbe"));
	if (bStoryProbe && !FParse::Param(FCommandLine::Get(), TEXT("NullRHI")))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("Arena: -ArenaStoryProbe runs only headless (-NullRHI); ignored."));
		bStoryProbe = false;
	}
	if (bStoryProbe)
	{
		PrepareStoryProbe(this);
	}
#endif
	Runner->Begin(Setup);
#if !UE_BUILD_SHIPPING
	if (bStoryProbe)
	{
		LogStoryProbe(this, Runner, TEXT("begun"));
		PressStoryProbe(Runner);
		LogStoryProbe(this, Runner, TEXT("pressed"));
		Runner->Restart();
		LogStoryProbe(this, Runner, TEXT("restarted"));
		PressStoryProbe(Runner);
		LogStoryProbe(this, Runner, TEXT("pressed again"));
		if (UFTGameInstance* GI = GetGameInstance<UFTGameInstance>())
		{
			GI->StoryCarry = FFTStoryCarry(); // nothing goes back to a story that never ran
		}
		FPlatformMisc::RequestExitWithStatus(false, 0, TEXT("ArenaStoryProbe"));
	}
#endif
}

void AFTArenaGameMode::HandBackStory()
{
	bStoryHandedBack = true;
	UGameplayStatics::SetGlobalTimeDilation(this, 1.f); // whichever way the story goes on (or none), at normal speed
	UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
	if (!GI || !GI->StoryCarry.bValid)
	{
		return;
	}
	FFTStoryCarry& Carry = GI->StoryCarry;
	Carry.bDone = true;
	Carry.bWon = Runner && Runner->GetFight().phase() == ftcore::ArenaPhase::Victory;
	UE_LOG(LogForgottenThird, Display, TEXT("Arena: the story's fight on stage %s is %s; back to %s."), *Carry.Stage,
		Carry.bWon ? TEXT("won") : TEXT("lost"), *Carry.ReturnMap);
	if (FTStep::ContinueHere(this))
	{
		return; // the beat's next step plays on this map
	}
	if (!FTStep::MapOpenable(Carry.ReturnMap))
	{
		// Never a result screen left standing: the step rolls back and the title opens.
		UE_LOG(LogForgottenThird, Error, TEXT("Arena: the story's return map \"%s\" can't be opened; the step rolls back to the title."), *Carry.ReturnMap);
		Carry.ReturnMap.Empty();
		FTStep::QuitToTitle(this, GetDefault<AFTGameMode>()->TitleMap, TEXT("the arena"));
		return;
	}
	FTStep::OpenMap(this, Carry.ReturnMap);
}

void AFTArenaGameMode::RefuseStory()
{
	bStoryHandedBack = true;
	UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
	const FString Where = GI ? FString::Printf(TEXT("%s beat %d step %d"), *GI->StoryCarry.Scene, GI->StoryCarry.Beat, GI->StoryCarry.Step) : FString();
	UE_LOG(LogForgottenThird, Error, TEXT("Arena: the story's fight at %s does not play: %s. The step rolls back to the title."), *Where, *StoryRefusal);
	UGameplayStatics::SetGlobalTimeDilation(this, 1.f);
	if (GI && !FTStep::MapOpenable(GI->StoryCarry.ReturnMap))
	{
		GI->StoryCarry.ReturnMap.Empty();
	}
	FTStep::QuitToTitle(this, GetDefault<AFTGameMode>()->TitleMap, TEXT("the arena"));
}

bool AFTArenaGameMode::IsPlayable(const FString& Name) const
{
	// The runner's lookup, no fallback to the first kit: a look with no kit in arena.json is not playable here either.
	const ftcore::ArenaFighter* Kit = Table.findFighter(FT::ToUtf8(Name.ToLower()));
	return Kit && ftcore::arenaPlayable(*Kit);
}

const FFTLeadLook* AFTArenaGameMode::FirstPlayable(const TArray<FFTLeadLook>& Party) const
{
	const FFTLeadLook* First = Party.FindByPredicate([this](const FFTLeadLook& Member) { return IsPlayable(Member.Name); });
	bNoPlayableLead = bNoPlayableLead || (!First && !Party.IsEmpty()); // no fallback: StartPlay refuses the fight
	return First;
}

FString AFTArenaGameMode::WantedLead() const
{
	FString Want;
	FParse::Value(FCommandLine::Get(), TEXT("ArenaLead="), Want, false);
	Want = Want.TrimStartAndEnd();
	if (!Want.IsEmpty() && !IsPlayable(Want))
	{
		if (!Table.findFighter(FT::ToUtf8(Want.ToLower())))
		{
			UE_CLOG(!bLeadWarned, LogForgottenThird, Warning, TEXT("Arena: -ArenaLead: no such kit \"%s\" in arena.json; using the first playable lead."), *Want);
		}
		else
		{
			UE_CLOG(!bLeadWarned, LogForgottenThird, Warning, TEXT("Arena: -ArenaLead: %s is a party member only (its kit is not playable) and can't be the lead; using the first playable lead."), *Want);
		}
		bLeadWarned = true;
		Want.Reset();
	}
	return Want;
}

FString AFTArenaGameMode::FindKitId() const
{
	FString Want = WantedLead();
	if (Want.IsEmpty())
	{
		const FFTLeadLook* First = FirstPlayable(GetDefault<AFTExploreCharacter>()->PartyLooks);
		Want = First ? First->Name : FString(TEXT("default"));
	}
	return Want.ToLower();
}

const FFTLeadLook* AFTArenaGameMode::FindLead() const
{
	const TArray<FFTLeadLook>& Party = GetDefault<AFTExploreCharacter>()->PartyLooks;
	if (Party.IsEmpty())
	{
		UE_LOG(LogForgottenThird, Log, TEXT("Arena: no PartyLooks in config; the lead is the test human."));
		return nullptr;
	}
	const FFTLeadLook* First = FirstPlayable(Party);
	const FString Want = WantedLead();
	if (!Want.IsEmpty())
	{
		for (const FFTLeadLook& Member : Party)
		{
			if (Member.Name.Equals(Want, ESearchCase::IgnoreCase))
			{
				return &Member;
			}
		}
		UE_LOG(LogForgottenThird, Warning, TEXT("Arena: -ArenaLead: no look named \"%s\" in PartyLooks; using %s."), *Want,
			First ? *First->Name : TEXT("none (no look playable)"));
	}
	return First;
}

void AFTArenaGameMode::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bTravelPending)
	{
		if (!bTravelStarted && GetWorld())
		{
			bTravelStarted = true;
			UGameplayStatics::OpenLevel(this, FName(*FT::ToFString(ftcore::mapPackage(Worlds.worlds[Spec.worldIndex].map))), true,
				TEXT("game=/Script/ForgottenThird.FTArenaGameMode"));
		}
		return;
	}
	if (!StoryRefusal.IsEmpty())
	{
		if (!bStoryHandedBack)
		{
			RefuseStory();
		}
		return; // never a fight on the wrong stage or with part of its line-up
	}
	if (!LeadRefusal.IsEmpty() || Runner->IsRefused())
	{
		return; // never a fight with a party member only as the lead
	}
	if (!Runner->IsBegun())
	{
		Begin();
	}
	const bool bHold = Shots(DeltaSeconds);
	// A strike view's frame due within this frame: the fight's clock stops on it.
	float FightDelta = DeltaSeconds;
	if (FightClockCap > 0.0)
	{
		FightDelta = FMath::Min(FightDelta, static_cast<float>(FightClockCap));
		FightClockCap = 0.0;
	}
	Runner->TickFight(FightDelta, bHold);
	HitStrip(DeltaSeconds);
	if (bStoryStaged && !bStoryHandedBack)
	{
#if !UE_BUILD_SHIPPING
		if (StoryQuitAt >= 0.f && !Runner->IsFinished() && Runner->GetFight().time() >= StoryQuitAt)
		{
			bStoryHandedBack = true;
			const UFTGameInstance* GI = GetGameInstance<UFTGameInstance>();
			UE_LOG(LogForgottenThird, Display, TEXT("Arena: -ArenaStoryQuitAt: quitting the story's fight to the title at %.1f s."), Runner->GetFight().time());
			UGameplayStatics::SetGlobalTimeDilation(this, 1.f);
			FTStep::QuitToTitle(this, GI ? GI->StoryCarry.ReturnMap : FString(), TEXT("the arena"));
			return;
		}
#endif
		// The result shows until the longest defeat clip has played (the autopilot's fight-again wait), and at least
		// 3 s for a player, then the story takes it.
		const double Hold = Runner->IsAutoPlay() ? Runner->GetAutoAgainWait() : FMath::Max(3.0, Runner->GetAutoAgainWait());
		if (Runner->IsFinished() && Runner->GetResultAge() >= Hold && !Runner->IsDefeatAsking())
		{
			if (Runner->GetDefeatChoice() == ftcore::DefeatChoice::QuitToTitle)
			{
				// The defeat prompt's Quit to Title: the step rolls back, the way the pause menu's does.
				bStoryHandedBack = true;
				const UFTGameInstance* QuitGI = GetGameInstance<UFTGameInstance>();
				UGameplayStatics::SetGlobalTimeDilation(this, 1.f);
				FTStep::QuitToTitle(this, QuitGI ? QuitGI->StoryCarry.ReturnMap : FString(), TEXT("the arena's defeat prompt"));
				return;
			}
			HandBackStory();
			return;
		}
	}
	if (bBossCam)
	{
		BossCam();
	}
}

void AFTArenaGameMode::BossCam()
{
	APlayerController* PC = GetPC();
	const AFTArenaFighter* Boss = Runner->GetEnemyFigure(0);
	if (!PC || !Boss)
	{
		return;
	}
	const float Yaw = static_cast<float>(Boss->GetActorRotation().Yaw);
	if (!BossCamera)
	{
		// Square to the boss's first facing, off its left side at half its height: the whole figure in frame, feet
		// included, and a turn reads as the body swinging toward or away from the lens.
		const FVector Target = Boss->GetActorLocation() + FVector(0.0, 0.0, Boss->GetHeight() * 0.5);
		const FVector From = Target - Boss->GetActorRightVector() * 900.0;
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ACameraActor* Camera = GetWorld()->SpawnActor<ACameraActor>(From, (Target - From).Rotation(), Params);
		if (!Camera)
		{
			bBossCam = false;
			return;
		}
		Camera->GetCameraComponent()->SetFieldOfView(40.f);
		BossCamera = Camera;
		PC->SetViewTarget(Camera);
		BossCamYaw = Yaw;
		UE_LOG(LogForgottenThird, Display, TEXT("ArenaBossCam: fixed camera 9 m off the boss's left side; t %.2f s yaw %.1f"),
			Runner->GetFight().time(), Yaw);
		return;
	}
	if (FMath::Abs(FMath::FindDeltaAngleDegrees(BossCamYaw, Yaw)) >= 10.f)
	{
		BossCamYaw = Yaw;
		UE_LOG(LogForgottenThird, Display, TEXT("ArenaBossCam: t %.2f s yaw %.1f"), Runner->GetFight().time(), Yaw);
	}
}

APlayerController* AFTArenaGameMode::GetPC() const
{
	return GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
}

bool AFTArenaGameMode::Shots(float DeltaSeconds)
{
	if (ShotPrefix.IsEmpty())
	{
		return false;
	}
	ShotWall += DeltaSeconds;
	if (ShotWardAt >= 0.0 && !bShotWardRaised && static_cast<double>(Runner->GetFight().time()) >= ShotWardAt)
	{
		bShotWardRaised = true;
		const bool bPartner = Runner->GetAllyFigure() != nullptr;
		(bPartner ? Runner->GetAllyWeapons() : Runner->GetLeadWeapons()).RaiseWard(kArenaShotWardHold);
		UE_LOG(LogForgottenThird, Display, TEXT("Arena: capture: the %s's ward raised at %.2f s for %.1f s (-ArenaShotWard)."),
			bPartner ? TEXT("partner") : TEXT("lead"), Runner->GetFight().time(), kArenaShotWardHold);
	}
	if (bShotHitRunning)
	{
		return false; // -ArenaShotHit's strip under way: the fight runs on and no other view takes the frame
	}
	if (ShotWall < ShotHoldUntil)
	{
		return true;
	}
	if (StrikePhase > 0)
	{
		return StrikeShot();
	}
	if (bShotClose && ShotsTaken > 0 && GunPhase < 7 && GunShot())
	{
		return true;
	}
	if ((bOverview || bWorldView) && OverviewPhase < 3 && OverviewShot())
	{
		return true;
	}
	if (bOverview && EdgePhase < 3 && EdgeShot())
	{
		return true;
	}
	// -ArenaSpecialShots: the special's stills on its own clock (the fight's stands still while it plays).
	if (ShotsTaken > 0)
	{
		FString SpecialName;
		if (Runner->TakeSpecialStill(SpecialName))
		{
			TakeShot(*SpecialName, false);
			return true;
		}
	}
	// -ArenaShotAt's views, on the fight's clock, once the ring view is in (uncounted: the six views and the quit are
	// unchanged).
	if (NextShotAt < ShotAt.Num() && ShotsTaken > 0 && static_cast<double>(Runner->GetFight().time()) >= ShotAt[NextShotAt])
	{
		// -ArenaShotSide: 3.4 m off the lead's right and 0.9 m above its hips, a frame before the view. -ArenaShotWorld:
		// the same off the world's +Y instead, so the lead's turns show (the side view turns with it). -ArenaShotQuarter:
		// swung 45 degrees toward the body's front. -ArenaShotAlly: of the partner (the lead when there is none).
		const AFTArenaFighter* Lead = Runner->GetPlayerFigure();
		if (bShotAlly && Runner->GetAllyFigure())
		{
			Lead = Runner->GetAllyFigure();
		}
		if (bShotSide && !bSideAimed && Lead)
		{
			// Up with the jump's lift, so the head stays in the view at the top of the arc. The partner's with
			// -ArenaShotAllyStrikes: 1 m off, at its chest; low with -ArenaShotWard, the ward at its feet in the frame.
			const bool bAllyClose = bShotAllyStrikes && Lead == Runner->GetAllyFigure();
			const double AllyAim = ShotWardAt >= 0.0 ? kArenaAllyWardAim : kArenaAllySideAim;
			const FVector At = Lead->GetActorLocation() + FVector(0.0, 0.0, (bAllyClose ? AllyAim : 80.0) + Lead->GetJumpLift());
			FVector Side = bShotWorld ? FVector(0.0, 1.0, 0.0) : Lead->GetActorRightVector().GetSafeNormal2D();
			if (bShotQuarter)
			{
				const FVector Front = bShotWorld ? FVector(1.0, 0.0, 0.0) : Lead->GetActorForwardVector().GetSafeNormal2D();
				Side = (Side + Front).GetSafeNormal2D();
			}
			const FVector Off = bAllyClose ? (Side * 0.95 + FVector(0.0, 0.0, 0.3)).GetSafeNormal() * kArenaAllyCloseDistance
				: Side * 340.0 + FVector(0.0, 0.0, 90.0);
			bSideAimed = AimStrikeCamera(At + Off, At);
			if (bSideAimed)
			{
				return true;
			}
		}
		bSideAimed = false;
		const FString Name = FString::Printf(TEXT("t_%05.2f"), ShotAt[NextShotAt]);
		Runner->LogLeadFrameShot(*Name);
		{
			const AFTArenaFighter* Player = Runner->GetPlayerFigure();
			const AFTArenaFighter* Ally = Runner->GetAllyFigure();
			const ftcore::ArenaAllyOut& A = Runner->GetFight().output().ally;
			UE_LOG(LogForgottenThird, Display, TEXT("Arena: ready stance at view %s: lead %.2f, partner %.2f; partner %s blow %d part %d at %.2f s, clip '%s'"), *Name,
				Player ? Player->GetReadyAlpha() : 0.f, Ally ? Ally->GetReadyAlpha() : 0.f,
				A.attacking ? TEXT("in") : A.guarding ? TEXT("guarding, no") : TEXT("no"), static_cast<int32>(A.blow),
				static_cast<int32>(A.part), A.stateTime, Runner->GetAllyWeapons().GetPlayingStrikeName());
		}
		TakeShot(*Name, false);
		++NextShotAt;
		return true;
	}
	if (bShotSide && NextShotAt > 0 && NextShotAt == ShotAt.Num() && StrikeCamera)
	{
		EndCloseCamera(); // the side views over
	}
	// -ArenaShotStrikes's views: the player's attacks at their impact (a strike's just after it lands, a shot's or cast's
	// as it reaches the hit point) and, every second one, a shot's or cast's mid-flight (FFTLeadWeapons::GetViewTime;
	// uncounted too). Attacks that went by while another view held the fight are skipped.
	if (StrikeShots < ShotStrikes && ShotsTaken > 0)
	{
		FFTLeadWeapons& Weapons = StrikeWeapons();
		StrikesSeen = FMath::Min(StrikesSeen, Weapons.GetActiveCount()); // the fight begun again
		if (Weapons.GetActiveCount() > StrikesSeen)
		{
			// The frame is on the clock the figures are drawn by; until it is reached, the fight's clock is kept from
			// passing it (Tick), so it lands on the mark.
			bStrikeViewImpact = StrikeShots % 2 == 0;
			const double Due = Weapons.GetViewTime(bStrikeViewImpact);
			const double Drawn = Runner->GetDrawnTime();
			if (Drawn < Due - kArenaStrikeSlack)
			{
				FightClockCap = Due - Drawn;
			}
			else
			{
				StrikesSeen = Weapons.GetActiveCount();
				++StrikeShots;
				const TCHAR* Clip = Weapons.GetLastStrikeName();
				StrikeName = FString::Printf(TEXT("s%d_%s"), StrikeShots, *Clip ? Clip : TEXT("noclip"));
				UE_LOG(LogForgottenThird, Display, TEXT("Arena: view %s held at fight time %.3f, %.3f s after the attack went active."), *StrikeName,
					Drawn, Drawn - Weapons.GetLastActiveTime());
				Weapons.Freeze(Drawn);
				if (bShotAllyStrikes)
				{
					Runner->FreezePartnerImpact(Drawn); // the partner's impact is the runner's, not its weapons'
				}
				StrikePhase = 1;
				if (bShotClose && AimAtStrike())
				{
					ShotHoldUntil = ShotWall + kArenaCloseSettle;
					return true;
				}
				return StrikeShot();
			}
		}
	}
	// A fight that ends before its middle views came (an idle defeat) still gets its result view, not a give-up.
	if (ShotsTaken >= 1 && ShotsTaken < 5 && Runner->IsFinished() && Runner->GetResultAge() >= 0.8)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("Arena: the fight ended after %d of 6 views; taking the result view."), ShotsTaken);
		ShotsTaken = 5;
	}
	switch (ShotsTaken)
	{
	case 0:
		// The ring before anyone moves.
		if (ShotWall < ShotDelay)
		{
			return true;
		}
		TakeShot(TEXT("1_ring"));
		return true;
	case 1:
		// An enemy winding up, its tell most of the way full, with the lock on it and its Read cards picked.
		for (int32 I = 0; I < static_cast<int32>(Runner->GetFight().enemyCount()); ++I)
		{
			const ftcore::ArenaEnemyOut& E = Runner->GetFight().output().enemies[static_cast<size_t>(I)];
			const ftcore::ArenaEnemyMove* Move = Runner->GetEnemyMove(I);
			if (Move && E.part == ftcore::ArenaPart::Startup && Runner->GetFight().lock() != ftcore::kArenaNobody
				&& E.stateTime >= Move->attack.startup * 0.65f && Runner->GetFight().readFoe() == static_cast<uint8>(I) && Runner->GetFight().readCards().picked())
			{
				TakeShot(TEXT("2_tell"));
				return true;
			}
		}
		break;
	case 2:
		// The moment a move lands: the flash at impact (or a parry).
		for (int32 I = 0; I < static_cast<int32>(Runner->GetFight().enemyCount()); ++I)
		{
			if (Runner->GetNow() - Runner->GetEnemyActiveSince(I) < 0.05 || Runner->GetNow() - Runner->GetParryTime() < 0.05)
			{
				TakeShot(TEXT("3_impact"));
				return true;
			}
		}
		break;
	case 3:
		// The Load gauge past the Release's threshold, a moment after the parry that filled it (its +LOAD and the
		// partner's COUNTER still up); skipped if the fight ends first.
		// Under -ArenaHoldLoad, the first frame overloaded (the autopilot releases at once when in reach).
		if (bHoldLoad ? Runner->GetFight().overloaded()
					  : (Runner->GetFight().load() > ftcore::kArenaReleaseOpenLoad + 10 && Runner->GetNow() - Runner->GetParryTime() >= 0.15 && Runner->GetNow() - Runner->GetParryTime() < 0.5))
		{
			TakeShot(TEXT("4_load"));
			return true;
		}
		if (Runner->IsFinished())
		{
			UE_LOG(LogForgottenThird, Display, TEXT("Arena: the fight ended before the load view; no load or release view."));
			ShotsTaken += 2;
		}
		break;
	case 4:
		// Just after a Release began: its banner and its pose (skipped if the fight ends first).
		if (Runner->GetNow() - Runner->GetReleaseTime() >= 0.12 && Runner->GetNow() - Runner->GetReleaseTime() < 0.4)
		{
			TakeShot(TEXT("5_release"));
			return true;
		}
		if (Runner->IsFinished())
		{
			UE_LOG(LogForgottenThird, Display, TEXT("Arena: no Release in this fight; no release view."));
			++ShotsTaken;
		}
		break;
	case 5:
		if (Runner->IsFinished() && Runner->GetResultAge() >= 0.8)
		{
			TakeShot(TEXT("6_result"));
			return true;
		}
		break;
	default:
		UE_LOG(LogForgottenThird, Display, TEXT("Arena: views taken; quitting."));
		ShotPrefix.Reset();
		FPlatformMisc::RequestExitWithStatus(false, 0, TEXT("Arena"));
		return true;
	}
	if (ShotWall > ShotDelay + kArenaShotGiveUp)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Arena: only %d of 6 views came; quitting."), ShotsTaken);
		ShotPrefix.Reset();
		FPlatformMisc::RequestExitWithStatus(false, 2, TEXT("Arena"));
		return true;
	}
	return false;
}

FFTLeadWeapons& AFTArenaGameMode::StrikeWeapons()
{
	return bShotAllyStrikes ? Runner->GetAllyWeapons() : Runner->GetLeadWeapons();
}

bool AFTArenaGameMode::StrikeShot()
{
	FFTLeadWeapons& Weapons = StrikeWeapons();
	switch (StrikePhase)
	{
	case 1:
	{
		// The screenshot is taken on the next frame, still held: the camera stays until the hold after it has passed.
		TakeShot(*StrikeName, false);
		FName Bone;
		FVector At;
		bool bLeft = false;
		if (Weapons.GetStrikeLimb(Bone, At, bLeft))
		{
			LogFramed(*StrikeName, *Bone.ToString(), At);
		}
		if (Weapons.GetMuzzle(At))
		{
			LogFramed(*StrikeName, TEXT("the pistol's muzzle"), At);
		}
		if (bShotAllyStrikes)
		{
			LogFramed(*StrikeName, TEXT("the hit point"), Weapons.GetAimPoint());
		}
		// The front and forearms views are the lead's (its body square to the camera); the partner's views stop here.
		StrikePhase = bShotClose && StrikeCamera && !bShotAllyStrikes ? 5 : 4;
		return true;
	}
	case 5:
	{
		// In front of the striking limb, off to its side and a little above, looking back at it.
		const AFTArenaFighter* Lead = Runner->GetPlayerFigure();
		FName Bone;
		FVector At;
		bool bLeft = false;
		StrikePhase = Weapons.HasGauntlets() && StrikeShots == 1 ? 2 : 4;
		if (Lead && Weapons.GetStrikeLimb(Bone, At, bLeft))
		{
			const FVector Ahead = Lead->GetActorForwardVector().GetSafeNormal2D();
			const FVector Side = Lead->GetActorRightVector().GetSafeNormal2D() * (bLeft ? -1.0 : 1.0);
			const FVector From = At + (Ahead * 0.7 + Side * 0.55 + FVector(0.0, 0.0, 0.25)).GetSafeNormal() * kArenaFrontDistance;
			if (AimStrikeCamera(From, At))
			{
				ShotHoldUntil = ShotWall + kArenaCloseSettle;
				StrikePhase = 6;
			}
		}
		return true;
	}
	case 6:
	{
		const FString Front = StrikeName + TEXT("_front");
		TakeShot(*Front, false);
		FName Bone;
		FVector At;
		bool bLeft = false;
		if (Weapons.GetStrikeLimb(Bone, At, bLeft))
		{
			LogFramed(*Front, *Bone.ToString(), At);
		}
		StrikePhase = Weapons.HasGauntlets() && StrikeShots == 1 ? 2 : 4;
		return true;
	}
	case 2:
	{
		// Both forearms: from ahead of the lead on the striking side, a little above them.
		const AFTArenaFighter* Lead = Runner->GetPlayerFigure();
		FName Bone;
		FVector Hand, Mid;
		bool bLeft = false;
		StrikePhase = 4;
		if (Lead && Weapons.GetForearms(Mid) && Weapons.GetStrikeLimb(Bone, Hand, bLeft))
		{
			const FVector Ahead = Lead->GetActorForwardVector().GetSafeNormal2D();
			const FVector Side = Lead->GetActorRightVector().GetSafeNormal2D() * (bLeft ? -1.0 : 1.0);
			const FVector From = Mid + (Ahead + Side).GetSafeNormal() * kArenaArmsDistance + FVector(0.0, 0.0, 20.0);
			if (AimStrikeCamera(From, Mid))
			{
				ShotHoldUntil = ShotWall + kArenaCloseSettle;
				StrikePhase = 3;
			}
		}
		return true;
	}
	case 3:
	{
		const FString Arms = StrikeName + TEXT("_arms");
		TakeShot(*Arms, false);
		FVector Mid;
		if (Weapons.GetForearms(Mid))
		{
			LogFramed(*Arms, TEXT("the forearms' middle"), Mid);
		}
		StrikePhase = 4;
		return true;
	}
	default:
		// Back to the fight.
		Weapons.Thaw();
		if (bShotAllyStrikes)
		{
			Runner->ThawPartnerImpact();
		}
		EndCloseCamera();
		StrikePhase = 0;
		return true;
	}
}

void AFTArenaGameMode::EndCloseCamera()
{
	if (!StrikeCamera)
	{
		return;
	}
	if (APlayerController* PC = GetPC())
	{
		PC->SetViewTarget(Runner->GetPlayerFigure());
		if (AHUD* Hud = PC->GetHUD())
		{
			Hud->bShowHUD = true;
		}
	}
	StrikeCamera->Destroy();
	StrikeCamera = nullptr;
}

bool AFTArenaGameMode::GunShot()
{
	FFTLeadWeapons& Weapons = Runner->GetLeadWeapons();
	const AFTArenaFighter* Lead = Runner->GetPlayerFigure();
	FVector At;
	if (!Lead || !Weapons.GetMuzzle(At))
	{
		GunPhase = 7;
		return false;
	}
	switch (GunPhase)
	{
	case 0:
	case 3:
		// Into the holster, then back in the hand; the camera goes on the next frame, with the pistol where it now is.
		Weapons.SetHolstered(GunPhase == 0);
		++GunPhase;
		return true;
	case 1:
	case 4:
	{
		// Off the lead's right side and a little ahead and above, on the pistol.
		const FVector Dir = Lead->GetActorRightVector().GetSafeNormal2D() * 0.85 + Lead->GetActorForwardVector().GetSafeNormal2D() * 0.45
			+ FVector(0.0, 0.0, 0.2);
		if (AimStrikeCamera(At + Dir.GetSafeNormal() * kArenaGunDistance, At))
		{
			ShotHoldUntil = ShotWall + kArenaCloseSettle;
			++GunPhase;
		}
		else
		{
			Weapons.SetHolstered(false);
			GunPhase = 7;
		}
		return true;
	}
	case 2:
	case 5:
	{
		const TCHAR* Name = GunPhase == 2 ? TEXT("1_holstered") : TEXT("1_drawn");
		TakeShot(Name, false);
		LogFramed(Name, TEXT("the pistol's muzzle"), At);
		++GunPhase;
		return true;
	}
	default:
		EndCloseCamera();
		GunPhase = 7;
		return true;
	}
}

bool AFTArenaGameMode::AimStrikeCamera(const FVector& From, const FVector& At)
{
	APlayerController* PC = GetPC();
	if (!PC)
	{
		return false;
	}
	ACameraActor* Camera = Cast<ACameraActor>(StrikeCamera.Get());
	if (Camera)
	{
		Camera->SetActorLocationAndRotation(From, (At - From).Rotation());
	}
	else
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Camera = GetWorld()->SpawnActor<ACameraActor>(From, (At - From).Rotation(), Params);
		if (!Camera)
		{
			return false;
		}
		Camera->GetCameraComponent()->SetFieldOfView(kArenaCloseFov);
		StrikeCamera = Camera;
	}
	PC->SetViewTarget(Camera);
	if (AHUD* Hud = PC->GetHUD())
	{
		Hud->bShowHUD = false;
	}
	return true;
}

bool AFTArenaGameMode::AimAtStrike()
{
	if (bShotAllyStrikes)
	{
		// The partner's cast: mid-flight from behind and beside the casting hand, looking along the aim at the bolt's
		// middle, every other one from in front of the hand looking back at it (the caster's face and the bolt coming
		// at the lens); its landing from 1 m short of the impact (the runner's, frozen with the view; else the hit
		// point), on the partner's side, looking at it.
		const AFTArenaFighter* Ally = Runner->GetAllyFigure();
		const FFTLeadWeapons& Weapons = Runner->GetAllyWeapons();
		FName Bone;
		FVector Hand;
		bool bLeft = false;
		if (!Ally || !Weapons.GetStrikeLimb(Bone, Hand, bLeft))
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("Arena: view %s: the partner has no body to frame; the view stays on the follow camera."), *StrikeName);
			return false;
		}
		const FVector Hit = Weapons.GetAimPoint();
		FVector Aim = (Hit - Hand).GetSafeNormal();
		if (Aim.IsNearlyZero())
		{
			Aim = Ally->GetActorForwardVector().GetSafeNormal2D();
		}
		const FVector Side = FVector::CrossProduct(FVector::UpVector, Aim).GetSafeNormal() * (bLeft ? -1.0 : 1.0);
		const FVector Back = (-Aim * 0.8 + Side * 0.5 + FVector(0.0, 0.0, 0.3)).GetSafeNormal() * kArenaAllyCloseDistance;
		const FVector Front = (Aim * 0.8 + Side * 0.5 + FVector(0.0, 0.0, 0.3)).GetSafeNormal() * kArenaAllyCloseDistance;
		const bool bFront = !bStrikeViewImpact && (StrikeShots / 2) % 2 == 0; // s4, s8, ...
		FVector Impact;
		const bool bImpact = bStrikeViewImpact && Runner->GetPartnerImpactAt(Impact);
		const FVector Landing = bImpact ? Impact : Hit;
		const FVector From = bStrikeViewImpact ? Landing + Back : Hand + (bFront ? Front : Back);
		const FVector At = bStrikeViewImpact ? Landing : (bFront ? Hand : (Hand + Hit) * 0.5);
		if (!AimStrikeCamera(From, At))
		{
			return false;
		}
		UE_LOG(LogForgottenThird, Display, TEXT("Arena: view %s: partner close camera, %s view, %.0f cm off the %s."), *StrikeName,
			bStrikeViewImpact ? TEXT("landing") : (bFront ? TEXT("mid-flight front") : TEXT("mid-flight")), kArenaAllyCloseDistance,
			bStrikeViewImpact ? (bImpact ? TEXT("partner impact") : TEXT("hit point (no partner impact running)")) : *Bone.ToString());
		return true;
	}
	const AFTArenaFighter* Lead = Runner->GetPlayerFigure();
	FName Bone;
	FVector At;
	bool bLeft = false;
	if (!Lead || !Runner->GetLeadWeapons().GetStrikeLimb(Bone, At, bLeft))
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Arena: view %s: the lead has no body to frame; the view stays on the follow camera."), *StrikeName);
		return false;
	}
	// Square to the lead's side, on the striking limb's side, level with it.
	const FVector Side = Lead->GetActorRightVector().GetSafeNormal2D() * (bLeft ? -1.0 : 1.0);
	if (!AimStrikeCamera(At + Side * kArenaCloseDistance, At))
	{
		return false;
	}
	UE_LOG(LogForgottenThird, Display, TEXT("Arena: view %s: close camera on %s, %.0f cm off the lead's %s side."), *StrikeName, *Bone.ToString(),
		kArenaCloseDistance, bLeft ? TEXT("left") : TEXT("right"));
	return true;
}

void AFTArenaGameMode::LogFramed(const TCHAR* View, const TCHAR* What, const FVector& At) const
{
	const APlayerController* PC = GetPC();
	FVector2D Screen;
	int32 Width = 0, Height = 0;
	if (!PC || !PC->PlayerCameraManager)
	{
		return;
	}
	PC->GetViewportSize(Width, Height);
	if (Width <= 0 || Height <= 0 || !PC->ProjectWorldLocationToScreen(At, Screen))
	{
		UE_LOG(LogForgottenThird, Display, TEXT("Arena: view %s: %s is not in the frame."), View, What);
		return;
	}
	const double Distance = FVector::Dist(PC->PlayerCameraManager->GetCameraLocation(), At) / 100.0;
	UE_LOG(LogForgottenThird, Display, TEXT("Arena: view %s: %s at (%.2f, %.2f) of the frame, %.2f m from the camera."), View, What,
		Screen.X / static_cast<double>(Width), Screen.Y / static_cast<double>(Height), Distance);
}

bool AFTArenaGameMode::OverviewShot()
{
	APlayerController* PC = GetPC();
	if (!PC || ShotWall < ShotDelay)
	{
		return ShotWall < ShotDelay;
	}
	if (OverviewPhase == 0)
	{
		// High over the south-west of the zone, looking at its middle; if the scene is in the way (a building), the
		// camera comes in along the line until it is clear.
		// -ArenaWorldView's camera is low over the same side, a wide look across the zone at the scene round it.
		const float Distance = FMath::Max(Fit.ring.radius * 2.6f, 30.f);
		const FVector Target(Fit.zone.centre.x * 100.0, Fit.zone.centre.y * 100.0, ZoneZ + 200.0);
		FVector From = Target + (bWorldView ? FVector(-0.7 * Distance, -0.7 * Distance, 0.16 * Distance)
			: FVector(-0.55 * Distance, -0.55 * Distance, 0.75 * Distance)) * 100.0;
		FHitResult Block;
		FCollisionQueryParams Query(SCENE_QUERY_STAT(ArenaOverview), false);
		if (GetWorld()->SweepSingleByChannel(Block, Target, From, FQuat::Identity, ECC_Camera, FCollisionShape::MakeSphere(80.f), Query))
		{
			From = Target + (From - Target) * FMath::Max(0.25f, Block.Time * 0.9f);
		}
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ACameraActor* Camera = GetWorld()->SpawnActor<ACameraActor>(From, (Target - From).Rotation(), Params);
		if (!Camera)
		{
			OverviewPhase = 2;
			return false;
		}
		Camera->GetCameraComponent()->SetFieldOfView(70.f);
		OverviewCamera = Camera;
		const ftcore::ArenaZone& Z = Fit.zone;
		const int32 Sides = bWorldView ? 0 : Z.shape == ftcore::ZoneShape::Circle ? 72 : static_cast<int32>(Z.vertCount);
		const int32 Obstacles = bWorldView ? 0 : static_cast<int32>(Z.obstacleCount);
		const int32 Mouths = bWorldView ? 0 : static_cast<int32>(Fit.mouthCount);
		// The walls are invisible in play; for this picture they are drawn: green where the zone ends, red for an
		// obstacle, yellow across a road the wall meets.
		const float LineZ = static_cast<float>(ZoneZ) + 60.f;
		const auto Line = [&](const ftcore::Vec2& A, const ftcore::Vec2& B, const FColor& Colour, float Thick)
		{
			DrawDebugLine(GetWorld(), FVector(A.x * 100.0, A.y * 100.0, LineZ), FVector(B.x * 100.0, B.y * 100.0, LineZ), Colour, false, 6.f, 0, Thick);
		};
		for (int32 I = 0; I < Sides; ++I)
		{
			ftcore::Vec2 A, B;
			if (Z.shape == ftcore::ZoneShape::Circle)
			{
				const float A0 = UE_TWO_PI * static_cast<float>(I) / 72.f, A1 = UE_TWO_PI * static_cast<float>(I + 1) / 72.f;
				A = ftcore::Vec2{Z.centre.x + Z.radius * FMath::Cos(A0), Z.centre.y + Z.radius * FMath::Sin(A0)};
				B = ftcore::Vec2{Z.centre.x + Z.radius * FMath::Cos(A1), Z.centre.y + Z.radius * FMath::Sin(A1)};
			}
			else
			{
				A = Z.verts[static_cast<size_t>(I)];
				B = Z.verts[static_cast<size_t>((I + 1) % Z.vertCount)];
			}
			Line(A, B, FColor(60, 255, 90), 25.f);
		}
		for (int32 O = 0; O < Obstacles; ++O)
		{
			const ftcore::ZoneObstacle& Piece = Z.obstacles[static_cast<size_t>(O)];
			for (int32 K = 0; K < 8; ++K)
			{
				ftcore::Vec2 A, B;
				if (Piece.box)
				{
					const float Cx[4] = {-1.f, 1.f, 1.f, -1.f}, Cy[4] = {-1.f, -1.f, 1.f, 1.f};
					if (K >= 4)
					{
						break;
					}
					const auto Corner = [&](int32 N)
					{
						const float Lx = Cx[N] * Piece.half.x, Ly = Cy[N] * Piece.half.y;
						return ftcore::Vec2{Piece.at.x + Lx * FMath::Cos(Piece.yaw) - Ly * FMath::Sin(Piece.yaw), Piece.at.y + Lx * FMath::Sin(Piece.yaw) + Ly * FMath::Cos(Piece.yaw)};
					};
					A = Corner(K);
					B = Corner((K + 1) % 4);
				}
				else
				{
					const float A0 = UE_TWO_PI * static_cast<float>(K) / 8.f, A1 = UE_TWO_PI * static_cast<float>(K + 1) / 8.f;
					A = ftcore::Vec2{Piece.at.x + Piece.radius * FMath::Cos(A0), Piece.at.y + Piece.radius * FMath::Sin(A0)};
					B = ftcore::Vec2{Piece.at.x + Piece.radius * FMath::Cos(A1), Piece.at.y + Piece.radius * FMath::Sin(A1)};
				}
				Line(A, B, FColor(255, 70, 60), 20.f);
			}
		}
		for (int32 M = 0; M < Mouths; ++M)
		{
			const ftcore::ZoneMouth& Mouth = Fit.mouths[static_cast<size_t>(M)];
			const ftcore::Vec2 Along{-Mouth.out.y * Mouth.width * 0.5f, Mouth.out.x * Mouth.width * 0.5f};
			Line(ftcore::Vec2{Mouth.at.x - Along.x, Mouth.at.y - Along.y}, ftcore::Vec2{Mouth.at.x + Along.x, Mouth.at.y + Along.y}, FColor(255, 220, 40), 30.f);
		}
		PC->SetViewTarget(Camera);
		if (AHUD* Hud = PC->GetHUD())
		{
			Hud->bShowHUD = false;
		}
		OverviewPhase = 1;
		ShotHoldUntil = ShotWall + 1.5;
		return true;
	}
	if (OverviewPhase == 1)
	{
		// The screenshot is taken on the next frame, so the camera stays until the hold after it has passed.
		TakeShot(bWorldView ? TEXT("0_world") : TEXT("0_overview"), false);
		OverviewPhase = 2;
		return true;
	}
	PC->SetViewTarget(Runner->GetPlayerFigure());
	if (AHUD* Hud = PC->GetHUD())
	{
		Hud->bShowHUD = true;
	}
	if (OverviewCamera)
	{
		OverviewCamera->Destroy();
	}
	OverviewPhase = 3;
	ShotHoldUntil = ShotWall + 0.7;
	return true;
}

bool AFTArenaGameMode::EdgeShot()
{
	if (OverviewPhase < 3 || ShotWall < ShotHoldUntil)
	{
		return OverviewPhase < 3;
	}
	if (EdgePhase == 0)
	{
		// The wall point on the player's left (the lane's normal), the player 1.4 m inside it.
		const ftcore::Vec2 Face = Fit.playerFacing;
		const ftcore::Vec2 Left{-Face.y, Face.x};
		float Lo = 0.f, Hi = Fit.zone.radius * 1.05f;
		for (int32 It = 0; It < 24; ++It)
		{
			const float Mid = 0.5f * (Lo + Hi);
			(Fit.zone.contains(ftcore::Vec2{Fit.zone.centre.x + Left.x * Mid, Fit.zone.centre.y + Left.y * Mid}, 0.f) ? Lo : Hi) = Mid;
		}
		const float Inside = FMath::Max(0.f, Lo - 1.4f);
		const ftcore::Vec2 At{Fit.zone.centre.x + Left.x * Inside, Fit.zone.centre.y + Left.y * Inside};
		Runner->PutPlayerAt(At);
		EdgePhase = 1;
		ShotHoldUntil = ShotWall + 2.0; // the camera's lag settles
		return true;
	}
	if (EdgePhase == 1)
	{
		TakeShot(TEXT("0b_edge"), false);
		EdgePhase = 2;
		return true;
	}
	Runner->Restart(); // the fight as it began
	EdgePhase = 3;
	ShotHoldUntil = ShotWall + 1.0;
	return true;
}

// After the fight's step, so the frame a hit lands on is age 0 for the HUD as well (uiHitWatchStep sees the new stamp on
// that frame's draw). The views never hold the fight: the strip is the flash as it plays.
void AFTArenaGameMode::HitStrip(float DeltaSeconds)
{
#if !UE_BUILD_SHIPPING
	if (ShotPrefix.IsEmpty() || NextShotHit >= ShotHit.Num())
	{
		return;
	}
	const double Stamp = Runner->GetPlayerHitTime();
	if (!bShotHitArmed)
	{
		// Armed once the ring view is in, against the stamp then (a hit before it is not the strip's).
		if (ShotsTaken > 0)
		{
			bShotHitArmed = true;
			ShotHitStamp = Stamp;
			bShotHitRunning = ShotStripPost > 0;
		}
		if (!bShotHitRunning)
		{
			return;
		}
	}
	if (ShotStripPost > 0)
	{
		// The every-frame strip: before the hit only a ring of the last ShotStripRing views (strip_pre_<frame % ring>, each
		// overwritten), from the frame the stamp moves on (logged as the hit's) every view as strip_<frame>, to the hit
		// plus ShotStripPost (12 at most), then stop.
		if (ShotStripHitFrame < 0 && Stamp != ShotHitStamp && Stamp >= 0.0)
		{
			ShotStripHitFrame = ShotStripFrame;
			ShotHitStamp = Stamp;
			UE_LOG(LogForgottenThird, Display, TEXT("Arena: strip hit lands on frame %d (engine frame %llu); strip_pre_* hold frames %d to %d."),
				ShotStripHitFrame, static_cast<unsigned long long>(GFrameCounter), FMath::Max(0, ShotStripHitFrame - ShotStripRing),
				ShotStripHitFrame - 1);
		}
		const double Hold = ShotHoldUntil;
		const FString Name = ShotStripHitFrame >= 0 ? FString::Printf(TEXT("strip_%05d"), ShotStripFrame)
													: FString::Printf(TEXT("strip_pre_%d"), ShotStripFrame % ShotStripRing);
		TakeShot(*Name, false);
		ShotHoldUntil = Hold;
		UE_LOG(LogForgottenThird, Display, TEXT("Arena: strip view %d as %s (engine frame %llu, step %.4f s)."), ShotStripFrame, *Name,
			static_cast<unsigned long long>(GFrameCounter), DeltaSeconds);
		++ShotStripFrame;
		const bool bDone = ShotStripHitFrame >= 0 ? ShotStripFrame > ShotStripHitFrame + ShotStripPost : ShotStripFrame >= 900;
		if (bDone)
		{
			NextShotHit = ShotHit.Num();
			bShotHitRunning = false;
		}
		return;
	}
	if (!bShotHitRunning)
	{
		if (Stamp == ShotHitStamp || Stamp < 0.0)
		{
			ShotHitStamp = Stamp;
			return;
		}
		bShotHitRunning = true;
		ShotHitStamp = Stamp;
		ShotHitAge = 0.0;
	}
	else
	{
		ShotHitAge += DeltaSeconds;
	}
	// Due on the first frame at or past the age (less a quarter frame, so 0.1 s at 60 Hz does not slip a whole frame).
	if (ShotHitAge + 0.25 * DeltaSeconds >= ShotHit[NextShotHit])
	{
		const double Hold = ShotHoldUntil;
		TakeShot(*FString::Printf(TEXT("hit_%03d"), FMath::RoundToInt(ShotHit[NextShotHit] * 1000.0)), false);
		ShotHoldUntil = Hold;
		UE_LOG(LogForgottenThird, Display, TEXT("Arena: hit view %d of %d at hit age %.3f s (asked %.3f s)."), NextShotHit + 1, ShotHit.Num(),
			ShotHitAge, ShotHit[NextShotHit]);
		++NextShotHit;
		bShotHitRunning = NextShotHit < ShotHit.Num();
	}
#endif
}

void AFTArenaGameMode::TakeShot(const TCHAR* Name, bool bCounted)
{
	const FString File = FString::Printf(TEXT("%s_%s.png"), *ShotPrefix, Name);
	if (bShotUi)
	{
		// -ArenaShotUi: the viewport's own frame with the UI drawn, Slate widgets included (the new UI's captures); the
		// size is the window's (-ResX/-ResY).
		FScreenshotRequest::RequestScreenshot(File, true, false);
	}
	// The game viewport handles HighResShot; the engine's own Exec doesn't.
	else if (UGameViewportClient* Viewport = GEngine ? GEngine->GameViewport.Get() : nullptr)
	{
		Viewport->Exec(GetWorld(), *FString::Printf(TEXT("HighResShot 1600x900 filename=\"%s\""), *File), *GLog);
	}
	UE_LOG(LogForgottenThird, Display, TEXT("Arena: view %s."), *File);
	if (bCounted)
	{
		++ShotsTaken;
	}
	ShotHoldUntil = ShotWall + kArenaShotHold;
}
