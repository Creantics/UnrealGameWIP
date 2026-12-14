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
// One shop per world (shop_places.csv in the same folder, ftcore/ShopPlaces.h; row 2.9): on its map a field step marks
// its spot. Interact within reach opens the shop screen with that world's stock (Data/Battle/shops.json, prices from
// items.json). TargetPrev and TargetNext step it, Interact buys or sells one (or leaves), and walking off closes it.
// -ShopTest (a test run): a field step on a world's shop map presses Interact at its counter's spot walk-free (the lead
// is not moved): it opens the shop, buys the first item the party's gold covers, sells it back and leaves, each deal
// logged. A world counts as tried once both deals go through; a refused try is made again on its next field step there.
// Crowd stand-ins (crowd_places.csv in the same folder, ftcore/CrowdPlaces.h; row 2.12) are laid with the world states:
// each row on the map stands one figure there (the test human idling, else a grey post) unless the state its until
// names has come about. One line per map says how many stood ("Crowd: N stand-ins on <map> ...").

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"

#include "ftcore/CrowdPlaces.h"
#include "ftcore/MapLinks.h"
#include "ftcore/ShopPlaces.h"
#include "ftcore/WorldStates.h"

#include <string>

#include "FTMapLinkSubsystem.generated.h"

class AActor;
class AFTExploreDirector;
class UFTGameInstance;
class UInstancedStaticMeshComponent;

// One hidden instance per world state, for UFTMapLinkSubsystem::CheckHiddenInstances: its component and index, the trace's
// ends (cm), the state's name.
struct FFTWorldStateProbe
{
	TWeakObjectPtr<UInstancedStaticMeshComponent> Ism;
	FVector TraceFrom = FVector::ZeroVector;
	FVector TraceTo = FVector::ZeroVector;
	int32 Item = -1;
	FString State;
	bool bMetBefore = false; // the control trace before the hide met this instance
};

UCLASS()
class FORGOTTENTHIRD_API UFTMapLinkSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	// The tables, loaded on first use (after the game instance's worlds). Empty with no links folder.
	const ftcore::MapLinkTable& Table();
	// The links folder this launch reads (ftcore::mapLinksFrom): -Links=<folder> (a relative one under the project), else
	// the project's own Data/Links when it is there, so a plain launch has its links. False when there is neither.
	static bool LinksFolder(FString& OutFolder, bool& bOutProjectFolder);
	bool HasLinks() { return !Table().empty(); }

	// A scene's, gameplay beat's or step's own place (scene_places.csv: scene,beat,step,...), as the routing needs it: the
	// map, the engine start, the map's world id, and the ring its room holds in m (0: none). False when the table has none
	// or its map is not built.
	bool PlaceFor(const FString& Scene, int32 Beat, int32 Step, FString& OutMap, FVector& OutAt, float& OutYaw, FString& OutWorld, float& OutRing);
	// The scene's next place after this step on the map shown (ftcore::mapNextScenePlace), in engine cm: the field step's
	// goal (row 2.13). False when the scene has no later row on this map.
	bool NextPlaceFor(const FString& Scene, int32 Beat, int32 Step, FVector& OutAt);

	// Interact on the field at Pawn's location: true when a link (or the open stop list) took the press.
	bool TryUse(AFTExploreDirector& Director, const FVector& PawnAt);
	// Each frame of the field: the stop list's cursor keys, its closing when the rider walks off, and the -LinkTest
	// run's next press.
	void TickField(AFTExploreDirector& Director, const FVector& PawnAt, float DeltaSeconds);
	// A field step began on this map: says where it arrived after a link, and arms the -LinkTest run.
	void FieldStepBegan(AFTExploreDirector& Director);

	// The current map's world (its place in worlds.json: a world's own or grey map, or one in link_maps), or -1.
	int32 WorldIndexOfCurrentMap();

	bool IsPickerOpen() const { return Picker.isOpen(); }
	// The field step waits (no autoplay walk, no marker) while the stop list or the shop screen is open, an arrival is
	// being measured, or a -LinkTest or -ShopTest run has work left here.
	bool HoldsField() const
	{
		return Picker.isOpen() || ShopView.isOpen() || Arriving >= 0 || TestNext < TestLinks.Num() || ShopTestWait >= 0.f;
	}

private:
	void Load();
	ftcore::MapFlagRead Flags() const;
	static ftcore::MapFlagState ReadFlag(const void* Ctx, std::string_view Flag);
	static ftcore::MapFlagState ReadSceneReached(const void* Ctx, std::string_view Scene);
	// The story states of the current map, once per map opened (a second step on the same map leaves them be).
	void LayWorldStates();
	// Half a second after the hides: a trace through each state's first hidden instance shows its collision body gone.
	void CheckHiddenInstances();
	FString CurrentMap() const;
	bool PlanPoint(const FString& Map, const FVector& At, double& X, double& Y, double& Z);
	void Hop(int32 LinkIndex, const ftcore::MapPlace& To, const TCHAR* Kind);
	bool OpenStops(AFTExploreDirector& Director, int32 Here);
	void ShowPicker(AFTExploreDirector& Director);
	uint32 WorldsOpenNow() const;
	// The shop: its tables (with the links), this map's shop when a field step begins, the screen, one deal.
	void LoadShops(const FString& Folder);
	void ShopStepBegan();
	bool ShopInReach(const FVector& PawnAt) const;
	void OpenShop(AFTExploreDirector& Director);
	void ShowShop(AFTExploreDirector& Director);
	ftcore::ShopDeal DealShop(AFTExploreDirector& Director);
	void TickShop(AFTExploreDirector& Director, const FVector& PawnAt, float DeltaSeconds);
	void RunShopTest(AFTExploreDirector& Director);
	// The crowd stand-ins: their table (with the links, checked against the states), and this map's, once per map opened.
	void LoadCrowd(const FString& Folder);
	void LayCrowd();

	bool bLoaded = false;
	ftcore::MapLinkTable Links;
	ftcore::WorldStateTable States;
	TWeakObjectPtr<UWorld> StatesLaidIn;
	TArray<FFTWorldStateProbe> HiddenProbes;
	ftcore::MapTravelPicker Picker;
	FString PickerMap;
	// The link last used, until the target map's field step says where it arrived.
	int32 Arriving = -1;
	float ArrivalWait = -1.f;
	// -LinkTest: the links to use in turn, and the next one's index.
	TArray<FString> TestLinks;
	int32 TestNext = 0;
	float TestWait = -1.f;

	// The shops: their places, the item prices, shops.json's text (each world's stock is read from it when a field
	// step begins on that world's shop map), and this map's shop (-1: none) with its stock, its spot in the engine
	// frame and its marker.
	ftcore::ShopPlaceTable ShopPlaces;
	ftcore::ItemTable ShopItems;
	std::string ShopStockJson;
	int32 ShopHere = -1;
	TWeakObjectPtr<UWorld> ShopWorld;
	ftcore::ShopStock ShopStockHere;
	FVector ShopAt = FVector::ZeroVector;
	TWeakObjectPtr<AActor> ShopMarker;
	ftcore::ShopScreen ShopView;
	// The last Interact's deal on the screen (a -ShopTest press reads it).
	ftcore::ShopDeal ShopLastDeal;
	// Whether the "Shop" hint shows (the walker is in reach with the screen closed).
	bool bShopHint = false;
	// -ShopTest: the worlds whose shop has been tried, and the wait before this map's try.
	bool bShopTest = false;
	TArray<FString> ShopTestedWorlds;
	float ShopTestWait = -1.f;

	ftcore::CrowdPlaceTable CrowdPlaces;
	TWeakObjectPtr<UWorld> CrowdLaidIn;
};
