#pragma once

// The door feature's thin wrapper (ftcore/MapLinks.h): the link tables of a private folder (-Links=<folder>: links.csv,
// link_maps.csv, scene_places.csv; any may be missing), loaded once the worlds are, and the uses of them in the field:
//   - Interact near a door or stair of the current map: the field step goes on in the target map at the link's start
//     (the carry keeps the step, its start and world move; the target map's director takes the step up);
//   - Interact near a platform: the stop list (the open stops: their world open by the story so far, their flag rule
//     holding); TargetPrev and TargetNext step it, Interact rides, walking out of reach closes it;
//   - a closed link says why on the HUD.
// The worlds' story states (world_states.csv, ftcore/WorldStates.h; row 2.7) are laid when a field step begins on a map:
// each row on the map whose condition holds adds its grey box, or hides the map's pieces inside it.
// Scene and step places (scene_places.csv) are read by FTStepHost's routing. -LinkTest=<link id>[,<link id>...] (a test
// run): the field step's director uses those links in turn, one per field step opened, as if the player had walked to
// each and pressed Interact (a stop list rides to the next link of the list).

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"

#include "ftcore/MapLinks.h"
#include "ftcore/WorldStates.h"

#include "FTMapLinkSubsystem.generated.h"

class AFTExploreDirector;
class UFTGameInstance;

UCLASS()
class FORGOTTENTHIRD_API UFTMapLinkSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	// The tables, loaded on first use (after the game instance's worlds). Empty with no -Links folder.
	const ftcore::MapLinkTable& Table();
	bool HasLinks() { return !Table().empty(); }

	// A scene's, gameplay beat's or step's own place (scene_places.csv: scene,beat,step,...), as the routing needs it: the
	// map, the engine start, the map's world id. False when the table has none or its map is not built.
	bool PlaceFor(const FString& Scene, int32 Beat, int32 Step, FString& OutMap, FVector& OutAt, float& OutYaw, FString& OutWorld);

	// Interact on the field at Pawn's location: true when a link (or the open stop list) took the press.
	bool TryUse(AFTExploreDirector& Director, const FVector& PawnAt);
	// Each frame of the field: the stop list's cursor keys, its closing when the rider walks off, and the -LinkTest
	// run's next press.
	void TickField(AFTExploreDirector& Director, const FVector& PawnAt, float DeltaSeconds);
	// A field step began on this map: says where it arrived after a link, and arms the -LinkTest run.
	void FieldStepBegan(AFTExploreDirector& Director);

	bool IsPickerOpen() const { return Picker.isOpen(); }
	// The field step waits (no autoplay walk, no marker) while the stop list is open, an arrival is being measured, or
	// a -LinkTest run has links left to use.
	bool HoldsField() const { return Picker.isOpen() || Arriving >= 0 || TestNext < TestLinks.Num(); }

private:
	void Load();
	ftcore::MapFlagRead Flags() const;
	static ftcore::MapFlagState ReadFlag(const void* Ctx, std::string_view Flag);
	static ftcore::MapFlagState ReadSceneReached(const void* Ctx, std::string_view Scene);
	// The story states of the current map, once per map opened (a second step on the same map leaves them be).
	void LayWorldStates();
	FString CurrentMap() const;
	bool PlanPoint(const FString& Map, const FVector& At, double& X, double& Y, double& Z);
	void Hop(int32 LinkIndex, const ftcore::MapPlace& To, const TCHAR* Kind);
	bool OpenStops(AFTExploreDirector& Director, int32 Here);
	void ShowPicker(AFTExploreDirector& Director);
	uint32 WorldsOpenNow() const;

	bool bLoaded = false;
	ftcore::MapLinkTable Links;
	ftcore::WorldStateTable States;
	TWeakObjectPtr<UWorld> StatesLaidIn;
	ftcore::MapTravelPicker Picker;
	FString PickerMap;
	// The link last used, until the target map's field step says where it arrived.
	int32 Arriving = -1;
	float ArrivalWait = -1.f;
	// -LinkTest: the links to use in turn, and the next one's index.
	TArray<FString> TestLinks;
	int32 TestNext = 0;
	float TestWait = -1.f;
};
