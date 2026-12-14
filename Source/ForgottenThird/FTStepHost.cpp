#include "FTStepHost.h"

#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/PackageName.h"
#include "TimerManager.h"

#include "ForgottenThird.h"
#include "FTGameInstance.h"
#include "FTMapLinkSubsystem.h"
#include "FTStoryStateSubsystem.h"
#include "FTStorySubsystem.h"
#include "FTText.h"

#include "ftcore/ArenaRewards.h"
#include "ftcore/FightRoute.h"
#include "ftcore/GameplayPlan.h"
#include "ftcore/GiftSlot.h"
#include "ftcore/StoryChain.h"
#include "ftcore/StoryRunner.h"
#include "ftcore/WorldLayout.h"

using ftcore::CombatKind;
using ftcore::GameplayScreen;
using ftcore::StoryRunner;

namespace
{
FString MapPackage(const FString& Map)
{
	return FT::ToFString(ftcore::mapPackage(FT::ToUtf8(Map)));
}

bool MapExists(const FString& Map)
{
	return !Map.IsEmpty() && FPackageName::DoesPackageExist(MapPackage(Map));
}

// Where a step plays, worked out before anything is changed or logged.
struct FStepRoute
{
	FString Map;
	GameplayScreen Screen = GameplayScreen::Stub;
	CombatKind Combat = CombatKind::Rhythm;
	// A step in one of the big worlds: the world's id, the district, the scene's style, and the world
	// the overworld hop starts from (empty: no hop).
	FString World;
	int32 District = -1;
	FString Style;
	FString FromWorld;
	// The scene's world map when it isn't built, and that world's id.
	FString MissingMap;
	FString MissingWorld;
	// The system a fight's encounter names, and why it can't play here when it can't (Combat is
	// Rhythm then).
	CombatKind Wanted = CombatKind::Rhythm;
	const TCHAR* FallbackWhy = nullptr;
	// The step can't play as written and falls back to nothing: it rolls back to the title (Prepare returns empty).
	bool bRefused = false;
	// An arena fight on a stage: the zone id and the line-up's enemy ids (FFTStoryCarry::Stage, Lineup).
	FString Stage;
	FString Lineup;
	// The boss script the arena stage plays (the row's `boss`; empty: none, and never on the Beat stage).
	FString BossScript;
	// The battle step's fight id; the start the step opens at (engine frame), when its scene or step gives one.
	FString FightId;
	// A fight in stages: the stage routed here and how many the fight has (1 for every other step).
	int32 FightStage = 0;
	int32 FightStages = 1;
	bool bHasStart = false;
	FVector StartAt = FVector::ZeroVector;
	float StartYaw = 0.f;
	float StartRing = 0.f; // the places row's ring (m; 0: none)
};

// What a step names of its own place: the beat's `world` and `start` params (ftcore::stepPlace).
struct FStepOverride
{
	std::string_view World;
	std::string_view Start;
};

// The step's fight id (the beat's `fight` param, one id per battle step in step order) and its own place, for step
// `StepIndex` of `Plan`, the runner's current beat. Every RouteStep call takes its two last arguments from here.
struct FStepLookup
{
	std::string_view FightId;
	FStepOverride Own;
};

FStepLookup LookupStep(const StoryRunner& Runner, const ftcore::GameplayPlan& Plan, uint32 StepIndex)
{
	FStepLookup Look;
	Look.Own = FStepOverride{Runner.param("world"), Runner.param("start")};
	if (StepIndex >= Plan.size() || ftcore::screenRoutesTo(Plan.step(StepIndex).screen) != GameplayScreen::Battle)
	{
		return Look;
	}
	uint32 Ordinal = 0;
	for (uint32 I = 0; I < StepIndex; ++I)
	{
		Ordinal += ftcore::screenRoutesTo(Plan.step(I).screen) == GameplayScreen::Battle ? 1u : 0u;
	}
	Look.FightId = ftcore::fightIdAt(Runner.param("fight"), Ordinal);
	return Look;
}

enum class EPlaced : uint8
{
	NoWorld, // the scene isn't placed in a big world
	NotBuilt, // it is, but the world's map isn't built
	Placed,
};

// Puts a step on its scene's world map, or on the overworld first when the last field step was in
// another world. A beat that names no place of its own may have one in the -Links folder's scene places (an interior or
// a station: ftcore::mapScenePlace, the step's row before the scene's): the step opens there, at that start.
EPlaced PlaceInWorld(const UFTGameInstance& GI, std::string_view Scene, uint32 Beat, uint32 StepIndex, const FStepOverride& Own, FStepRoute& Route)
{
	const ftcore::WorldTable& Worlds = GI.GetWorlds();
	// The places table (scene, beat, step) for a step with no start of its own: a room, a station, or the second
	// world's half of a two-world scene (its row must be on that world's map).
	if (Own.Start.empty())
	{
		if (UFTMapLinkSubsystem* Links = GI.GetSubsystem<UFTMapLinkSubsystem>(); Links && Links->HasLinks())
		{
			FString Map, WorldId;
			FVector At = FVector::ZeroVector;
			float Yaw = 0.f;
			float Ring = 0.f;
			if (Links->PlaceFor(FT::ToFString(Scene), static_cast<int32>(Beat), static_cast<int32>(StepIndex), Map, At, Yaw, WorldId, Ring)
				&& (Own.World.empty() || WorldId == FT::ToFString(Own.World)))
			{
				const int W = Worlds.findWorld(FT::ToUtf8(WorldId));
				Route.Map = Map;
				Route.World = WorldId;
				Route.District = 0;
				Route.Style = W >= 0 ? FT::ToFString(Worlds.worlds[static_cast<size_t>(W)].style) : FString();
				Route.bHasStart = true;
				Route.StartAt = At;
				Route.StartYaw = Yaw;
				Route.StartRing = Ring;
				UE_LOG(LogForgottenThird, Display, TEXT("Story: %s beat %d step %d opens at its place on %s."), *FT::ToFString(Scene), static_cast<int32>(Beat), static_cast<int32>(StepIndex), *Map);
				return EPlaced::Placed;
			}
		}
	}
	ftcore::StepPlace Place;
	std::string Why;
	if (!ftcore::stepPlace(Worlds, Scene, Own.World, Own.Start, Place, &Why))
	{
		if (!Own.World.empty() || !Own.Start.empty())
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("Story: %s: the step's own place doesn't read (%s)."), *FT::ToFString(Scene), *FT::ToFString(Why));
		}
		return EPlaced::NoWorld;
	}
	const ftcore::WorldSpec& World = Worlds.worlds[static_cast<size_t>(Place.world)];
	const ftcore::WorldScene* Row = Worlds.findScene(Scene);
	// The grey map when the game runs on grey maps and the world has one (ftcore::WorldSpec::mapFor).
	const FString WorldMap = FT::ToFString(World.mapFor(GI.bGreyMaps));
	if (!MapExists(WorldMap))
	{
		Route.MissingMap = WorldMap;
		Route.MissingWorld = FT::ToFString(World.id);
		return EPlaced::NotBuilt;
	}
	Route.Map = WorldMap;
	Route.World = FT::ToFString(World.id);
	Route.District = static_cast<int32>(Place.district);
	Route.Style = FT::ToFString(Row && !Row->style.empty() && Row->world == static_cast<uint32>(Place.world) ? Row->style : World.style);
	// Starts are plan points of the world's grey map, where they were measured: on the normal map they don't apply.
	if (Place.hasStart && GI.bGreyMaps && !World.grey.empty())
	{
		// A scene with a start begins there: no district spawn, and no overworld walk from the last world.
		const ftcore::EngineStart At = ftcore::planStartToEngine(Place.start, World.startSide());
		Route.bHasStart = true;
		Route.StartAt = FVector(At.x, At.y, At.z);
		Route.StartYaw = static_cast<float>(At.yaw);
		return EPlaced::Placed;
	}
	if (!Own.World.empty())
	{
		// A step that names its own world is half of a two-world scene: the other world's map opens at the step
		// boundary, a cut, with no overworld walk between the halves.
		return EPlaced::Placed;
	}
	const FString OverMap = FT::ToFString(Worlds.overworld.map);
	if (Worlds.overworld.present && !GI.LastWorld.IsEmpty() && GI.LastWorld != Route.World && MapExists(OverMap))
	{
		Route.Map = OverMap;
		Route.FromWorld = GI.LastWorld;
	}
	return EPlaced::Placed;
}

FStepRoute RouteStep(const UFTGameInstance& GI, std::string_view Scene, uint32 Beat, uint32 StepIndex, const ftcore::GameplayStep& Step,
	std::string_view FightId, const FStepOverride& Own)
{
	FStepRoute Route;
	Route.Screen = ftcore::screenRoutesTo(Step.screen);
	Route.Map = FTStep::ScreenMap(Route.Screen);
	if (Route.Screen == GameplayScreen::Field)
	{
		const EPlaced Where = PlaceInWorld(GI, Scene, Beat, StepIndex, Own, Route);
		// One line per routed field step, for the run's checks: the map it goes to and why (a fallback says so).
		UE_LOG(LogForgottenThird, Display, TEXT("Story: the field step at %s beat %d step %d goes to %s (%s)."), *FT::ToFString(Scene),
			static_cast<int32>(Beat), static_cast<int32>(StepIndex), *Route.Map,
			Where == EPlaced::NotBuilt ? TEXT("its world's map is not built: the Explore map")
			: Where == EPlaced::NoWorld ? TEXT("no world: the Explore map")
			: !Route.FromWorld.IsEmpty() ? TEXT("the overworld first")
			: Route.bHasStart ? TEXT("its start") : TEXT("its world, a district spawn"));
	}
	else if (Route.Screen == GameplayScreen::Battle)
	{
		// One decision for every fight (ftcore::routeFight): its row by fight id, else by (scene, beat, step), else
		// the default block; Turns only when the data says rhythm; a fight with nothing to play is refused, loudly.
		const ftcore::EncounterTable& Table = GI.GetEncounters();
		const ftcore::FightWant Whole = ftcore::fightWant(Table, FightId, Scene, Beat, StepIndex);
		// A fight in stages routes the stage it is on: the arena stage first, then the Beat stage (its `then`).
		Route.FightStages = ftcore::fightStageCount(Whole);
		Route.FightStage = FMath::Clamp(GI.FightStage, 0, Route.FightStages - 1);
		const ftcore::FightWant Want = ftcore::fightWantAtStage(Whole, static_cast<uint8>(Route.FightStage));
		Route.Wanted = Want.combat;
		Route.FightId = FT::ToFString(FightId);
		Route.BossScript = Want.entry && Want.combat == CombatKind::Arena ? FT::ToFString(Want.entry->boss) : FString();
		std::string Ids;
		const bool bLineup = ftcore::lineupIds(GI.GetRoster(), Want.entry ? Want.entry->lineup : Table.fallback, Ids);
		FStepRoute Placed = Route;
		const EPlaced Where = PlaceInWorld(GI, Scene, Beat, StepIndex, Own, Placed);
		const ftcore::FightPlaced Place = Where == EPlaced::Placed ? ftcore::FightPlaced::Placed
			: Where == EPlaced::NotBuilt ? ftcore::FightPlaced::NotBuilt : ftcore::FightPlaced::NoWorld;
		const ftcore::FightRoute Fight = ftcore::routeFight(Want, Want.hasStage(), Place, MapExists(FTStep::ArenaMap()),
			MapExists(FTStep::BeatMap()), bLineup);
		switch (Fight.where)
		{
		case ftcore::FightWhere::InWorld:
			Route = Placed;
			Route.Combat = CombatKind::Arena;
			Route.Lineup = FT::ToFString(Ids);
			break;
		case ftcore::FightWhere::Stage:
			Route.Map = FTStep::ArenaMap();
			Route.Combat = CombatKind::Arena;
			Route.Stage = FT::ToFString(Want.hasStage() ? Want.entry->stage : Table.fallbackStage);
			Route.Lineup = FT::ToFString(Ids);
			break;
		case ftcore::FightWhere::BeatMap:
			Route.Map = FTStep::BeatMap();
			Route.Combat = CombatKind::Beat;
			break;
		case ftcore::FightWhere::BattleDemo:
			break; // the old Turns screen: the data says rhythm
		case ftcore::FightWhere::Refuse:
			// One clear line, then the step goes back as any refused step does (Prepare returns no map).
			UE_LOG(LogForgottenThird, Error, TEXT("Story: the fight at %s beat %d step %d (fight id %s) does not play: %s. The step goes back."),
				*FT::ToFString(Scene), static_cast<int32>(Beat), static_cast<int32>(StepIndex), FightId.empty() ? TEXT("none") : *FT::ToFString(FightId),
				*FT::ToFString(ftcore::fightWhyText(Fight.why)));
			Route.bRefused = true;
			break;
		}
		if (Fight.why == ftcore::FightWhy::NoWorldStage || Fight.why == ftcore::FightWhy::NotBuiltStage)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("Story: the fight at %s beat %d step %d: %s."), *FT::ToFString(Scene), static_cast<int32>(Beat),
				static_cast<int32>(StepIndex), *FT::ToFString(ftcore::fightWhyText(Fight.why)));
		}
	}
	else if (Route.Screen == GameplayScreen::Cutscene)
	{
		// Lookahead: a CG in a scene placed in a built world plays on that world's map, around the lead at
		// the district's spawn, so the field steps beside it play in place. One that would need the
		// overworld hop first plays on the stage, and the hop waits for the next field step (the route
		// keeps no world, so LastWorld stays as it was).
		FStepRoute Placed = Route;
		if (PlaceInWorld(GI, Scene, Beat, StepIndex, Own, Placed) == EPlaced::Placed && Placed.FromWorld.IsEmpty())
		{
			Route = Placed;
		}
	}
	return Route;
}

struct FStepJudgement
{
	ftcore::StepVerdict Verdict = ftcore::StepVerdict::Advance;
	ftcore::LossRule Rule = ftcore::LossRule::Retry;
	bool bFight = false;
	bool bHasSets = false;
};

// ftcore::judgeStep for a carried step that came back done, on the runner's current beat (the loader
// already refused a `lose` param it can't read).
FStepJudgement Judge(const UFTGameInstance& GI, const StoryRunner& Runner, const FFTStoryCarry& Carry)
{
	FStepJudgement J;
	J.bFight = ftcore::screenRoutesTo(Carry.Screen) == GameplayScreen::Battle;
	ftcore::lossRuleFromName(Runner.param("lose"), J.Rule);
	J.bHasSets = !Runner.param("sets").empty();
	const uint32 Cap = Carry.bAutoPlay ? FTStep::kAutoFightRetries : 0;
	J.Verdict = ftcore::judgeStep(J.bFight, Carry.bWon, J.Rule, J.bHasSets, static_cast<uint32>(FMath::Max(GI.StepRetries, 0)), Cap);
	return J;
}

// The runner is still on the carried beat, and the chain on the carried step.
bool OnCarriedBeat(const UFTGameInstance& GI, const StoryRunner& Runner, const FFTStoryCarry& Carry)
{
	const ftcore::StoryPosition Pos = Runner.position();
	return Runner.state() == StoryRunner::State::Gameplay && FT::ToFString(Pos.scene) == Carry.Scene && static_cast<int32>(Pos.beat) == Carry.Beat
		&& (!GI.Chain.active() || static_cast<int32>(GI.Chain.step()) == Carry.Step);
}
} // namespace

bool FTStep::MapOpenable(const FString& Map)
{
	return MapExists(Map);
}

void FTStep::OpenMap(const UObject* WorldContext, const FString& Map, const FString& Options)
{
	UGameplayStatics::OpenLevel(WorldContext, FName(*MapPackage(Map)), true, Options);
}

const TCHAR* FTStep::ScreenMap(GameplayScreen Routed)
{
	switch (Routed)
	{
	case GameplayScreen::Battle: return TEXT("BattleDemo");
	case GameplayScreen::Field: return TEXT("Explore");
	case GameplayScreen::Choice: return TEXT("Choice");
	case GameplayScreen::Qte: return TEXT("Qte");
	case GameplayScreen::Cutscene: return TEXT("Cutscene");
	case GameplayScreen::Banter: return TEXT("Banter");
	case GameplayScreen::Mini: return TEXT("Mini");
	case GameplayScreen::Box:
	case GameplayScreen::Stub: break;
	}
	return TEXT("Stub");
}

EFTStepHost FTStep::HostFor(GameplayScreen Routed, CombatKind Combat)
{
	switch (Routed)
	{
	case GameplayScreen::Field: return EFTStepHost::Field;
	case GameplayScreen::Cutscene: return EFTStepHost::Cutscene;
	case GameplayScreen::Battle: return Combat == CombatKind::Arena ? EFTStepHost::Arena : EFTStepHost::None;
	default: return EFTStepHost::None;
	}
}

const TCHAR* FTStep::HostName(EFTStepHost Host)
{
	switch (Host)
	{
	case EFTStepHost::Field: return TEXT("field");
	case EFTStepHost::Cutscene: return TEXT("cutscene");
	case EFTStepHost::Arena: return TEXT("arena");
	case EFTStepHost::None: break;
	}
	return TEXT("none");
}

FString FTStep::Prepare(UFTGameInstance& GI, const StoryRunner& Runner, const FString& ReturnMap, bool bAutoPlay)
{
	const ftcore::StoryChain& Chain = GI.Chain;
	const ftcore::GameplayStep& Step = Chain.current();
	const ftcore::StoryPosition Pos = Runner.position();
	const FStepLookup Look = LookupStep(Runner, Chain.plan(), Chain.step());
	const FStepRoute Route = RouteStep(GI, Pos.scene, Pos.beat, Chain.step(), Step, Look.FightId, Look.Own);

	FFTStoryCarry& Carry = GI.StoryCarry;
	Carry = FFTStoryCarry();
	Carry.bValid = true;
	Carry.ReturnMap = ReturnMap;
	Carry.Scene = FT::ToFString(Pos.scene);
	Carry.Beat = static_cast<int32>(Pos.beat);
	Carry.Kind = FT::ToFString(Runner.gameplayKindName());
	Carry.Screen = Route.Screen;
	Carry.Combat = Route.Combat;
	Carry.WantedCombat = Route.Wanted;
	Carry.Step = static_cast<int32>(Chain.step());
	Carry.StepCount = static_cast<int32>(Chain.count());
	Carry.StepLabel = FT::ToFString(Step.label());
	Carry.StepToken = FT::ToFString(Step.tokenName());
	Carry.World = Route.World;
	Carry.District = Route.District;
	Carry.Style = Route.Style;
	Carry.FromWorld = Route.FromWorld;
	Carry.Stage = Route.Stage;
	Carry.Lineup = Route.Lineup;
	Carry.FightId = Route.FightId;
	Carry.FightStage = Route.FightStage;
	Carry.FightStages = Route.FightStages;
	Carry.BossScript = Route.Combat == CombatKind::Arena ? Route.BossScript : FString();
	Carry.bHasStart = Route.bHasStart;
	Carry.StartAt = Route.StartAt;
	Carry.StartYaw = Route.StartYaw;
	Carry.StartRing = Route.StartRing;
	Carry.bAutoPlay = bAutoPlay;
	ftcore::LossRule Rule = ftcore::LossRule::Retry;
	const bool bRule = ftcore::lossRuleFromName(Runner.param("lose"), Rule);
	Carry.bCannotLose = bRule && Rule == ftcore::LossRule::Never;
	Carry.bLossBranch = bRule && Rule == ftcore::LossRule::Branch && !Runner.param("sets").empty();
	{
		// The story load refused any other word (StoryBuilder::param); none or companion is Companion.
		const FString Third = FT::ToFString(Runner.param("third"));
		if (Third.Equals(TEXT("vacant"), ESearchCase::IgnoreCase)) Carry.ThirdSlot = static_cast<uint8>(ftcore::SlotState::Vacant);
		else if (Third.Equals(TEXT("hostile"), ESearchCase::IgnoreCase)) Carry.ThirdSlot = static_cast<uint8>(ftcore::SlotState::Hostile);
	}

	if (!Route.World.IsEmpty())
	{
		GI.LastWorld = Route.World;
	}
	if (!Route.FromWorld.IsEmpty())
	{
		UE_LOG(LogForgottenThird, Display, TEXT("Story: overworld hop from %s to %s for %s."), *Carry.FromWorld, *Carry.World, *Carry.Scene);
	}
	if (Route.Screen == GameplayScreen::Field && !Route.MissingMap.IsEmpty())
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Story: %s isn't built (FTBuildExploreWorld -World=%s); the field step uses %s."), *Route.MissingMap,
			*Route.MissingWorld, *Route.Map);
	}
	if (Route.FallbackWhy)
	{
		// Once a run per system, and never counted: every fight stays playable on the rhythm battle.
		const uint8 Bit = static_cast<uint8>(ftcore::combatBit(Route.Wanted));
		if ((GI.CombatFallbackWarned & Bit) == 0)
		{
			GI.CombatFallbackWarned |= Bit;
			const FString Wanted = FT::ToFString(ftcore::combatKindName(Route.Wanted));
			if (ftcore::playableCombat(Route.Wanted, kPlayableCombat) != Route.Wanted)
			{
				UE_LOG(LogForgottenThird, Display, TEXT("Story: %s fights play the rhythm battle for now (%s)."), *Wanted, Route.FallbackWhy);
			}
			else
			{
				UE_LOG(LogForgottenThird, Warning, TEXT("Story: %s fights play the rhythm battle for now (%s)."), *Wanted, Route.FallbackWhy);
			}
		}
	}
	if (Route.Combat != CombatKind::Rhythm)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("Story: the fight at %s beat %d step %d (fight id %s) plays the %s system on %s%s%s%s."), *Carry.Scene, Carry.Beat,
			Carry.Step, Carry.FightId.IsEmpty() ? TEXT("none") : *Carry.FightId, *FT::ToFString(ftcore::combatKindName(Route.Combat)), *Route.Map, Route.Stage.IsEmpty() ? TEXT("") : TEXT(", stage "),
			*Route.Stage, Route.FightStages > 1 ? *FString::Printf(TEXT(" (fight stage %d of %d)"), Route.FightStage + 1, Route.FightStages) : TEXT(""));
	}
	if (Route.Screen == GameplayScreen::Cutscene && !Route.World.IsEmpty())
	{
		UE_LOG(LogForgottenThird, Log, TEXT("Story: the CG at %s beat %d step %d plays on %s, in district %d."), *Carry.Scene, Carry.Beat, Carry.Step,
			*Route.Map, Route.District);
	}
	// The step's start: a lost fight's retry, a give-up and a quit go back here (FTStep::EndStoryStep).
	if (UFTStoryStateSubsystem* StoryState = GI.GetSubsystem<UFTStoryStateSubsystem>())
	{
		StoryState->MarkStep();
	}
	return Route.bRefused ? FString() : Route.Map;
}

void FTStep::EndStoryStep(UFTGameInstance& GI, ftcore::StepEnd End)
{
	if (UFTStoryStateSubsystem* StoryState = GI.GetSubsystem<UFTStoryStateSubsystem>())
	{
		StoryState->EndStep(End);
	}
}

void FTStep::QuitToTitle(const UObject* WorldContext, const FString& FallbackMap, const TCHAR* Who)
{
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	UFTGameInstance* GI = World ? World->GetGameInstance<UFTGameInstance>() : nullptr;
	FString Map = FallbackMap;
	if (GI)
	{
		FFTStoryCarry& Carry = GI->StoryCarry;
		if (Carry.bValid)
		{
			if (!Carry.ReturnMap.IsEmpty())
			{
				Map = Carry.ReturnMap;
			}
			UE_LOG(LogForgottenThird, Display, TEXT("Story: %s left the step at %s beat %d step %d for the title; its story writes roll back."), Who,
				*Carry.Scene, Carry.Beat, Carry.Step + 1);
		}
		EndStoryStep(*GI, ftcore::StepEnd::Drop); // any open step mark, carried or not, rolls back
		GI->StoryCarry = FFTStoryCarry(); // nothing for the story map to resume: never a retry, never a result
		GI->ExploreCarry = FFTExploreCarry(); // a field fight left half way is over, so the next run starts clean
		GI->Chain.reset();
		GI->StepRetries = 0;
		GI->FightStage = 0;
	}
	OpenMap(WorldContext, Map, TEXT("Title"));
}

namespace
{
// A won story fight whose row plays in the arena pays the party that row's line-up, and a Lattice one the licence
// (ftcore/ArenaRewards.h). The row decides, not the stage that ended it: a world final's Beat stage after its arena
// stage pays the arena row. A Turns fight pays on its own map (AFTBattleDemoActor). FinishCarried comes here once a
// played step, after its last stage.
void PayArenaWin(UFTGameInstance& GI, const FFTStoryCarry& Carry)
{
	const ftcore::EncounterEntry* Row = Carry.FightId.IsEmpty() ? nullptr : GI.GetEncounters().findFight(FT::ToUtf8(Carry.FightId));
	if (!Row || Row->combat != ftcore::CombatKind::Arena)
	{
		return;
	}
	UFTStorySubsystem* Story = GI.GetSubsystem<UFTStorySubsystem>();
	if (!Story)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Story: the arena win %s pays nothing: no story."), *Carry.FightId);
		return;
	}
	const ftcore::Reward Reward = ftcore::arenaWinReward(GI.GetRoster(), *Row);
	UE_LOG(LogForgottenThird, Display, TEXT("Story: the arena fight %s at %s beat %d step %d was won; it pays %d xp and %d gold."), *Carry.FightId,
		*Carry.Scene, Carry.Beat, Carry.Step + 1, Reward.xp, Reward.gold);
	Story->AwardBattle(Reward);
	ftcore::LicenceFight Fight;
	if (ftcore::licenceFightFor(GI.GetEncounters(), GI.GetWorlds(), Row->fight, Fight))
	{
		Story->AwardLicence(Fight);
	}
}
} // namespace

FTStep::EFinish FTStep::FinishCarried(UFTGameInstance& GI, const StoryRunner& Runner, const FFTStoryCarry& Carry)
{
	ftcore::StoryChain& Chain = GI.Chain;
	if (!Carry.bDone)
	{
		EndStoryStep(GI, ftcore::StepEnd::Drop);
		UE_LOG(LogForgottenThird, Warning, TEXT("Story: back from the %s screen before it was done (step %d/%d at %s beat %d); the beat waits in the box."),
			*FT::ToFString(ftcore::gameplayScreenName(Carry.Screen)), Carry.Step + 1, Carry.StepCount, *Carry.Scene, Carry.Beat);
		++GI.Alpha.warnings;
		GI.FailedScene = Carry.Scene;
		GI.FailedBeat = Carry.Beat;
		GI.FightStage = 0;
		Chain.reset();
		return EFinish::Failed;
	}
	if (!OnCarriedBeat(GI, Runner, Carry))
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Story: the story moved since the hand-off at %s beat %d; not resuming."), *Carry.Scene, Carry.Beat);
		GI.Alpha.addScreen(Carry.Screen); // played to the end, as before; its result has nowhere to go
		++GI.Alpha.warnings;
		EndStoryStep(GI, ftcore::StepEnd::Keep); // the mark is spent; the writes stay where the story went
		GI.StepRetries = 0;
		GI.FightStage = 0;
		Chain.reset();
		return EFinish::Failed;
	}
	const FStepJudgement J = Judge(GI, Runner, Carry);
	// A won stage of a fight in stages: the same step opens on its next stage. The stage's writes are kept and its
	// win is the checkpoint, so a later stage's loss retries only that stage. The step is counted once, at its end.
	if (ftcore::fightStageAfter(J.bFight, Carry.bWon, static_cast<uint8>(FMath::Clamp(Carry.FightStage, 0, 255)),
			static_cast<uint8>(FMath::Clamp(Carry.FightStages, 1, 255))) == ftcore::FightStageNext::NextStage)
	{
		EndStoryStep(GI, ftcore::StepEnd::Keep);
		GI.StepRetries = 0;
		GI.FightStage = Carry.FightStage + 1;
		UE_LOG(LogForgottenThird, Display, TEXT("Story: the fight at %s beat %d step %d won fight stage %d of %d (%s); fight stage %d opens next from that checkpoint."),
			*Carry.Scene, Carry.Beat, Carry.Step + 1, Carry.FightStage + 1, Carry.FightStages, *FT::ToFString(ftcore::combatKindName(Carry.Combat)),
			GI.FightStage + 1);
		return EFinish::NextStage;
	}
	// A retry counts afresh from the step's start; a win or a loss branch keeps what the fight wrote.
	EndStoryStep(GI, ftcore::stepEndFor(J.Verdict));
	switch (J.Verdict)
	{
	case ftcore::StepVerdict::Retry:
		++GI.StepRetries;
		UE_LOG(LogForgottenThird, Display, TEXT("Story: the fight at %s beat %d step %d was lost; it opens again (retry %d)."), *Carry.Scene,
			Carry.Beat, Carry.Step + 1, GI.StepRetries);
		return EFinish::Retry;
	case ftcore::StepVerdict::GiveUp:
		UE_LOG(LogForgottenThird, Warning, TEXT("Story: the fight at %s beat %d step %d was lost %d times; the beat waits in the box."),
			*Carry.Scene, Carry.Beat, Carry.Step + 1, GI.StepRetries + 1);
		++GI.Alpha.warnings;
		GI.FailedScene = Carry.Scene;
		GI.FailedBeat = Carry.Beat;
		GI.StepRetries = 0;
		GI.FightStage = 0;
		Chain.reset();
		return EFinish::Failed;
	case ftcore::StepVerdict::LossBranch:
	case ftcore::StepVerdict::Advance:
		break;
	}
	// Played to the end and its result used: counted once.
	GI.StepRetries = 0;
	GI.FightStage = 0;
	GI.Alpha.addScreen(Carry.Screen);
	if (J.bFight)
	{
		GI.Alpha.addFight(Carry.WantedCombat, Carry.Combat);
	}
	if (J.Verdict == ftcore::StepVerdict::LossBranch)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("Story: the fight at %s beat %d step %d was lost; the beat takes its loss branch."), *Carry.Scene,
			Carry.Beat, Carry.Step + 1);
		Chain.reset();
		return EFinish::ResumeLost;
	}
	if (J.bFight && !Carry.bWon)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("Story: the fight at %s beat %d step %d was lost and cannot be; it counts as won."), *Carry.Scene,
			Carry.Beat, Carry.Step + 1);
	}
	else if (J.bFight)
	{
		PayArenaWin(GI, Carry);
	}
	const bool bLast = !(Chain.active() && Chain.finishStep(true) == ftcore::StoryChain::Next::Open);
	// Every fight of a "branch" beat was won (a loss would have ended it above).
	switch (ftcore::stepResumeFor(J.Verdict, bLast, J.Rule, J.bHasSets))
	{
	case ftcore::StepResume::Next: return EFinish::Next;
	case ftcore::StepResume::Won: return EFinish::ResumeWon;
	case ftcore::StepResume::Lost: return EFinish::ResumeLost;
	default: return EFinish::Resume;
	}
}

bool FTStep::ContinueHere(const UObject* WorldContext)
{
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	UFTGameInstance* GI = World ? World->GetGameInstance<UFTGameInstance>() : nullptr;
	UFTStepHostSubsystem* Hosts = World ? World->GetSubsystem<UFTStepHostSubsystem>() : nullptr;
	UFTStorySubsystem* Story = GI ? GI->GetSubsystem<UFTStorySubsystem>() : nullptr;
	if (!Hosts || !Story || !Story->IsLoaded() || !GI->StoryCarry.bValid || !GI->StoryCarry.bDone || !GI->Chain.active())
	{
		return false;
	}
	const StoryRunner& Runner = Story->GetRunner();
	if (!OnCarriedBeat(*GI, Runner, GI->StoryCarry))
	{
		return false; // the director on the story map reports it
	}
	if (Judge(*GI, Runner, GI->StoryCarry).Verdict != ftcore::StepVerdict::Advance)
	{
		return false; // a lost fight: the director on the story map retries it or takes the loss branch
	}
	{
		const FFTStoryCarry& C = GI->StoryCarry;
		if (ftcore::fightStageAfter(true, C.bWon, static_cast<uint8>(FMath::Clamp(C.FightStage, 0, 255)), static_cast<uint8>(FMath::Clamp(C.FightStages, 1, 255)))
			== ftcore::FightStageNext::NextStage)
		{
			return false; // a fight in stages goes on to its next stage: the director on the story map opens it
		}
	}
	// Peek at the next step on a copy: the chain moves on only if the step plays here.
	ftcore::StoryChain Peek = GI->Chain;
	if (Peek.finishStep(true) != ftcore::StoryChain::Next::Open)
	{
		return false; // the beat's last step: back to the story
	}
	const ftcore::StoryPosition Pos = Runner.position();
	const FStepLookup Look = LookupStep(Runner, Peek.plan(), Peek.step());
	const FStepRoute Route = RouteStep(*GI, Pos.scene, Pos.beat, Peek.step(), Peek.current(), Look.FightId, Look.Own);
	const EFTStepHost Host = HostFor(Route.Screen, Route.Combat);
	const FString Here = UGameplayStatics::GetCurrentLevelName(WorldContext, true);
	if (Host == EFTStepHost::None || !Hosts->Has(Host) || (Host != EFTStepHost::Cutscene && Route.Map != Here))
	{
		return false;
	}
	const FFTStoryCarry Done = GI->StoryCarry;
	if (FinishCarried(*GI, Runner, Done) != EFinish::Next)
	{
		// Can't happen after the checks above; leave the carry to the story map's director.
		GI->StoryCarry = Done;
		return false;
	}
	const FString Map = Prepare(*GI, Runner, Done.ReturnMap, Done.bAutoPlay);
	UE_LOG(LogForgottenThird, Log, TEXT("Story: step %u/%u %s at %s beat %u, in place on %s."), GI->Chain.step() + 1, GI->Chain.count(),
		*FT::ToFString(ftcore::gameplayScreenName(Route.Screen)), *Done.Scene, Runner.beatIndex(), *Here);
	Hosts->StartHere(Host, Host == EFTStepHost::Cutscene ? Map : Here);
	return true;
}

void UFTStepHostSubsystem::Register(EFTStepHost Kind, FFTStartStepHere Start)
{
	const int32 Index = static_cast<int32>(Kind);
	if (Kind == EFTStepHost::None || Index >= FTStep::kHostKinds)
	{
		return;
	}
	Hosts[Index] = MoveTemp(Start);
}

void UFTStepHostSubsystem::Unregister(EFTStepHost Kind, const UObject* Owner)
{
	const int32 Index = static_cast<int32>(Kind);
	if (Kind == EFTStepHost::None || Index >= FTStep::kHostKinds || !Owner)
	{
		return;
	}
	if (Hosts[Index].IsBoundToObject(Owner))
	{
		Hosts[Index].Unbind();
	}
}

bool UFTStepHostSubsystem::Has(EFTStepHost Kind) const
{
	const int32 Index = static_cast<int32>(Kind);
	return Kind != EFTStepHost::None && Index < FTStep::kHostKinds && Hosts[Index].IsBound();
}

bool UFTStepHostSubsystem::StartHere(EFTStepHost Kind, const FString& FallbackMap)
{
	UWorld* World = GetWorld();
	if (!World || !Has(Kind))
	{
		return false;
	}
	PendingKind = Kind;
	PendingMap = FallbackMap;
	World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &UFTStepHostSubsystem::StartPending));
	return true;
}

void UFTStepHostSubsystem::StartPending()
{
	const EFTStepHost Kind = PendingKind;
	PendingKind = EFTStepHost::None;
	if (Kind == EFTStepHost::None || Hosts[static_cast<int32>(Kind)].ExecuteIfBound())
	{
		return;
	}
	UE_LOG(LogForgottenThird, Warning, TEXT("Story: the %s host left before its step began; opening %s."), FTStep::HostName(Kind), *PendingMap);
	FTStep::OpenMap(this, PendingMap);
}
