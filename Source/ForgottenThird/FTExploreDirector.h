#pragma once

// The exploration demo's rules on the map: holds the ftcore::Exploration built from
// ftcore/ExploreDemo.h, finds the spot the player's prompt points at, uses it on Interact, and
// starts the fight when the player walks into the ambush or a field guard (ftcore::GuardSet)
// catches them. The fight is the battle demo map: the
// director stores the field's state in UFTGameInstance, opens BattleDemo, and the battle demo opens
// this map again after a victory; the director then restores the state and clears the ambush.
//
// bAutoPlay (or -ExploreAutoPlay) walks the player to each objective in turn with Core's pilot
// target and uses it; the battle demo also autoplays under that flag. With -ExploreQuitOnComplete
// the game exits once every objective is done (a headless end-to-end run).
//
// On a big world's map (WorldId set by FTBuildExploreWorld -World=) the director lays the world out
// again from Data/Field/worlds.json (ftcore::WorldLayout) and has no demo spots or guards. A story
// field step puts the player at the spawn of the scene's district and its goal (goals.json, in the
// district's frame) in that district's plaza, with the scene's style. -WorldAutoPlay walks the roads
// from district to district until it has reached them all (logging each), then exits with
// -ExploreQuitOnComplete. A map built from the world's own plan (FTBuildMassingWorld -World=) places
// its districts itself (DistrictCentres, DistrictSpawns): the layout's districts move there, and the
// tour walks between their spawns on the navmesh. With -WorldQuitOnDone a stuck leg is given up and the
// tour goes on, ending in TOUR ENDED and exit code 1 instead of TOUR DONE.
//
// Such a map may carry tour stops (FTBuildMassingWorld -Tour=, TourStopIds and the rest): the tour walks them after
// the district legs, in the table's order. A reach stop is walked to on the navmesh (a wider path search, a cap of
// ftcore::tourLegCapSeconds); an edge stop is walked to the navmesh's nearest point to its target, then pushed
// straight at it, and what stopped the lead is judged (ftcore::judgeEdge); a push stop is pushed straight at its
// target, which must hold the lead off. -WorldTourKinds=<list> picks the kinds, -WorldTourStops=only skips the
// district legs, and -WorldTourStills=<dir> saves a still at the end of each stop marked for one (not under
// -NullRHI). On a map with a sea a leg whose lead's feet go under it is wet. A given-up leg, a bare hidden wall, an
// unjudged edge, a push that got through or a wet leg ends the tour in TOUR ENDED. A map without stops tours as
// before.
//
// On the overworld (bOverworld, FTBuildExploreWorld -World=overworld) the director lays out the
// overworld (ftcore::OverworldLayout). A story field step whose carry has FromWorld set is a hop: the
// player starts at that world's gate and walks to the next world's; Use there opens that world's map
// with the carry, where the field step plays. Without a story step it is a free walk: Use at an open
// world's gate enters it. -OverworldAutoPlay walks to every gate in turn (logging each), then exits
// with -WorldQuitOnDone.
//
// Off the overworld the director is this map's field step host (FTStepHost.h), and it spawns an
// AFTCutsceneDirector as its cutscene host. A done field step first asks FTStep::ContinueHere: when the
// beat goes on with a field step on this map, the lead walks on from where it stands to the new marker
// (StartStepHere); when it goes on with a CG step, the cutscene plays around the lead. Otherwise the
// story map opens as before. A big world's map opened for a CG step (the step host's lookahead) stays
// quiet: no marker, tour or demo; the lead starts at the scene's district spawn and the cutscene host
// begins there on the first tick. It also spawns an AFTArenaHost, the arena step's host: a story fight
// that plays the arena system is fought around the lead, after a field step in place or on a map opened
// for it (then the lead starts at the district spawn, as for a CG). -ArenaHere starts a standalone
// arena fight in the lead's district (no story step).

#include "CoreMinimal.h"
#include "AI/Navigation/NavQueryFilter.h"
#include "GameFramework/Actor.h"

#include "ftcore/Explore.h"
#include "ftcore/Guard.h"
#include "ftcore/LeadWet.h"
#include "ftcore/OptionalFight.h"
#include "ftcore/Overworld.h"
#include "ftcore/PartyRide.h"
#include "ftcore/PartyTrail.h"
#include "ftcore/SceneStart.h" // StartFloorCheck
#include "ftcore/FieldPatrols.h"
#include "ftcore/SetPieces.h"
#include "ftcore/WorldChecks.h"
#include "ftcore/WorldLayout.h"

#include "FTNavIslands.h"
#include "FTStepHost.h"
#include "FTWaterSubsystem.h"

#include "FTExploreDirector.generated.h"

class AFTArenaHost;
class AFTCutsceneDirector;
class AFTExploreCharacter;
class AFTExploreSpot;
class AFTFieldGuard;
class AFTPartyVan;
class AStaticMeshActor;
class AFTPartyFollower;
struct FFTStoryCarry;

// One follower over a field step (row 2.15's party lines, NoteStepWalk): its widest gap from the lead over the frames a
// player could see it with the party let go (not held, it not hidden), with that frame; its widest over every frame,
// with that frame and whether the party was held and it hidden then; and the frames skipped, by cause.
struct FFTStepFollowNote
{
	double ShownMaxCm = -1.0;
	float ShownAt = 0.f;
	FVector ShownLead = FVector::ZeroVector;
	FVector ShownFollower = FVector::ZeroVector;
	double RawMaxCm = -1.0;
	float RawAt = 0.f;
	FVector RawLead = FVector::ZeroVector;
	FVector RawFollower = FVector::ZeroVector;
	bool bRawHeld = false;
	bool bRawHidden = false;
	int32 Frames = 0;
	int32 SkippedHeld = 0;
	int32 SkippedHidden = 0;
};

UCLASS()
class FORGOTTENTHIRD_API AFTExploreDirector : public AActor
{
	GENERATED_BODY()

public:
	AFTExploreDirector();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Explore")
	bool bAutoPlay = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Explore")
	bool bQuitOnComplete = false;
	// The map the ambush opens.
	UPROPERTY(EditAnywhere, Category = "Explore")
	FName BattleMap = TEXT("BattleDemo");

	// Indexed by SpotId; filled by the map builder (and found by SpotId if empty).
	UPROPERTY(EditAnywhere, Category = "Explore")
	TArray<TObjectPtr<AFTExploreSpot>> Spots;
	// The big world this map is (an id in Data/Field/worlds.json); empty on the Explore map.
	UPROPERTY(EditAnywhere, Category = "Explore")
	FString WorldId;
	// This map is the overworld that joins the big worlds (Data/Field/worlds.json's "overworld").
	UPROPERTY(EditAnywhere, Category = "Explore")
	bool bOverworld = false;
	// Each district's floor (cm) on a big world's ground, by district index: filled by the map builder; empty on a
	// flat map, where everything stands at 0.
	UPROPERTY(EditAnywhere, Category = "Explore")
	TArray<float> DistrictFloors;
	// A map built from its world's own plan (FTBuildMassingWorld -World=) places its districts itself: each district's
	// plaza centre and spawn (cm; a spawn's Z is the floor the lead lands on there), by district index, filled by the
	// builder. Empty on a generated world's map. When set, BeginWorld moves the layout's districts there
	// (ftcore::WorldLayout::pinDistricts) and the tour walks between them on the navmesh, since the generated roads and
	// buildings aren't on such a map.
	UPROPERTY(EditAnywhere, Category = "Explore")
	TArray<FVector2D> DistrictCentres;
	UPROPERTY(EditAnywhere, Category = "Explore")
	TArray<FVector> DistrictSpawns;
	// The stops a -WorldAutoPlay tour walks after the districts, in order (FTBuildMassingWorld -Tour=, the tour table of
	// ftcore/WorldChecks.h), filled by the builder; empty on any other map, which tours as before. One entry each per
	// stop: its id; its kind (ftcore::TourStopKind: reach, edge or push); its target (cm; Z is the floor to stand on for a
	// reach stop, the ground at the edge point for an edge stop); whether it has a start, and the start (cm, Z its floor),
	// where the lead is set down before the leg; its edge's letter ('W', 'S', 'N' or 'E', 0 off an edge stop); and
	// whether its leg ends in a still (-WorldTourStills=).
	UPROPERTY(EditAnywhere, Category = "Explore|Tour")
	TArray<FString> TourStopIds;
	UPROPERTY(EditAnywhere, Category = "Explore|Tour")
	TArray<uint8> TourStopKinds;
	UPROPERTY(EditAnywhere, Category = "Explore|Tour")
	TArray<FVector> TourStopTargets;
	UPROPERTY(EditAnywhere, Category = "Explore|Tour")
	TArray<bool> TourStopHasStart;
	UPROPERTY(EditAnywhere, Category = "Explore|Tour")
	TArray<FVector> TourStopStarts;
	UPROPERTY(EditAnywhere, Category = "Explore|Tour")
	TArray<uint8> TourStopEdges;
	UPROPERTY(EditAnywhere, Category = "Explore|Tour")
	TArray<bool> TourStopStills;
	// The sea's level (cm) on a map with a sea (FTBuildMassingWorld -Sea=): a tour leg whose lead's feet go under it is
	// wet. Filled by the builder.
	UPROPERTY(EditAnywhere, Category = "Explore|Tour")
	bool bHasSeaLevel = false;
	UPROPERTY(EditAnywhere, Category = "Explore|Tour")
	float SeaLevel = 0.f;
	// The map's water (FTWaterSubsystem.h): its canals (the road net's canal rows) and its sea, in the engine's frame,
	// metres. Filled by the builder.
	UPROPERTY()
	TArray<FFTWaterBodyRow> WaterBodies;
	// The ways out of the canals' water (ladders and steps on their walls), in the engine's frame. Filled by the builder.
	UPROPERTY()
	TArray<FFTWaterExitRow> WaterExits;
	// The plan's square (m, FTBuildMassingWorld -Side=), for the tour's lines in the plan frame; 0 when not known, and
	// the lines give engine metres.
	UPROPERTY(EditAnywhere, Category = "Explore|Tour")
	float PlanSide = 0.f;
	// A switch's point (-WorldStartAt, -StillCam) in the engine frame, cm: x and y plan metres when PlanSide is known
	// (engine metres otherwise), z metres.
	FVector PlanToWorldCm(double X, double Y, double ZM) const;
	// The HUD minimap's model (ftcore::saveMiniMap), baked by FTBuildMiniMap; empty: no minimap on this level.
	UPROPERTY()
	TArray<uint8> MiniMapBlob;

	virtual void Tick(float DeltaSeconds) override;

	// Use the spot the prompt points at, if any.
	void Interact();

	// From the pawn (AFTExploreCharacter): it switched to another lead, so the followers are spawned
	// again in a line behind it; or it hid or showed them (hidden ones keep walking the trail). Each member keeps its own
	// soak: the old lead's is stored, the new lead takes its own back (ftcore::leadwet::PartyWet).
	void OnLeadChanged(const FString& Lead, int32 OldLead, int32 NewLead);
	// The followers spawned again now, about the lead where it is (AFTExploreCharacter::StartInWater); nothing if they
	// are not spawned yet (the first tick spawns them). A held party stays held.
	void RespawnFollowers(AFTExploreCharacter& Player);
	// The lead got into a vehicle: the ride is counted from here. Out of it: the ride's line, and the followers set down
	// at their slots beside the lead as at a scene start (ftcore::PartyRide).
	void OnLeadBoarded();
	void OnLeadLeftRide(AFTExploreCharacter& Player);
	void SetPartyHidden(bool bHide);
	// For a scene played in place: held, the followers stand where they are and nothing here moves them, so the
	// scene can (AFTPartyFollower::Place walks one to a mark); none hides for being in the camera's way, only while
	// the party is hidden. Followers not spawned yet still spawn behind the lead, then stand. Let go, the trail starts
	// over behind the lead as it stands, and each follower takes it up from where it stands, walking back to its
	// place without a jump (ftcore::PartySlot::resetAt).
	void SetPartyHeld(bool bHold);
	bool IsPartyHeld() const { return bPartyHeld; }
	// The arena host's word that the field patrol's fight (AFTArenaHost::StartFieldFight) is over: won, the guard is gone
	// and the way is open; lost, it goes back to its route. Refused (no fight could be built): the way opens, with an error.
	void FieldFightEnded(bool bWon, bool bRefused);
	// The arena host's word that the optional fight (AFTArenaHost::StartOptionalFight) is over: won, lost, or refused (no
	// fight could be built), and whether its boss script played (ftcore::optionalFightEnd: a win without it is no boss
	// beaten). The run goes on to the map's next arena, or fights a lost one again.
	void OptionalFightEnded(bool bWon, bool bRefused, bool bBossScripted);
	const TArray<TObjectPtr<AFTPartyFollower>>& GetFollowers() const { return Followers; }
	// Each follower's place in the party (its PartyLooks index), beside GetFollowers.
	const ftcore::leadwet::FollowerRoster& GetFollowerRoster() const { return Roster; }
	// This map's in-place cutscene host (null before BeginPlay, or when it could not spawn).
	const AFTCutsceneDirector* GetCutsceneDirector() const;
	// The big world's layout (null off a big world: on the Explore map and the overworld), and a district's spawn:
	// the spot (cm on the ground plane; the caller picks the height) and yaw (degrees). False for no such district.
	const ftcore::WorldLayout* GetWorldLayout() const { return Layout.Get(); }
	// The floor (cm) the scene-start set-down measured under this start (engine cm), when it measured one there.
	bool MeasuredStartFloor(const FVector& StartCm, double& OutFloorCm) const;
	bool GetDistrictSpawn(int32 District, FVector2D& Spot, float& Yaw) const;

	// ---- for the HUD (no allocation) ----
	const ftcore::Exploration& GetExploration() const { return Exploration; }
	int32 GetFocus() const { return Focus; }
	// Where the focused spot stands (its actor location, cm), for a prompt drawn at it; false with no focus.
	bool GetFocusLocation(FVector& Out) const;
	// The prompt for the focused spot ("E  Pick up"), or empty.
	const FString& GetPrompt() const;
	const FString& GetObjectiveText(int32 Objective) const;
	const FString& GetNotice() const { return Notice; }
	// A notice from outside the director (the door wrapper, FTMapLinkSubsystem): a closed door, the stop list.
	void ShowNotice(const FString& Text) { SetNotice(Text); }
	double GetNoticeAge() const;
	const FString& GetBanner() const { return Banner; }
	double GetBannerAge() const;
	bool IsComplete() const { return bComplete; }
	// Opened by the story for a field step: the demo spots are hidden and one goal marker is shown;
	// reaching it and pressing Use ends the step (after kFieldFallbackSeconds Use works anywhere).
	bool IsStoryWalk() const { return bStoryWalk; }
	// "Reach the marker  ENG  <step label>": notation only. Empty outside a story field step.
	const FString& GetFieldObjective() const { return FieldObjective; }
	// On a big world's map: its layout is in play. GetWorldLine is "solhaven  district 3 of 16".
	bool IsWorldMode() const { return Layout.IsValid(); }
	const FString& GetWorldLine() const { return WorldLine; }
	// On the overworld: its layout is in play, and GetWorldLine is "to lattice" or "lattice  E  Enter".
	bool IsOverworld() const { return Overworld.IsValid(); }
	// An in-place fight begins (AFTArenaHost) while a scene start's feet check is still owed: the check is closed with a
	// Display line (the set-down went straight into a fight; the feet are not measured). Its set-down line came first.
	void EndStartCheckForFight();

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	// A scene start's set-down: the lead's movement has ticked once since (ACharacter::OnCharacterMovementUpdated).
	UFUNCTION()
	void OnStartSetDownMoved(float DeltaSeconds, FVector OldLocation, FVector OldVelocity);

	void CacheText();
	void UpdateObjectiveText(int32 Objective);
	void FindSpots();
	AFTExploreSpot* GetSpot(int32 Id) const;
	AFTExploreCharacter* GetPlayerCharacter() const;
	void RestoreFromCarry();
	void StartEncounter(int32 Id);
	void StartGuardFight(int32 Id);
	void OpenBattle();
	void TickAutoPlay(AFTExploreCharacter& Player, float DeltaSeconds);
	// While FaceTarget is set: turns the standing lead on the spot to face it and uses it once it is
	// in the focus cone; gives up when the lead moves off or out of reach. True while it holds the tick.
	bool TickFace(AFTExploreCharacter& Player, ftcore::Vec2 Pos, float DeltaSeconds);
	void TickStoryWalk(AFTExploreCharacter& Player, float DeltaSeconds);
	// Each field step's walk for the step-done line (row 2.15): the lead's walked distance and follower 0's widest gap;
	// -LeadSwitchTest switches the lead once and back (NoteStepWalk).
	void NoteStepWalk(AFTExploreCharacter& Player);
	double StepLeadWalkedCm = 0.0;
	double StepFollowMaxCm = 0.0;
	int32 StepFollowFrames = 0;
	static constexpr int32 kStepFollowNotes = 4; // the party's followers noted, at most
	FFTStepFollowNote StepFollowNotes[kStepFollowNotes];
	FVector StepLeadLast = FVector::ZeroVector;
	bool bStepLeadSeen = false;
	bool bStepSwitchPressed = false; // -LeadSwitchTest pressed on this step
	float StepSwitchAt = 0.f;
	// Row 2.13: the field goal is the scene's next place (BeginStoryWalk); the near marker it falls back to when the
	// unattended walk gives up on it (TickStoryWalk).
	bool bGoalAtNextPlace = false;
	// The next place's floor (cm, engine frame) while the goal is there: the pilot's path ends at its height, not the lead's.
	TOptional<double> FieldGoalFloor;
	ftcore::Vec2 FieldGoalNear{0.f, 0.f};
	bool bGoalFellBack = false; // the goal fell back from the next place to the near marker in this step
	// Walks the pawn toward Goal (metres) and runs the stuck detection for TargetId; straight at it
	// without the navmesh when !bUseNav. GoalFloor (cm), when set, is the floor at Goal for the navmesh query;
	// otherwise that of the district Goal stands in. With bPathProgress (a pinned world tour, which caps its legs),
	// getting closer along a full navmesh path counts as progress too.
	void PilotWalk(AFTExploreCharacter& Player, ftcore::Vec2 Pos, ftcore::Vec2 Goal, int32 TargetId, float DeltaSeconds,
		bool bUseNav = true, TOptional<double> GoalFloor = {}, bool bPathProgress = false);
	// The path length (m) left from Pos along the pilot's full navmesh path to TargetId, or -1 when it has none.
	float PilotPathLeftFrom(ftcore::Vec2 Pos, int32 TargetId) const;
	// The STUCK line, with why it fired and the pilot's path.
	void LogPilotStuck(float Dist, int32 TargetId, const FString& Why) const;
	// The navmesh point to steer at on the way to Goal, or null to walk straight at it.
	const ftcore::Vec2* PilotWaypoint(const AFTExploreCharacter& Player, ftcore::Vec2 Pos, ftcore::Vec2 Goal, int32 TargetId,
		TOptional<double> GoalFloor);
	void SpawnFieldGoal();
	void SetNotice(const FString& Text);
	void SetBanner(const FString& Text);
	void CheckComplete();
	void BeginStoryWalk();
	// The story step's set piece (Data/Field/set_pieces.json, row 2.6): looked up when the field step begins, laid out
	// on the first tick from where the lead stands (the course along its facing; the water body; the vehicle, with the
	// lead put in its driver's seat), then played each tick in place of the marker walk until its goal is reached.
	void FindSetPiece(const FFTStoryCarry& Carry);
	void LayOutSetPiece(AFTExploreCharacter& Player);
	void TickSetPiece(AFTExploreCharacter& Player, float DeltaSeconds);
	// Whether the story has reached the row's level scene (the water's level toggle).
	bool SetPieceLevelReached() const;
	// The piece's water (its body in the water subsystem and a flat plane for its surface), laid and taken away.
	void LaySetPieceWater();
	void ClearSetPieceWater();
	// The goal reached and the lead on foot again: the water and the vehicle go, and the story goes on.
	void EndSetPiece();
	// The step's field patrol (Data/Field/patrols.json, row 2.8): looked up when the field step begins, laid across the
	// lead's way on the first tick, then ticked ahead of the marker walk; until it is beaten the step's goal does not
	// count. Contact opens an arena fight in place with the row's line-up (AFTArenaHost::StartFieldFight). TickPatrol is
	// true while the patrol holds the walk (being laid, or fighting).
	void FindPatrol(const FFTStoryCarry& Carry);
	void LayOutPatrol(AFTExploreCharacter& Player);
	bool TickPatrol(AFTExploreCharacter& Player, float DeltaSeconds);
	// A big world's district for the carried step (district 0, with a warning, when the scene isn't
	// placed here), its spawn for the first tick and the scene's style. What: "field step", "CG step".
	void PlaceInDistrict(const FFTStoryCarry& Carry, const TCHAR* What);
	// Moves the lead to the district's spawn on the next tick, set down on the spawn's floor when the map has one. False
	// for no such district.
	bool QueueDistrictSpawn(int32 District);
	void BeginWorld();
	void TickWorld(AFTExploreCharacter& Player, float DeltaSeconds);
	// The tour's stops. BeginTourStops reads the switches and picks the stops the tour walks (TourStopOrder);
	// TickTourStop plays a stop leg's phases (set down, settle, walk, push, still) and EndStopLeg ends it; NextTourLeg
	// moves the tour on and EndWorldTour gives its end lines. Game is the tour's game time (s).
	void BeginTourStops();
	void TickTourStop(AFTExploreCharacter& Player, ftcore::Vec2 Pos, double Game, float DeltaSeconds);
	void BeginStopPush(ftcore::Vec2 Pos, ftcore::Vec2 Target, double Feet, double Game);
	void JudgeEdgeStop(const AFTExploreCharacter& Player, int32 Stop);
	void EndStopLeg(int32 Stop, double Game);
	void NextTourLeg(double Game);
	void EndWorldTour(double Game);
	// The given-up leg's located line: where the lead stopped and what the pilot's last navmesh query answered.
	void LogLegStopped(const AFTExploreCharacter& Player, ftcore::Vec2 Pos) const;
	void CountTourMiss();
	// Sets the lead down at At (cm, Z its floor) facing Yaw (degrees) on the next tick, as QueueDistrictSpawn does.
	void QueueStopSetDown(const FVector& At, float Yaw);
	// The next leg is a stop that sets the lead down at its own start.
	bool NextLegSetsDown() const;
	int32 TourLegNumber() const { return TourLeg - TourFirstLeg + 1; }
	// A ground point (engine metres) in the plan frame when the plan's square is known (TourFrame names the frame).
	void TourPlanXY(ftcore::Vec2 Engine, float& X, float& Y) const;
	const TCHAR* TourFrame() const;
	// Gathers TourIslands for the edge walks' aims, once per tour; true when this call gathered them (a scan of the whole
	// navmesh, so the caller waits a tick and the hitch's long frame lands on the settle).
	bool GatherTourIslands();
	void UpdateWorldLine(ftcore::Vec2 Pos);
	void BeginOverworld();
	void TickOverworld(AFTExploreCharacter& Player, float DeltaSeconds);
	void UpdateOverworldLine(ftcore::Vec2 Pos);
	FString WorldName(int32 World) const;
	// Opens a world's map from its gate: with the story's carry on a hop, as a free walk otherwise.
	void EnterWorld(int32 World);
	void ReturnToStory();
	void OpenStoryMap();
	// The step host's start for the beat's next field step on this map: a new marker, walked to from
	// where the lead stands.
	void StartStepHere();
	// Log only: at a field step's end (done, or its goal fallen back) the lead's feet against the goal's own floor (cm, engine
	// frame, when it has one) and what ftcore::demo::fieldGoalInReachOnFloor would say; the done test stays flat in this build.
	void NoteGoalFloor(const AFTExploreCharacter& Lead, const TCHAR* How, const TOptional<double>& GoalFloorCm) const;
	double Now() const;

	ftcore::Exploration Exploration;
	int32 Focus = -1;
	int32 FaceTarget = -1; // a spot in reach the lead is turning on the spot to face, to use it once faced
	float FaceTime = 0.f;
	int32 PendingEncounter = -1;
	int32 PendingGuard = -1;
	bool bRestorePending = false;
	bool bComplete = false;
	bool bBattleOpening = false;
	bool bStoryWalk = false;
	bool bStoryReturning = false;
	double StoryWalkStart = 0.0;
	// Story field step: the goal marker (metres), its actor, whether the pawn can use it, game
	// seconds spent, and the HUD line.
	ftcore::Vec2 FieldGoal;
	// Optional waypoint the autopilot passes before the marker (Data/Field/goals.json).
	ftcore::Vec2 FieldVia;
	bool bFieldHasVia = false;
	bool bFieldViaDone = false;
	UPROPERTY(Transient)
	TObjectPtr<AFTExploreSpot> GoalSpot;
	// Plays the beat's CG steps on this map, around the lead (off the overworld).
	UPROPERTY(Transient)
	TObjectPtr<AFTCutsceneDirector> CutsceneDirector;
	// Plays the beat's arena fights on this map, around the lead (off the overworld).
	UPROPERTY(Transient)
	TObjectPtr<AFTArenaHost> ArenaHost;
	// The map was opened for a CG step or an arena fight: nothing here runs until a field step starts in
	// place. PendingHost: the host that starts once the lead stands at the spawn (-ArenaHere: the arena's,
	// without a step).
	bool bStepCarry = false;
	EFTStepHost PendingHost = EFTStepHost::None;

	// -OptionalFights (an unattended check of row 3.3, with no story step; -Links=<folder> holds optional_arenas.csv,
	// ftcore/OptionalFight.h): this map's optional fights in the table's order, one after another, each with the lead set
	// on its arena's floor. A lost fight is fought again, up to kOptionalTries times. With -ArenaAutoPlay the run quits
	// when the last one ends: status 0 when every boss on the map is beaten (ftcore::optionalRunStatus), else 1.
	bool LoadOptionalRun();
	void TickOptionalRun(AFTExploreCharacter& Player, float DeltaSeconds);
	// The fight under way's clock, against kOptionalFightCap; needs no explore character (the fighter holds the controller).
	void TickOptionalClock(float DeltaSeconds);
	void EndOptionalRun();
	bool bOptionalRun = false;
	bool bOptionalLoaded = false;
	bool bOptionalFighting = false;
	bool bOptionalPlaced = false;
	// Times the lead was set on the current arena's floor and found off it (a world map's ground still loading).
	int32 OptionalPlacings = 0;
	ftcore::OptionalFightTable OptionalFights;
	std::vector<ftcore::OptionalArena> OptionalArenas;
	std::vector<size_t> OptionalOrder; // this map's, indices into OptionalArenas
	int32 OptionalNext = 0;            // into OptionalOrder
	int32 OptionalTry = 0;             // the attempts at the fight under way, from 1
	int32 OptionalWon = 0;
	int32 OptionalFailed = 0;
	// The two optional tables (fights, and this links folder's arenas), for the run and for play. bForRun: a missing
	// arenas table is a fault; in play it only means no optional fight starts here.
	bool LoadOptionalTables(bool bForRun);

	// Optional fights in play (ftcore/OptionalFight.h, In play): in a field step, each unbeaten fight of this map shows a mark
	// outside its arena's ring; Interact there (after the doors) begins it. Walking into a ring starts nothing. Won, it goes
	// on the story save's beaten list and its mark goes; lost, the lead is set back at the mark. Off while the story's
	// autopilot drives the lead, unless -OptionalInPlay.
	void TickOptionalInPlay(AFTExploreCharacter& Player);
	int32 TryOptionalInteract(const AFTExploreCharacter& Player); // the arena begun, else -1
	void MarkOptionalBeaten(const ftcore::OptionalArena& A);
	void BeginOptionalAt(size_t Arena, const FVector& At, double Feet, const TCHAR* How);
	void ShowOptionalMarks();
	void SetBackFromOptional(AFTExploreCharacter& Player);
	bool bOptionalInPlayLoaded = false;
	bool bOptionalInPlayOn = false;
	bool bOptionalInPlayFighting = false;
	bool bOptionalSetBackDue = false;
	bool bOptionalHint = false;
	int32 OptionalInPlayArena = -1;             // into OptionalArenas
	std::vector<size_t> OptionalHere;           // this map's arenas, indices into OptionalArenas
	std::string OptionalBeatenHere;             // the story save's beaten list, as loaded and as fights are won
	TArray<TWeakObjectPtr<AStaticMeshActor>> OptionalMarks;
	// -OptionalFights -OptionalInPlay: each fight of the run met as a player meets it (TickOptionalMarkRun): a walk into its
	// ring (nothing begins), Interact at its mark (it begins), and after the win Interact there again (nothing begins).
	void TickOptionalMarkRun(AFTExploreCharacter& Player, float DeltaSeconds, const ftcore::OptionalArena& A, const ftcore::EngineStart& E);
	bool bOptionalMarkRun = false;
	int32 OptionalMarkPhase = 0;                // 0 walk in, 1 press at the mark, 2 press after the win
	float OptionalWalkClock = 0.f;
	float OptionalWait = 0.f;          // seconds before the next placing or start
	float OptionalClock = 0.f;         // seconds of the fight under way

	// The party following the lead on a field step, a big world and the overworld, and on the demo
	// walk when the pawn has a party in config: the pawn's PartyLooks after the lead it wears, else
	// ftcore::kPartyNames after the first.
	void TickFollowers(AFTExploreCharacter& Player, float DeltaSeconds);
	void SpawnFollowers(AFTExploreCharacter& Player);
	void PlaceFollowers(AFTExploreCharacter& Player, float DeltaSeconds);
	void ClearFollowers();
	// Stores a member's soak (PartyWetness) at game time Now; warns when the member is past those kept.
	void StoreSoak(int32 Member, const ftcore::WaterWetness& Soak, double Now);
	UPROPERTY(Transient)
	TArray<TObjectPtr<AFTPartyFollower>> Followers;
	ftcore::leadwet::FollowerRoster Roster; // each follower's walk place (ft.PartyWet's slot) and party member, beside Followers
	ftcore::leadwet::PartyWet PartyWetness; // every member's soak, stored when the followers are cleared
	ftcore::PartyTrail Trail;
	ftcore::RideWatch Ride;
	TArray<ftcore::PartySlot> Slots; // each follower's place: behind, to one side, a beat late
	uint32 LeadTurns = 0;       // the lead's turns begun, last seen
	TArray<uint32> TurnCursors; // each follower's place in the trail's turns
	TArray<uint32> JumpCursors; // and in its jumps
	bool bLeadInAir = false;
	// The lead's last turn on the spot: the way it turned to, and how long ago (each follower turns that
	// way a beat after the one before it).
	float LeadFacedYaw = 0.f;
	float LeadFacedAgo = -1.f;
	bool bFollowersSpawned = false;
	bool bPartyHeld = false; // SetPartyHeld
	bool bWatchFollower = false; // -LocoWatchFollower: the camera is behind the first follower, so it stays in view
	// -LocoLog: once a second, the nearest the first follower came to the lead (cm), so overlap shows as a number.
	bool bLogGap = false;
	float GapLogTimer = 0.f;
	float NearestGap = TNumericLimits<float>::Max();

	// The field guards (demo only; a story field step has none). Returns the guard that caught the
	// player this frame, or -1.
	void SpawnGuards(AFTExploreCharacter& Player);
	int32 TickGuards(AFTExploreCharacter& Player, float DeltaSeconds);
	ftcore::GuardSet Guards;
	UPROPERTY(Transient)
	TArray<TObjectPtr<AFTFieldGuard>> GuardActors;
	bool bGuardsSpawned = false;
	bool bFieldReached = false;
	float FieldElapsed = 0.f;
	FString FieldObjective;
	// The set piece (FindSetPiece): its row, the course laid on the first tick, the play, the vehicle.
	bool bPiece = false;
	bool bPieceLaid = false;
	ftcore::SetPieceRow PieceRow;
	ftcore::SetPieceCourse PieceCourse;
	ftcore::SetPieceRun PieceRun;
	float PieceBoardWait = 0.f;
	float PieceLogAge = 0.f;
	bool bPieceWater = false;
	bool bPieceWaterTried = false;
	bool bPieceEnding = false;
	bool bPieceGaveUp = false;
	float PieceEndWait = 0.f;
	UPROPERTY(Transient)
	TObjectPtr<AStaticMeshActor> PiecePlane;
	bool bPieceBoardLogged = false;
	UPROPERTY(Transient)
	TObjectPtr<AFTPartyVan> PieceVan;
	// The field patrol (FindPatrol): its row, its one guard (a set of its own, apart from the demo's guards) and figure,
	// and the fights it has opened.
	bool bPatrol = false;
	bool bPatrolLaid = false;
	bool bPatrolBeaten = false;
	bool bPatrolFighting = false;
	ftcore::FieldPatrolRow PatrolRow;
	ftcore::GuardSet Patrol;
	UPROPERTY(Transient)
	TObjectPtr<AFTFieldGuard> PatrolActor;
	int32 PatrolFights = 0;
	int32 PatrolLosses = 0;
	float PatrolLogAge = 0.f;
	// Seconds since the patrol was laid or last fought; an unattended run gives up at kPatrolGiveUp.
	float PatrolChase = 0.f;
	static constexpr float kPatrolGiveUp = 90.f;

	// The big world (null on the Explore map), the district of the story step, the spawn the player is
	// moved to on the first tick, and the -WorldAutoPlay tour (district indices over the roads).
	TUniquePtr<ftcore::WorldLayout> Layout;
	int32 WorldDistrict = -1;
	bool bWorldSpawnPending = false;
	FVector WorldSpawn = FVector::ZeroVector;
	FRotator WorldSpawnRotation = FRotator::ZeroRotator;
	bool bWorldSpawnOnFloor = false; // WorldSpawn.Z is the district's floor, so the lead is set down on it
	bool bWorldSpawnFromStart = false; // WorldSpawn is a scene's start: set down on the floor a trace finds under it
	bool bInPlaceSetDown = false;      // that set-down is an in-place field step's (StartStepHere): the party comes with the lead
	FString WorldSpawnScene;           // that scene, for the set-down's lines
	// The set-down's check: the lead bound to OnCharacterMovementUpdated until its movement has ticked once, then the director's
	// next tick prints its movement mode and its feet against the floor found; a fault if no movement tick comes in 2 s.
	TWeakObjectPtr<AFTExploreCharacter> StartFloorLead;
	// A scene start with no floor in reach found in the water: set down at its surface (cm), this set-down only.
	bool bStartInWater = false;
	double StartSurfaceCm = 0.0;
	// The check's wait (movement updates since the set-down, the no-movement fault's time); while it waits the lead
	// takes no movement input (AFTExploreCharacter::SetStartCheckHold).
	ftcore::StartFloorCheck StartFloorWait;
	double StartFloorCm = 0.0;
	bool bStartFloorFound = false;        // the last scene-start set-down found a floor (StartFloorCm) ...
	FVector2D StartFloorAt = FVector2D::ZeroVector; // ... under this start (cm)
	bool bDistrictsPinned = false;   // the layout's districts stand at DistrictCentres / DistrictSpawns
	double FloorLogAt = -1.0;        // game time to log where the lead's feet stand against the floor; -1 when done
	bool bWorldTour = false;
	bool bWorldTourDone = false;
	uint8 Tour[2 * ftcore::WorldLayout::kMaxDistricts] = {};
	int32 TourCount = 0;
	int32 TourLeg = 0;
	bool bTourQuitOnDone = false;                                 // -WorldQuitOnDone (or -ExploreQuitOnComplete), read when the tour starts
	int32 TourMisses = 0;                                         // legs given up stuck (quitting runs only)
	TArray<int32> TourMissLegs;                                   // their leg numbers, from 1 (reserved when the tour starts)
	double TourStart = 0.0;
	double TourGameStart = 0.0;
	double TourTraceAt = 0.0; // tour game time of the next per-second trace line
	int32 TourLegFor = -1;     // the leg TourLegStartAt is for
	double TourLegStartAt = 0.0; // tour game time the leg started, for kTourLegCapSeconds
	bool bTourLegCapped = false; // the cap fired on this leg (logged once)
	// The tour's legs: [0, TourCount) walk the districts (Tour), [TourCount, TourEndLeg) the stops picked, by index into
	// TourStopIds (TourStopOrder). The tour starts at TourFirstLeg (TourCount with -WorldTourStops=only) and numbers its
	// legs from there, out of TourLegTotal.
	TArray<int32> TourStopOrder;
	int32 TourFirstLeg = 0;
	int32 TourEndLeg = 0;
	int32 TourLegTotal = 0;
	int32 TourStopsPicked[ftcore::kTourStopKinds] = {};
	int32 TourStillsPicked = 0;
	// The stop leg in play: its phase (the .cpp's ETourStopPhase) and when it began (tour game time); the point the walk
	// aims at (engine metres; for an edge stop the navmesh's nearest to its target on the lead's own island) and its
	// floor (cm); the walk's cap (s), its straight line at the start (m) and whether a full path has re-set the cap
	// (ftcore::tourLegBudget); an edge leg whose walk gave up short, or found no navmesh near the target; the push's
	// direction (held once the lead is at the target), its closest approach to the target (m) and the feet's start and
	// lowest (cm); a stop whose given-up leg sets the lead down on its target for the next leg (-1 for none), and the
	// yaw it faces there.
	uint8 TourStopPhase = 0;
	double TourPhaseAt = 0.0;
	ftcore::Vec2 TourStopAim;
	double TourStopAimFloor = 0.0;
	double TourStopCap = 0.0;
	double TourStopStraight = 0.0;
	bool bTourStopFullPath = false;
	bool bTourStopWalkShort = false;
	bool bTourStopNoNav = false;
	FVector2D TourPushDir = FVector2D(1.0, 0.0);
	bool bTourPushLocked = false;
	float TourPushClosest = 0.f;
	double TourPushStartFeet = 0.0;
	double TourPushLowFeet = 0.0;
	int32 TourSetDownStop = -1;
	float TourSetDownYaw = 0.f;
	// The navmesh's islands (FTGatherNavIslands, corners in engine metres, the polys under the sea left out), gathered
	// once per tour at its first edge stop, for the edge walk's aim; null before that or when the map has no Recast
	// navmesh (tried once).
	TUniquePtr<FFTNavIslands> TourIslands;
	bool bTourIslandsTried = false;
	// The stops' counts: run by kind, reach stops reached, edge legs that met a cause, push legs held and got through;
	// each edge's tally (W, S, N, E), its bare hidden walls and unjudged legs; the wet legs and the last leg found wet.
	int32 TourStopsRun[ftcore::kTourStopKinds] = {};
	int32 TourStopsReached = 0;
	int32 TourEdgesMet = 0;
	int32 TourBareWalls = 0;
	int32 TourUnjudged = 0;
	int32 TourPushHeld = 0;
	int32 TourGotThrough = 0;
	ftcore::EdgeTally TourEdges[4];
	int32 TourWetLegs = 0;
	int32 TourWetLeg = -1;
	// -WorldTourStills=<dir> (full path; empty without it), the still being waited for, the file's stamp before it was
	// asked, and the wait (real seconds).
	FString TourStillsDir;
	FString TourStillFile;
	FDateTime TourStillOldStamp;
	double TourStillUntil = 0.0;
	double TourStillCheckAt = 0.0;
	int32 WorldLineDistrict = -2;
	FString WorldLine;

	// The overworld (null elsewhere): the story's hop (the route and the gate it has reached), which
	// worlds are open on a free walk (bit per world), and the -OverworldAutoPlay tour (node indices).
	TUniquePtr<ftcore::OverworldLayout> Overworld;
	ftcore::OverworldRoute Hop;
	bool bHop = false;
	int32 HopPoint = 0;
	bool bEntering = false;
	uint32 OpenWorlds = 0;
	int32 OverLineNode = -2;
	uint8 OverTour[2 * ftcore::OverworldLayout::kMaxNodes] = {};
	int32 OverTourCount = 0;

	FString Notice;
	double NoticeTime = -100.0;
	FString Banner;
	double BannerTime = -100.0;
	double StartTime = 0.0;

	// Built once: per-objective lines ("Find the light shards  1/3") and per-kind prompts.
	TArray<FString> ObjectiveText;
	TArray<FString> PromptText;
	TArray<FString> LockedText;

	// Autopilot: stuck detection.
	int32 PilotTarget = -1;
	float PilotBestDist = 0.f;
	float PilotStuck = 0.f;    // s without a new best
	float PilotStall = 0.f;    // s under kPilotStallSpeed; negative once that has fired, until the lead walks at speed
	float PilotBestPath = -1.f; // with bPathProgress: the shortest path left (m) on a full path to PilotTarget, -1 for none yet
	float PilotPathLeft = -1.f; // with bPathProgress: the path left now (m), -1 when the pilot has no full path
	bool bPilotGaveUp = false; // the stuck line is logged for PilotTarget; cleared on a new target or any progress
	// Autopilot: its navmesh path to the target in ground metres, refreshed about once a second.
	// Empty (walk straight at the target) when the map has no navmesh or no path was found.
	TArray<ftcore::Vec2> PilotPath;
	int32 PilotPathTarget = -1;
	int32 PilotPathNext = -1;
	double PilotPathRefreshAt = 0.0;
	bool bPilotPathLogged = false;
	// The last refresh's answer, for a world tour's give-up line: 0 never asked, 1 no path, 2 a partial path, 3 a full one.
	uint8 PilotPathState = 0;
	bool bPilotPathLimit = false; // the last refresh's search ran out of nodes
	FVector PilotPathGoal = FVector::ZeroVector; // the goal as asked (engine cm), its z the query's
	FVector PilotPathEnd = FVector::ZeroVector; // that path's last point (engine cm), when it has one
	// A tour stop's walk asks its path with a search budget of kTourSearchNodes (the engine's default is 2048; Detour's
	// node index is 16 bits, so 65535 is the most it can take): the filter, a copy of the navmesh's own, is made on the
	// first such query.
	bool bPilotWideSearch = false;
	FSharedConstNavQueryFilter PilotWideFilter;
};
