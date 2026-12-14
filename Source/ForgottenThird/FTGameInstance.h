#pragma once

// Loads the story (UFTStorySubsystem::LoadStory) from StoryDir when the game instance starts. A
// missing or broken story is logged and the game runs on without one. Also loads the big worlds'
// table (Data/Field/worlds.json), which says which world map and district a scene's field steps use.

#include "CoreMinimal.h"
#include "Engine/GameInstance.h"

#include "ftcore/CombatKind.h"
#include "ftcore/Dialogue.h"
#include "ftcore/Encounter.h"
#include "ftcore/Explore.h"
#include "ftcore/Guard.h"
#include "ftcore/StoryChain.h"
#include "ftcore/WorldLayout.h"

#include "FTGameInstance.generated.h"

// What the exploration demo hands to its fight and gets back: set by AFTExploreDirector before it
// opens the battle map, read by AFTBattleDemoActor (where to return, whether it won) and by the
// director when the field opens again.
struct FFTExploreCarry
{
	bool bValid = false;
	FString ReturnMap;
	FVector Location = FVector::ZeroVector;
	FRotator Rotation = FRotator::ZeroRotator;
	ftcore::ExploreState State;
	// The fight: an encounter spot's id, or a field guard's id (the other is -1).
	int32 Encounter = -1;
	int32 Guard = -1;
	ftcore::GuardSave Guards; // which guards were defeated before this fight
	bool bWon = false;
	double Seconds = 0.0; // time already spent in the field, for the completion log
};

// What the story hands to a gameplay screen and gets back: filled by FTStep::Prepare (FTStepHost.h)
// for each step of a gameplay beat. The screen sets bDone (and bWon), then either the beat's next step
// starts in place on its map (FTStep::ContinueHere) or it opens ReturnMap, where the director opens
// the next step, or resumes the story after the last one if the runner is still on the same beat. A
// screen that gives up leaves bDone false.
struct FFTStoryCarry
{
	bool bValid = false;
	FString ReturnMap;
	FString Scene; // scene id and beat index of the gameplay beat
	int32 Beat = -1;
	FString Kind; // gameplay kind as written (CMB, ENG, PLAY); the beat's, not the step's
	ftcore::GameplayScreen Screen = ftcore::GameplayScreen::Box;
	// The combat system a battle step plays (its encounter's, when a screen for it is built; else
	// Turns, the rhythm battle) and the one its encounter names. Rhythm for every other step.
	ftcore::CombatKind Combat = ftcore::CombatKind::Rhythm;
	ftcore::CombatKind WantedCombat = ftcore::CombatKind::Rhythm;
	// The step of the beat's ftcore::GameplayPlan this screen plays (0-based) and the plan's step
	// count. The story resumes only after the last step; a single-screen beat is step 0 of 1.
	int32 Step = 0;
	int32 StepCount = 1;
	FString StepLabel; // the step's qualifiers ("duel", "loop, intercut"); empty when none
	// The step's token as notation ("CMB", "CHC"); the stub screen shows it.
	FString StepToken;
	// A field step in one of the big worlds (Data/Field/worlds.json): the world's id, the district
	// whose plaza holds the goal, and the style for the scene. Empty World: the Explore map.
	FString World;
	int32 District = -1;
	FString Style;
	// Set when the last field step was in another world: the step opens the overworld first, the
	// player walks from this world's gate to World's, and entering it opens World's map.
	FString FromWorld;
	// An arena fight on a stage (its encounter's `stage`): the arenas.json zone id, and the line-up's
	// enemy ids, comma-separated, as arena enemy kinds. Empty for every other step.
	FString Stage;
	FString Lineup;
	// A battle step's fight id (the beat's `fight` param); empty when the beat names none.
	FString FightId;
	// A fight in stages (its encounter's `then`): the stage this carry plays (0 the arena stage, 1 the Beat stage) and
	// how many the fight has (1 for every other step).
	int32 FightStage = 0;
	int32 FightStages = 1;
	// The boss script an arena fight plays (its encounter row's `boss`: Data/Battle/boss_script/<id>.json); empty: none.
	FString BossScript;
	// Where the party stands when the step opens (the scene's or the step's `start`, worlds.json), in the engine frame
	// (cm, ftcore::planStartToEngine): the step starts there, never at a district spawn and never after a walk.
	bool bHasStart = false;
	FVector StartAt = FVector::ZeroVector;
	float StartYaw = 0.f;
	// The ring its places row's room holds (m; 0: none): a fight there plays it, centred on StartAt, on StartAt's floor.
	float StartRing = 0.f;
	bool bAutoPlay = false; // the screen plays itself (a headless hand-off run)
	// The beat's `lose` param is "never" (a spar): a lost fight counts as won (ftcore::judgeStep). A
	// screen may keep the lead standing instead; either way the story never retries it.
	bool bCannotLose = false;
	// The beat's `lose` param is "branch" and it names a `sets` flag: a lost fight ends the beat with
	// resume(0), so a screen may hand a loss back instead of offering only a retry.
	bool bLossBranch = false;
	// The fight's third slot (ftcore::SlotState): the beat's `third` param (companion, vacant, hostile).
	// Companion when the beat names none; an arena fight begins its session with it (FightSessionDef::thirdSlot).
	uint8 ThirdSlot = 0;
	bool bDone = false;
	bool bWon = false; // a fight's result; a fight that comes back done but not won is lost
};

UCLASS(Config = Game)
class FORGOTTENTHIRD_API UFTGameInstance : public UGameInstance
{
	GENERATED_BODY()

public:
	// story.json and scenes/<id>.json. Relative paths are relative to the project folder.
	UPROPERTY(Config, EditDefaultsOnly, BlueprintReadOnly, Category = "Story")
	FString StoryDir = TEXT("Data/Story");

	// Open each big world on its grey map (worlds.json `grey`, ftcore::WorldSpec::mapFor) where it has one. Off by
	// default; a local Config/UserGame.ini turns it on.
	UPROPERTY(Config, EditDefaultsOnly, BlueprintReadOnly, Category = "Story")
	bool bGreyMaps = false;

	// Local grey map names, "<world id>=<map>" each (ftcore::setGreyMap), over worlds.json's `grey`: a map name that
	// stays out of the shared data (a git-ignored Config/UserGame.ini: +GreyMaps=<world id>=<map>).
	UPROPERTY(Config, EditDefaultsOnly, BlueprintReadOnly, Category = "Story")
	TArray<FString> GreyMaps;

	// StoryDir as a full path (a relative one is under the project folder).
	FString StoryRoot() const;

	virtual void Init() override;

	// -AlphaFast: the alpha run's gameplay screens apply time dilation to their autopilot.
	bool IsAlphaFast() const { return bAlphaFast; }

	// Loads StoryDir again (after editing the story files), the story state's registry with it.
	UFUNCTION(BlueprintCallable, Category = "Story")
	bool ReloadStory();

	// Data/Field/worlds.json, loaded at Init (empty when missing or refused, so every field step
	// plays on the Explore map).
	const ftcore::WorldTable& GetWorlds() const { return Worlds; }
	// Data/Battle/enemies.json and encounters.json, loaded at Init for routing: which system each
	// fight plays (ftcore::EncounterTable::combatFor). Empty when missing or refused, so every fight
	// is a Turns fight. The battle screens load their own copy for the line-ups.
	const ftcore::EncounterTable& GetEncounters() const { return Encounters; }
	const ftcore::EnemyRoster& GetRoster() const { return Roster; }

	FFTExploreCarry ExploreCarry;
	FFTStoryCarry StoryCarry;

	// The pause menu's Load: the save slot (0..3) the title loads the moment it shows, as its Continue does; -1 none.
	// It outlives the trip to the title's map, and the title clears it as it reads it.
	int32 PendingLoadSlot = -1;
	// -SaveSlotTest's stage and what it saw at the manual save (FTGameMode), kept across that same trip.
	// -ScreenKindsTest (row 2.14): the next of the four screens to open (0: none opened yet), and how many came back done.
	int32 ScreenKindsStage = 0;
	int32 ScreenKindsDone = 0;
	int32 ScreenKindsBack = 0; // the last stage that came back (its 90 s cap stands down)
	int32 SaveSlotTestStage = 0;
	FString SaveSlotTestBefore;

	// The lowered plan of the gameplay beat in progress and the step it is on; the director on the
	// story map reads it when a screen comes back.
	ftcore::StoryChain Chain;
	// Losses of the chain's current fight step that opened it again (FTStep::FinishCarried); 0 on a new step.
	int32 StepRetries = 0;
	// The stage the chain's current fight step is on (ftcore::fightStageAfter): a won stage moves it on and is kept
	// through a later stage's retries (the checkpoint); 0 on a new step, and whenever a step ends or is left.
	int32 FightStage = 0;
	// The tallies of an -AlphaAutoPlay run, kept across map changes.
	ftcore::AlphaCounters Alpha;
	// The beat a screen gave up on (alpha runs skip it instead of retrying it forever).
	FString FailedScene;
	int32 FailedBeat = -1;
	// The world of the last field step the story opened (empty before the first): a field step in
	// another world walks the overworld from this one.
	FString LastWorld;
	// The combat systems (ftcore::combatBit) whose fights already logged that they play the rhythm
	// battle instead, so it is said once a run.
	uint8 CombatFallbackWarned = 0;
	// The explore pawn's lead (a PartyLooks name) and party toggle as the player last set them, kept
	// across map changes (a fight and back). Empty and unset until then, so the pawn's config picks.
	FString ExploreLead;
	bool bExplorePartySet = false;
	bool bExplorePartyHidden = false;

	// The Third's display name as the story has it now: the party rows, the special prompt's CALL tail. A neutral variant
	// (0: party.name.c1, 1: party.name.c2 in ui.json), never a fixed word in code. It follows the subtitles: a story line
	// spoken under either name sets it (NoteSpeaker); -ThirdName=c1|c2 sets it at launch. Until then c1, the first the
	// story uses.
	int32 ThirdNameVariant = 0;
	// The name for Ctx's game (c1 with no game instance); the string lives until exit.
	static const FString& ThirdName(const UObject* Ctx);
	// A story line's speaker: under one of the Third's names, that name becomes the current one.
	static void NoteSpeaker(const UObject* Ctx, const FString& Speaker);

private:
	// -StoryDir=, -GreyMaps, -GreyMap=<world>=<map> over the config (ftcore::parseLaunchStory).
	void ApplyLaunchSwitches();
	void LoadWorlds();
	void LoadEncounters();

	bool bAlphaFast = false;
	ftcore::WorldTable Worlds;
	ftcore::EnemyRoster Roster;
	ftcore::EncounterTable Encounters;
};
