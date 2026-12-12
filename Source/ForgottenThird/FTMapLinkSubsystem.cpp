#include "FTMapLinkSubsystem.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include "ForgottenThird.h"
#include "FTExploreDirector.h"
#include "FTGameInstance.h"
#include "FTInputBindings.h"
#include "FTStepHost.h"
#include "FTStorySubsystem.h"
#include "FTText.h"

#include "ftcore/Overworld.h"
#include "ftcore/StoryRunner.h"

#include <string>
#include <vector>

namespace
{
// Seconds a -LinkTest press waits after a field step begins, so the pawn has landed on its start.
constexpr float kLinkTestDelay = 1.5f;

bool ReadTable(const FString& Folder, const TCHAR* Name, std::string& Out)
{
	Out.clear();
	const FString File = FPaths::Combine(Folder, Name);
	FString Text;
	if (!FPaths::FileExists(File))
	{
		return true; // a table left out is an empty one
	}
	if (!FFileHelper::LoadFileToString(Text, *File))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("Links: couldn't read %s."), *File);
		return false;
	}
	Out = FT::ToUtf8(Text);
	return true;
}
} // namespace

const ftcore::MapLinkTable& UFTMapLinkSubsystem::Table()
{
	if (!bLoaded)
	{
		Load();
	}
	return Links;
}

void UFTMapLinkSubsystem::Load()
{
	bLoaded = true;
	FString Folder;
	if (!FParse::Value(FCommandLine::Get(), TEXT("-Links="), Folder))
	{
		return;
	}
	Folder = Folder.TrimQuotes();
	if (FPaths::IsRelative(Folder))
	{
		Folder = FPaths::Combine(FPaths::ProjectDir(), Folder);
	}
	const UFTGameInstance* GI = Cast<UFTGameInstance>(GetGameInstance());
	if (!GI)
	{
		return;
	}
	std::string StatesText;
	if (ReadTable(Folder, TEXT("world_states.csv"), StatesText) && !StatesText.empty())
	{
		std::string StatesError;
		if (ftcore::importWorldStates(StatesText, States, &StatesError))
		{
			UE_LOG(LogForgottenThird, Display, TEXT("WorldState: loaded %d boxes from %s."), static_cast<int32>(States.boxes.size()), *Folder);
		}
		else
		{
			UE_LOG(LogForgottenThird, Error, TEXT("WorldState: %s refused; every map stays as built: %s"), *Folder, *FT::ToFString(StatesError));
		}
	}
	std::string LinksText, MapsText, PlacesText;
	if (!ReadTable(Folder, TEXT("links.csv"), LinksText) || !ReadTable(Folder, TEXT("link_maps.csv"), MapsText)
		|| !ReadTable(Folder, TEXT("scene_places.csv"), PlacesText))
	{
		return;
	}
	std::string Error;
	if (!ftcore::importMapLinks(LinksText, MapsText, PlacesText, GI->GetWorlds(), Links, &Error))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("Links: %s refused: %s"), *Folder, *FT::ToFString(Error));
		return;
	}
	UE_LOG(LogForgottenThird, Display, TEXT("Links: loaded %d links, %d maps, %d places from %s."), static_cast<int32>(Links.links.size()),
		static_cast<int32>(Links.maps.size()), static_cast<int32>(Links.places.size()), *Folder);
	FString Test;
	if (FParse::Value(FCommandLine::Get(), TEXT("-LinkTest="), Test, false))
	{
		Test.ParseIntoArray(TestLinks, TEXT(","));
		for (const FString& Id : TestLinks)
		{
			if (Links.findLink(FT::ToUtf8(Id)) < 0)
			{
				UE_LOG(LogForgottenThird, Error, TEXT("Links: -LinkTest names %s, which is not a link; the test run uses none."), *Id);
				TestLinks.Reset();
				break;
			}
		}
		UE_LOG(LogForgottenThird, Display, TEXT("Links: test run of %d links."), TestLinks.Num());
	}
}

ftcore::MapFlagState UFTMapLinkSubsystem::ReadFlag(const void* Ctx, std::string_view Flag)
{
	const UFTStorySubsystem* Story = static_cast<const UFTStorySubsystem*>(Ctx);
	if (!Story || !Story->IsLoaded())
	{
		return ftcore::MapFlagState::Unknown;
	}
	if (Story->GetDatabase().findFlag(Flag) == ftcore::kNone)
	{
		return ftcore::MapFlagState::Unknown;
	}
	return Story->GetRunner().flag(Flag).truthy() ? ftcore::MapFlagState::Set : ftcore::MapFlagState::Unset;
}

ftcore::MapFlagState UFTMapLinkSubsystem::ReadSceneReached(const void* Ctx, std::string_view Scene)
{
	const UFTStorySubsystem* Story = static_cast<const UFTStorySubsystem*>(Ctx);
	if (!Story || !Story->IsLoaded())
	{
		return ftcore::MapFlagState::Unknown;
	}
	const std::uint32_t At = Story->GetDatabase().findScene(Scene);
	if (At == ftcore::kNone)
	{
		return ftcore::MapFlagState::Unknown;
	}
	return Story->GetRunner().sceneIndex() >= At ? ftcore::MapFlagState::Set : ftcore::MapFlagState::Unset;
}

void UFTMapLinkSubsystem::LayWorldStates()
{
	Table(); // loads the tables (the states with them) on first use
	UWorld* World = GetWorld();
	if (States.empty() || !World || StatesLaidIn.Get() == World)
	{
		return;
	}
	StatesLaidIn = World;
	const FString Map = CurrentMap();
	const FTCHARToUTF8 MapUtf8(*Map);
	const std::string_view MapName(MapUtf8.Get(), static_cast<size_t>(MapUtf8.Length()));
	const UFTGameInstance* GI = Cast<UFTGameInstance>(GetGameInstance());
	ftcore::MapInfo Info;
	if (!GI || !ftcore::mapInfo(Links, GI->GetWorlds(), MapName, Info))
	{
		bool bAny = false;
		for (const ftcore::WorldStateBox& B : States.boxes)
		{
			bAny = bAny || B.map == MapName;
		}
		if (bAny)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("WorldState: %s has state rows but no plan side (not a world's map nor in link_maps); left as built."), *Map);
		}
		return;
	}
	const UFTStorySubsystem* Story = GI->GetSubsystem<UFTStorySubsystem>();
	ftcore::WorldStateRead Read;
	Read.flags = Flags();
	Read.sceneReached = &UFTMapLinkSubsystem::ReadSceneReached;
	Read.sceneCtx = Story;
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	static const FName kStateTag(TEXT("FTWorldState"));
	// One line per state on this map, in the table's order.
	TArray<FString> Done;
	for (const ftcore::WorldStateBox& First : States.boxes)
	{
		const FString State = FT::ToFString(First.state);
		if (First.map != MapName || Done.Contains(State))
		{
			continue;
		}
		Done.Add(State);
		int32 Added = 0, AddRows = 0, HideRows = 0, Hidden = 0, Kept = 0;
		// The state's condition as its first row writes it (its other rows test the same flag or scene, some negated).
		const ftcore::MapFlagState Holds = ftcore::worldStateHolds(First.when, Read);
		for (const ftcore::WorldStateBox& B : States.boxes)
		{
			if (B.state != First.state || B.map != MapName)
			{
				continue;
			}
			const ftcore::MapFlagState Now = ftcore::worldStateHolds(B.when, Read);
			const bool bAdd = B.kind == ftcore::WorldStateBoxKind::Add;
			AddRows += bAdd ? 1 : 0;
			HideRows += bAdd ? 0 : 1;
			if (Now != ftcore::MapFlagState::Set)
			{
				continue;
			}
			const ftcore::EngineStart E = ftcore::planStartToEngine(ftcore::PlanStart{B.at[0], B.at[1], B.at[2], B.yaw}, Info.side);
			if (bAdd)
			{
				FActorSpawnParameters Params;
				Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				AStaticMeshActor* Box = World->SpawnActor<AStaticMeshActor>(FVector(E.x, E.y, E.z), FRotator(0.0, E.yaw, 0.0), Params);
				if (Box && Cube)
				{
					UStaticMeshComponent* Mesh = Box->GetStaticMeshComponent();
					Mesh->SetMobility(EComponentMobility::Movable);
					Mesh->SetStaticMesh(Cube);
					Box->SetActorScale3D(FVector(B.size[0], B.size[1], B.size[2])); // the cube is 1 m
					Box->Tags.Add(kStateTag);
					++Added;
				}
				continue;
			}
			// Hide: each built piece whose centre lies inside, if it is no larger than the volume (never the ground).
			const double Centre[3] = {E.x, E.y, E.z};
			const double Largest = FMath::Max3(B.size[0], B.size[1], B.size[2]) * 100.0;
			for (TActorIterator<AStaticMeshActor> It(World); It; ++It)
			{
				AStaticMeshActor* Piece = *It;
				if (Piece->ActorHasTag(kStateTag) || Piece->IsHidden())
				{
					continue;
				}
				FVector Origin, Extent;
				Piece->GetActorBounds(true, Origin, Extent);
				const double Point[3] = {Origin.X, Origin.Y, Origin.Z};
				if (!ftcore::worldStateBoxCovers(Centre, E.yaw, B.size, Point))
				{
					continue;
				}
				if (Extent.GetMax() * 2.0 > Largest)
				{
					++Kept;
					continue;
				}
				Piece->SetActorHiddenInGame(true);
				Piece->SetActorEnableCollision(false);
				++Hidden;
			}
		}
		const FString When = !First.when.flag.empty() ? FT::ToFString(First.when.flag) : TEXT("@") + FT::ToFString(First.when.scene);
		const TCHAR* Said = Holds == ftcore::MapFlagState::Set ? TEXT("holds") : Holds == ftcore::MapFlagState::Unset ? TEXT("does not hold")
			: TEXT("can't be told (the map as built)");
		UE_LOG(LogForgottenThird, Display, TEXT("WorldState: %s on %s %s (%s%s): %d of %d boxes shown, %d map pieces hidden by %d volumes%s."), *State, *Map, Said,
			First.when.negate ? TEXT("!") : TEXT(""), *When, Added, AddRows, Hidden, HideRows,
			Kept > 0 ? *FString::Printf(TEXT(" (%d larger pieces kept)"), Kept) : TEXT(""));
	}
}

ftcore::MapFlagRead UFTMapLinkSubsystem::Flags() const
{
	const UGameInstance* GI = GetGameInstance();
	return ftcore::MapFlagRead{&UFTMapLinkSubsystem::ReadFlag, GI ? GI->GetSubsystem<UFTStorySubsystem>() : nullptr};
}

FString UFTMapLinkSubsystem::CurrentMap() const
{
	return UGameplayStatics::GetCurrentLevelName(GetGameInstance(), true);
}

bool UFTMapLinkSubsystem::PlanPoint(const FString& Map, const FVector& At, double& X, double& Y, double& Z)
{
	const UFTGameInstance* GI = Cast<UFTGameInstance>(GetGameInstance());
	ftcore::MapInfo Info;
	if (!GI || !ftcore::mapInfo(Table(), GI->GetWorlds(), FT::ToUtf8(Map), Info) || Info.side <= 0.0)
	{
		return false;
	}
	ftcore::mapPlanFromEngine(At.X, At.Y, At.Z, Info.side, X, Y, Z);
	return true;
}

bool UFTMapLinkSubsystem::PlaceFor(const FString& Scene, int32 Beat, int32 Step, FString& OutMap, FVector& OutAt, float& OutYaw, FString& OutWorld)
{
	const UFTGameInstance* GI = Cast<UFTGameInstance>(GetGameInstance());
	const ftcore::MapPlace* Place = GI ? ftcore::mapScenePlace(Table(), FT::ToUtf8(Scene), Beat, Step) : nullptr;
	ftcore::MapInfo Info;
	if (!Place || !ftcore::mapInfo(Links, GI->GetWorlds(), Place->map, Info) || Info.world < 0)
	{
		return false;
	}
	OutMap = FT::ToFString(Place->map);
	if (!FTStep::MapOpenable(OutMap))
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Links: %s's place is on %s, which isn't built; its world's own start holds."), *Scene, *OutMap);
		return false;
	}
	const ftcore::EngineStart E = ftcore::planStartToEngine(Place->at, Info.side);
	OutAt = FVector(E.x, E.y, E.z);
	OutYaw = static_cast<float>(E.yaw);
	OutWorld = FT::ToFString(GI->GetWorlds().worlds[static_cast<size_t>(Info.world)].id);
	return true;
}

uint32 UFTMapLinkSubsystem::WorldsOpenNow() const
{
	const UFTGameInstance* GI = Cast<UFTGameInstance>(GetGameInstance());
	const UFTStorySubsystem* Story = GI ? GI->GetSubsystem<UFTStorySubsystem>() : nullptr;
	if (!GI || !Story || !Story->IsLoaded() || Story->GetRunner().state() == ftcore::StoryRunner::State::Idle)
	{
		return 0u;
	}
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
	ftcore::worldFirstScenes(GI->GetWorlds(), Order, First);
	return ftcore::worldsOpen(First, Reached);
}

void UFTMapLinkSubsystem::Hop(int32 LinkIndex, const ftcore::MapPlace& To, const TCHAR* Kind)
{
	UFTGameInstance* GI = Cast<UFTGameInstance>(GetGameInstance());
	ftcore::MapInfo Info;
	if (!GI || !ftcore::mapInfo(Links, GI->GetWorlds(), To.map, Info) || Info.world < 0)
	{
		return;
	}
	const ftcore::MapLink& K = Links.links[static_cast<size_t>(LinkIndex)];
	const FString ToMap = FT::ToFString(To.map);
	if (!FTStep::MapOpenable(ToMap))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("%s: %s leads to %s, which isn't built; staying here."), Kind, *FT::ToFString(K.id), *ToMap);
		return;
	}
	const ftcore::EngineStart E = ftcore::planStartToEngine(To.at, Info.side);
	FFTStoryCarry& Carry = GI->StoryCarry;
	// The field step goes on over there: its start and world move, the step itself stays carried and not done.
	Carry.bHasStart = true;
	Carry.StartAt = FVector(E.x, E.y, E.z);
	Carry.StartYaw = static_cast<float>(E.yaw);
	Carry.World = FT::ToFString(GI->GetWorlds().worlds[static_cast<size_t>(Info.world)].id);
	GI->LastWorld = Carry.World;
	Arriving = LinkIndex;
	UE_LOG(LogForgottenThird, Display, TEXT("%s: %s used at %s; opening %s at %.1f,%.1f,%.1f."), Kind, *FT::ToFString(K.id), *FT::ToFString(K.fromMap),
		*ToMap, To.at.x, To.at.y, To.at.z);
	FTStep::OpenMap(GI, ToMap);
}

bool UFTMapLinkSubsystem::OpenStops(AFTExploreDirector& Director, int32 Here)
{
	const UFTGameInstance* GI = Cast<UFTGameInstance>(GetGameInstance());
	if (!GI)
	{
		return false;
	}
	std::uint16_t Stops[ftcore::MapTravelPicker::kMaxStops] = {};
	const size_t Count = ftcore::mapTravelStops(Links, GI->GetWorlds(), WorldsOpenNow(), Flags(), Stops, ftcore::MapTravelPicker::kMaxStops);
	FString Ids;
	for (size_t I = 0; I < Count; ++I)
	{
		Ids += (I ? TEXT(", ") : TEXT("")) + FT::ToFString(Links.links[Stops[I]].id);
	}
	ftcore::MapInfo Info;
	ftcore::mapInfo(Links, GI->GetWorlds(), Links.links[static_cast<size_t>(Here)].fromMap, Info);
	const FString Station = Info.station >= 0 ? FT::ToFString(Links.maps[static_cast<size_t>(Info.station)].station) : FString(TEXT("-"));
	UE_LOG(LogForgottenThird, Display, TEXT("Travel: stops open at %s: %s."), *Station, Ids.IsEmpty() ? TEXT("none") : *Ids);
	if (!Picker.open(Here, Stops, Count))
	{
		Director.ShowNotice(TEXT("No other stop is open yet"));
		return false;
	}
	PickerMap = CurrentMap();
	ShowPicker(Director);
	return true;
}

void UFTMapLinkSubsystem::ShowPicker(AFTExploreDirector& Director)
{
	FString Text = TEXT("Ride to:");
	for (size_t I = 0; I < Picker.count(); ++I)
	{
		const int32 Stop = Picker.stop(I);
		if (Stop == Picker.here())
		{
			continue;
		}
		const ftcore::MapLink& K = Links.links[static_cast<size_t>(Stop)];
		Text += FString::Printf(TEXT("  %s%s"), I == Picker.cursor() ? TEXT("> ") : TEXT(""), *FT::ToFString(K.id));
	}
	Director.ShowNotice(Text);
}

bool UFTMapLinkSubsystem::TryUse(AFTExploreDirector& Director, const FVector& PawnAt)
{
	if (!HasLinks())
	{
		return false;
	}
	if (Picker.isOpen())
	{
		const int32 To = Picker.pick();
		if (To >= 0)
		{
			const ftcore::MapLink& K = Links.links[static_cast<size_t>(To)];
			UE_LOG(LogForgottenThird, Display, TEXT("Travel: %s to %s; opening %s."), *FT::ToFString(Links.links[static_cast<size_t>(Picker.here())].id),
				*FT::ToFString(K.id), *FT::ToFString(K.to.map));
			Hop(To, K.to, TEXT("Travel"));
		}
		return true;
	}
	const FString Map = CurrentMap();
	double X = 0.0, Y = 0.0, Z = 0.0;
	if (!PlanPoint(Map, PawnAt, X, Y, Z))
	{
		return false;
	}
	const int32 I = ftcore::mapLinkAt(Links, FT::ToUtf8(Map), X, Y, Z);
	if (I < 0)
	{
		return false;
	}
	const ftcore::MapLink& K = Links.links[static_cast<size_t>(I)];
	if (!ftcore::mapLinkOpen(K, Flags()))
	{
		UE_LOG(LogForgottenThird, Display, TEXT("Door: %s is closed (%s%s)."), *FT::ToFString(K.id), K.openWhenSet ? TEXT("") : TEXT("!"),
			*FT::ToFString(K.openFlag));
		Director.ShowNotice(TEXT("Closed"));
		return true;
	}
	if (K.kind == ftcore::MapLinkKind::Platform)
	{
		OpenStops(Director, I);
		return true;
	}
	Hop(I, K.to, TEXT("Door"));
	return true;
}

void UFTMapLinkSubsystem::TickField(AFTExploreDirector& Director, const FVector& PawnAt, float DeltaSeconds)
{
	if (Picker.isOpen())
	{
		const ftcore::MapLink& Here = Links.links[static_cast<size_t>(Picker.here())];
		double X = 0.0, Y = 0.0, Z = 0.0;
		const bool bAt = PlanPoint(PickerMap, PawnAt, X, Y, Z) && ftcore::mapLinkAt(Links, Here.fromMap, X, Y, Z) == Picker.here();
		// A test run stands nowhere: only a map change closes its list.
		if ((!bAt && TestLinks.Num() == 0) || PickerMap != CurrentMap())
		{
			Picker.close();
			Director.ShowNotice(FString());
		}
		else if (const APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
		{
			const int32 Dir = FTInputBindings::WasJustPressed(*PC, ftcore::InputAction::TargetNext) ? 1
				: FTInputBindings::WasJustPressed(*PC, ftcore::InputAction::TargetPrev) ? -1 : 0;
			if (Dir != 0)
			{
				Picker.step(Dir);
				ShowPicker(Director);
			}
		}
	}
	// After a link: where the pawn stands, once it has landed on the step's start.
	if (ArrivalWait >= 0.f)
	{
		ArrivalWait -= DeltaSeconds;
		if (ArrivalWait < 0.f && Arriving >= 0)
		{
			const ftcore::MapLink& K = Links.links[static_cast<size_t>(Arriving)];
			const FString Map = CurrentMap();
			double X = 0.0, Y = 0.0, Z = 0.0;
			const bool bAt = PlanPoint(Map, PawnAt, X, Y, Z);
			const double D = bAt ? FMath::Sqrt(FMath::Square(X - K.to.at.x) + FMath::Square(Y - K.to.at.y)) : -1.0;
			if (FT::ToFString(K.to.map) == Map)
			{
				UE_LOG(LogForgottenThird, Display, TEXT("Door: arrived on %s at the start of %s (%.1f m from it)."), *Map, *FT::ToFString(K.id), D);
			}
			else
			{
				UE_LOG(LogForgottenThird, Error, TEXT("Door: %s led to %s, but this map is %s."), *FT::ToFString(K.id), *FT::ToFString(K.to.map), *Map);
			}
			Arriving = -1;
		}
	}
	// -LinkTest: walk-free use of the next listed link, once the step's pawn has settled.
	if (TestWait >= 0.f && TestNext < TestLinks.Num())
	{
		TestWait -= DeltaSeconds;
		if (TestWait < 0.f)
		{
			const int32 I = Links.findLink(FT::ToUtf8(TestLinks[TestNext]));
			const ftcore::MapLink& K = Links.links[static_cast<size_t>(I)];
			if (Picker.isOpen())
			{
				// A ride: step the cursor to the listed stop, then ride.
				for (size_t N = 0; N < Picker.count() && static_cast<int32>(Picker.stop(Picker.cursor())) != I; ++N)
				{
					Picker.step(1);
				}
				++TestNext;
				TryUse(Director, PawnAt);
				return;
			}
			if (FT::ToFString(K.fromMap) != CurrentMap())
			{
				UE_LOG(LogForgottenThird, Error, TEXT("Links: test link %s starts on %s, not on %s; the test run stops."), *TestLinks[TestNext],
					*FT::ToFString(K.fromMap), *CurrentMap());
				TestLinks.Reset();
				return;
			}
			// Stand at the link's point (plan to engine with this map's side), then press.
			ftcore::MapInfo Info;
			const UFTGameInstance* GI = Cast<UFTGameInstance>(GetGameInstance());
			ftcore::mapInfo(Links, GI->GetWorlds(), K.fromMap, Info);
			const ftcore::EngineStart At = ftcore::planStartToEngine(ftcore::PlanStart{K.at[0], K.at[1], K.at[2], 0.0}, Info.side);
			const bool bRide = K.kind == ftcore::MapLinkKind::Platform;
			if (!bRide)
			{
				++TestNext;
			}
			else if (TestNext + 1 < TestLinks.Num())
			{
				++TestNext; // the next listed link is the stop to ride to
				TestWait = 0.2f;
			}
			TryUse(Director, FVector(At.x, At.y, At.z));
		}
	}
}

void UFTMapLinkSubsystem::FieldStepBegan(AFTExploreDirector& Director)
{
	LayWorldStates();
	if (!HasLinks())
	{
		return;
	}
	if (Arriving >= 0)
	{
		ArrivalWait = kLinkTestDelay - 0.5f; // measured before a test run's next press
	}
	if (TestNext < TestLinks.Num())
	{
		TestWait = kLinkTestDelay;
	}
	Picker.close();
	(void)Director;
}
