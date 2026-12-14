#pragma once

// The arena step's host on the explore maps (FTStepHost.h, EFTStepHost::Arena): a story fight that plays the arena system
// begins where the lead stands, on the scene's world map, and the story walks on from there when it ends.
//
// The fight is the arena demo's (UFTArenaRunner): the lead's own fighter kit against the enemies of the district's zone in
// Data/Battle/arenas.json (one whose world and district are the step's), else the default zone's line-up in a zone
// anchored on the district's plaza; the zone is fitted to the world's real layout, so its walls are the buildings around
// it. The explore character steps out for the fight: hidden, its collision and movement off, and the controller takes
// the lead's fighter figure, which wears the same look. The followers are held and stand at the ring's edge behind the
// lead, and the arena HUD replaces the explore HUD. At the end the explore character comes back where the figure
// stands, the party is let go, the step is marked done (won or lost) and, as every host does, the beat's next step
// starts in place or the story map opens (FTStep::ContinueHere).
//
// The explore director spawns one on every map it hosts steps on and starts it when the map was opened for an arena
// step. -ArenaHere starts one without a story step (a standalone fight in the lead's district, for headless checks);
// -ArenaAutoPlay, -ArenaIdle and -ArenaQuitOnFinish work as on the arena demo.
//
// A field patrol's fight (row 2.8, StartFieldFight) plays the same way in a plain zone about the lead, with the patrol's
// line-up, during a field step: it leaves the story step alone and, at the end, tells the director (FieldFightEnded).

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "ftcore/ArenaFight.h"
#include "ftcore/ArenaZone.h"
#include "ftcore/SceneStart.h"

#include <string>

#include "FTArenaHost.generated.h"

class AFTExploreCharacter;
class AFTExploreDirector;
class AFTPartyFollower;
class AHUD;
class UFTArenaRunner;

UCLASS()
class FORGOTTENTHIRD_API AFTArenaHost : public AActor
{
	GENERATED_BODY()

public:
	AFTArenaHost();

	// Registers this map's arena host with UFTStepHostSubsystem. Explore: the director that holds the party.
	void HostSteps(AFTExploreDirector* Explore);
	// Begins the carried arena step (or, with no step, a standalone fight) around the lead.
	void StartStepHere();
	// Begins a field patrol's fight around the lead: `Lineup` is its arena kinds, comma-separated.
	void StartFieldFight(const FString& Lineup);
	// Begins an optional fight (row 3.3, ftcore/OptionalFight.h) on its arena's floor (the run sets the lead there; in play
	// the lead walked in at its ring's edge): `Lineup`
	// is its arena kinds, comma-separated; the ring is RingM metres across its middle (0: sized by its foes) and the figures
	// stand at FloorCm, the arena floor's height (a deck's or a hall's, which the ground under it is not). World: its world's
	// id, for the zone's look. Boss: its boss script's id, played on the first foe. The director hears how it went
	// (AFTExploreDirector::OptionalFightEnded).
	// CentreCm: the arena floor's middle (engine cm, across the ground), where the zone stands, wherever the lead is.
	void StartOptionalFight(const FString& FightId, const FString& Lineup, const FString& Boss, const FString& World, float RingM, double FloorCm,
		const FVector2D& CentreCm);

	// The arena kinds arena.json names (read on the first ask); null when it can't be read.
	const std::vector<std::string>* ArenaKinds();

	// The running fight, for AFTArenaHUD; null between fights.
	const UFTArenaRunner* GetRunner() const;
	bool IsFighting() const { return bFighting; }

	virtual void Tick(float DeltaSeconds) override;

protected:
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	bool LoadTables();
	// The zone and the line-up for the step: false when nothing can be fought.
	bool BuildFight(const AFTExploreCharacter& Body, int32 District, const FString& World, ftcore::ArenaDef& Def,
		ftcore::ArenaZoneFit& Fit, std::string& ZoneId, FString& KitId) const;
	void StepOut(AFTExploreCharacter& Body);
	void ParkFollowers(const ftcore::ArenaZoneFit& Fit);
	// Gives the controller the explore character back, at the figure's last spot, and the explore HUD.
	void EndInPlace();
	void Finish();

	UPROPERTY(Transient)
	TObjectPtr<UFTArenaRunner> Runner;
	TWeakObjectPtr<AFTExploreDirector> ExploreDirector;
	TWeakObjectPtr<AFTExploreCharacter> Lead;
	UPROPERTY(Transient)
	TSubclassOf<AHUD> ExploreHUD;

	ftcore::ArenaTable Table;
	ftcore::ArenaZoneTable Zones;
	bool bTablesTried = false;
	bool bTablesLoaded = false;

	bool bRegistered = false;
	bool bFighting = false;
	bool bFinished = false;
	// -ArenaStepShot=<file.png> (checks only; needs a renderer): one still of a story step's fight, kArenaStepShotAfter
	// seconds of fight in. Empty: none.
	FString StepShot;
	float StepShotClock = 0.f;
	bool bStepShotTaken = false;
	bool bHasStep = false;
	// The fight under way is a field patrol's (StartFieldFight), with this line-up.
	bool bFieldFight = false;
	FString FieldLineup;
	// A field patrol's catch, kept as its fight opens: the lead's point and facing, the floor under its feet
	// (ftcore::patrolCatchFloorPick) and where each partner stood. After the fight the party goes back there.
	FVector CatchAt = FVector::ZeroVector;
	float CatchYaw = 0.f;
	ftcore::PatrolCatchFloor CatchFloor;
	static constexpr int32 kCatchPartners = 4;
	TWeakObjectPtr<AFTPartyFollower> CatchPartner[kCatchPartners];
	FVector CatchPartnerAt[kCatchPartners];
	FRotator CatchPartnerRot[kCatchPartners];
	int32 CatchPartners = 0;
	// The fight under way is an optional one (StartOptionalFight), with FieldLineup as its line-up.
	bool bOptionalFight = false;
	FString OptionalId;
	FString OptionalBoss;
	FString OptionalWorld;
	float OptionalRing = 0.f;
	double OptionalFloorCm = 0.0;
	FVector2D OptionalCentreCm = FVector2D::ZeroVector;
};
