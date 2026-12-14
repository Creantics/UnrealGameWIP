#include "FTMapLinkSubsystem.h"
#include "Animation/AnimSequence.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "TimerManager.h"

#include "ForgottenThird.h"
#include "FTExploreDirector.h"
#include "FTGameInstance.h"
#include "FTInputBindings.h"
#include "FTMeshFacing.h"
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

bool UFTMapLinkSubsystem::LinksFolder(FString& OutFolder, bool& bOutProjectFolder)
{
	FString Switch;
	const bool bSwitch = FParse::Value(FCommandLine::Get(), TEXT("-Links="), Switch);
	Switch = Switch.TrimQuotes();
	const FString Own = FPaths::Combine(FPaths::ProjectDir(), FT::ToFString(ftcore::kMapLinksDefaultDir));
	const ftcore::MapLinksFrom From = ftcore::mapLinksFrom(bSwitch, FT::ToUtf8(Switch), FPaths::DirectoryExists(Own));
	bOutProjectFolder = From == ftcore::MapLinksFrom::ProjectFolder;
	OutFolder.Reset();
	if (From == ftcore::MapLinksFrom::None)
	{
		return false;
	}
	OutFolder = bOutProjectFolder ? Own : (FPaths::IsRelative(Switch) ? FPaths::Combine(FPaths::ProjectDir(), Switch) : Switch);
	return true;
}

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
	bool bProjectFolder = false;
	if (!LinksFolder(Folder, bProjectFolder))
	{
		UE_LOG(LogForgottenThird, Display, TEXT("Links: no -Links= and no %s folder under the project; no links, world states, shops, crowds or scene places."),
			*FT::ToFString(ftcore::kMapLinksDefaultDir));
		return;
	}
	if (bProjectFolder)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("Links: no -Links=; reading the project's own folder %s."), *Folder);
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
	LoadShops(Folder);
	LoadCrowd(Folder);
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

// Every object type, every hit on the way down the probe's line: whether the probe's instance (its component and
// index) is one, with the count of bodies met.
static bool ProbeMeetsInstance(const UWorld& World, const FFTWorldStateProbe& Probe, int32& Bodies, FVector& Where)
{
	TArray<FHitResult> Hits;
	World.LineTraceMultiByObjectType(Hits, Probe.TraceFrom, Probe.TraceTo, FCollisionObjectQueryParams(FCollisionObjectQueryParams::AllObjects),
		FCollisionQueryParams(FName(TEXT("FTWorldStateProbe")), true));
	Bodies = Hits.Num();
	const UInstancedStaticMeshComponent* Ism = Probe.Ism.Get();
	const FHitResult* Own = Hits.FindByPredicate([Ism, &Probe](const FHitResult& H) { return Ism && H.GetComponent() == Ism && H.Item == Probe.Item; });
	Where = Own ? FVector(Own->ImpactPoint) : Probe.TraceFrom;
	return Own != nullptr;
}

void UFTMapLinkSubsystem::CheckHiddenInstances()
{
	const UWorld* World = GetWorld();
	for (const FFTWorldStateProbe& Probe : HiddenProbes)
	{
		const UInstancedStaticMeshComponent* Ism = Probe.Ism.Get();
		if (!World || !Ism)
		{
			continue;
		}
		// The same trace as the control before the hide: the hidden instance's own body must not be met now.
		int32 Bodies = 0;
		FVector Where;
		const bool bMetAfter = ProbeMeetsInstance(*World, Probe, Bodies, Where);
		switch (ftcore::worldStateProbeCall(Probe.bMetBefore, bMetAfter))
		{
		case ftcore::WorldStateProbeCall::Stays:
			UE_LOG(LogForgottenThird, Error, TEXT("WorldState: %s: a hidden instance still blocks a trace at (%.0f, %.0f, %.0f) cm: its collision was not dropped."),
				*Probe.State, Where.X, Where.Y, Where.Z);
			break;
		case ftcore::WorldStateProbeCall::Gone:
			UE_LOG(LogForgottenThird, Display, TEXT("WorldState: %s: a hidden instance's collision is gone: a trace down through it at (%.0f, %.0f) cm meets %d bodies, none of it (the control before the hide met it)."),
				*Probe.State, Probe.TraceFrom.X, Probe.TraceFrom.Y, Bodies);
			break;
		case ftcore::WorldStateProbeCall::Untold:
			UE_LOG(LogForgottenThird, Error, TEXT("WorldState: %s: a hidden instance's collision can't be told: the control trace at (%.0f, %.0f) cm never met it before the hide, and meets %d bodies now."),
				*Probe.State, Probe.TraceFrom.X, Probe.TraceFrom.Y, Bodies);
			break;
		}
	}
	HiddenProbes.Reset();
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
	HiddenProbes.Reset();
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
	// -WorldStateHoldTest=<state> (test-only): that state holds on its map whatever its flag or scene says, for a light start
	// of a map whose story state the start cannot reach.
	FString HoldTest;
#if !UE_BUILD_SHIPPING
	FParse::Value(FCommandLine::Get(), TEXT("WorldStateHoldTest="), HoldTest);
#endif
	TArray<UInstancedStaticMeshComponent*> Instanced; // per holder, at the map's start only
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
		int32 Added = 0, AddRows = 0, HideRows = 0, Hidden = 0, Kept = 0, HiddenInstances = 0;
		const bool bHoldTest = !HoldTest.IsEmpty() && HoldTest == State;
		if (bHoldTest)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("WorldState: -WorldStateHoldTest: %s is made to hold on %s (a test start)."), *State, *Map);
		}
		// The state's condition as its first row writes it (its other rows test the same flag or scene, some negated).
		const ftcore::MapFlagState Holds = bHoldTest ? ftcore::MapFlagState::Set : ftcore::worldStateHolds(First.when, Read);
		for (const ftcore::WorldStateBox& B : States.boxes)
		{
			if (B.state != First.state || B.map != MapName)
			{
				continue;
			}
			const ftcore::MapFlagState Now = bHoldTest ? ftcore::MapFlagState::Set : ftcore::worldStateHolds(B.when, Read);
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
			// Hide: each built piece whose centre lies inside, if it is no larger than the volume (never the ground)
			// (ftcore::worldStatePieceCall): placed meshes, and each instance of a cell's instanced meshes (the grey maps
			// draw most boxes and room pieces as instances on a cell holder).
			const double Centre[3] = {E.x, E.y, E.z};
			const int32 HiddenBefore = Hidden;
			const int32 KeptBefore = Kept;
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
				const ftcore::WorldStatePieceCall Call = ftcore::worldStatePieceCall(Centre, E.yaw, B.size, Point, Extent.GetMax());
				if (Call == ftcore::WorldStatePieceCall::Kept)
				{
					++Kept;
				}
				else if (Call == ftcore::WorldStatePieceCall::Hide)
				{
					Piece->SetActorHiddenInGame(true);
					Piece->SetActorEnableCollision(false);
					++Hidden;
				}
			}
			// An instance is hidden by a zero scale, teleported: the draw goes, and the engine drops its collision body
			// (FInstancedMeshComponentBodies::UpdateTransform terms a body whose scale is nearly zero). Indices stay.
			for (TActorIterator<AActor> It(World); It; ++It)
			{
				AActor* Holder = *It;
				if (Holder->ActorHasTag(kStateTag) || Holder->IsHidden())
				{
					continue;
				}
				Holder->GetComponents<UInstancedStaticMeshComponent>(Instanced);
				for (UInstancedStaticMeshComponent* Ism : Instanced)
				{
					const UStaticMesh* PieceMesh = Ism ? Ism->GetStaticMesh() : nullptr;
					if (!PieceMesh || !Ism->IsVisible())
					{
						continue;
					}
					const FBox Local = PieceMesh->GetBoundingBox();
					for (int32 K = 0; K < Ism->GetInstanceCount(); ++K)
					{
						FTransform At;
						if (!Ism->GetInstanceTransform(K, At, true))
						{
							continue;
						}
						const FVector S = At.GetScale3D();
						const double Scale[3] = {S.X, S.Y, S.Z};
						if (ftcore::worldStateInstanceHidden(Scale))
						{
							continue;
						}
						const FBox Box = Local.TransformBy(At);
						const FVector Origin = Box.GetCenter();
						const double Point[3] = {Origin.X, Origin.Y, Origin.Z};
						const ftcore::WorldStatePieceCall Call = ftcore::worldStatePieceCall(Centre, E.yaw, B.size, Point, Box.GetExtent().GetMax());
						if (Call == ftcore::WorldStatePieceCall::Kept)
						{
							++Kept;
						}
						else if (Call == ftcore::WorldStatePieceCall::Hide)
						{
							FFTWorldStateProbe Probe;
							const bool bProbe = HiddenInstances == 0;
							if (bProbe)
							{
								// Down through the piece, from a little over its top to a little under its middle: first
								// the control, while it still stands, which must meet it (its component and index).
								Probe.Ism = Ism;
								Probe.TraceFrom = FVector(Origin.X, Origin.Y, Box.Max.Z + 10.0);
								Probe.TraceTo = FVector(Origin.X, Origin.Y, Origin.Z - 1.0);
								Probe.Item = K;
								Probe.State = State;
								int32 Bodies = 0;
								FVector Where;
								Probe.bMetBefore = ProbeMeetsInstance(*World, Probe, Bodies, Where);
								if (Probe.bMetBefore)
								{
									UE_LOG(LogForgottenThird, Display, TEXT("WorldState: %s: before the hide, a trace down through the instance at (%.0f, %.0f) cm meets it (%s index %d) at %.0f cm, %d bodies in all."),
										*State, Probe.TraceFrom.X, Probe.TraceFrom.Y, *Ism->GetName(), K, Where.Z, Bodies);
								}
								else
								{
									UE_LOG(LogForgottenThird, Warning, TEXT("WorldState: %s: before the hide, a trace down through the instance at (%.0f, %.0f) cm does not meet it (%s index %d; %d bodies met)."),
										*State, Probe.TraceFrom.X, Probe.TraceFrom.Y, *Ism->GetName(), K, Bodies);
								}
							}
							At.SetScale3D(FVector::ZeroVector);
							Ism->UpdateInstanceTransform(K, At, true, true, true);
							if (bProbe)
							{
								HiddenProbes.Add(Probe);
							}
							++Hidden;
							++HiddenInstances;
						}
					}
				}
			}
			if (Hidden == HiddenBefore && Kept == KeptBefore)
			{
				// A state that holds must change the map: a hide volume over nothing is a fault in its row or in the map.
				UE_LOG(LogForgottenThird, Error, TEXT("WorldState: %s holds on %s, but its hide volume at (%.1f, %.1f, %.1f) m, %.1f x %.1f x %.1f m, holds no map piece's centre; it hides nothing."),
					*State, *Map, B.at[0], B.at[1], B.at[2], B.size[0], B.size[1], B.size[2]);
			}
		}
		const FString When = !First.when.flag.empty() ? FT::ToFString(First.when.flag) : TEXT("@") + FT::ToFString(First.when.scene);
		const TCHAR* Said = Holds == ftcore::MapFlagState::Set ? TEXT("holds") : Holds == ftcore::MapFlagState::Unset ? TEXT("does not hold")
			: TEXT("can't be told (the map as built)");
		UE_LOG(LogForgottenThird, Display, TEXT("WorldState: %s on %s %s (%s%s): %d of %d boxes shown, %d map pieces hidden by %d volumes (%d of them instances)%s."), *State,
			*Map, bHoldTest ? TEXT("holds (-WorldStateHoldTest)") : Said, First.when.negate ? TEXT("!") : TEXT(""), *When, Added, AddRows, Hidden, HideRows,
			HiddenInstances, Kept > 0 ? *FString::Printf(TEXT(" (%d larger pieces kept)"), Kept) : TEXT(""));
	}
	if (!HiddenProbes.IsEmpty())
	{
		FTimerHandle Check;
		World->GetTimerManager().SetTimer(Check, FTimerDelegate::CreateUObject(this, &UFTMapLinkSubsystem::CheckHiddenInstances), 0.5f, false);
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

bool UFTMapLinkSubsystem::PlaceFor(const FString& Scene, int32 Beat, int32 Step, FString& OutMap, FVector& OutAt, float& OutYaw, FString& OutWorld, float& OutRing)
{
	const UFTGameInstance* GI = Cast<UFTGameInstance>(GetGameInstance());
	const ftcore::MapScenePlace* Row = GI ? ftcore::mapScenePlaceRow(Table(), FT::ToUtf8(Scene), Beat, Step) : nullptr;
	const ftcore::MapPlace* Place = Row ? &Row->place : nullptr;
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
	OutRing = static_cast<float>(Row->ring);
	return true;
}

bool UFTMapLinkSubsystem::NextPlaceFor(const FString& Scene, int32 Beat, int32 Step, FVector& OutAt)
{
	const UFTGameInstance* GI = Cast<UFTGameInstance>(GetGameInstance());
	if (!GI)
	{
		return false;
	}
	const FString Map = CurrentMap();
	const ftcore::MapPlace* Place = ftcore::mapNextScenePlace(Table(), FT::ToUtf8(Scene), Beat, Step, FT::ToUtf8(Map));
	ftcore::MapInfo Info;
	if (!Place || !ftcore::mapInfo(Links, GI->GetWorlds(), Place->map, Info) || Info.world < 0)
	{
		return false;
	}
	const ftcore::EngineStart E = ftcore::planStartToEngine(Place->at, Info.side);
	OutAt = FVector(E.x, E.y, E.z);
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
	Carry.StartRing = 0.f; // a door's far side is no places row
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
	// The shop takes the press first: a deal on its open screen, or opening it within reach of its counter.
	if (ShopView.isOpen())
	{
		DealShop(Director);
		return true;
	}
	if (!Picker.isOpen() && ShopInReach(PawnAt))
	{
		OpenShop(Director);
		return true;
	}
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
	TickShop(Director, PawnAt, DeltaSeconds);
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
	LayCrowd();
	ShopStepBegan();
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

void UFTMapLinkSubsystem::LoadShops(const FString& Folder)
{
	bShopTest = FParse::Param(FCommandLine::Get(), TEXT("ShopTest"));
	ShopPlaces = ftcore::ShopPlaceTable{};
	std::string PlacesText;
	if (!ReadTable(Folder, TEXT("shop_places.csv"), PlacesText) || PlacesText.empty())
	{
		if (bShopTest)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("Shop: -ShopTest, but %s has no shop_places.csv; no shop opens."), *Folder);
		}
		return;
	}
	const UFTGameInstance* GI = Cast<UFTGameInstance>(GetGameInstance());
	std::string Error;
	ftcore::ShopPlaceTable Read;
	if (!GI || !ftcore::importShopPlaces(PlacesText, GI->GetWorlds(), Read, &Error))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("Shop: %s's shop_places.csv refused; no shop opens: %s"), *Folder, *FT::ToFString(Error));
		return;
	}
	// The prices and the stock lists, from the game's own data.
	FString ItemsText, StockText;
	const FString ItemsFile = FPaths::Combine(FPaths::ProjectDir(), TEXT("Data/Battle/items.json"));
	const FString StockFile = FPaths::Combine(FPaths::ProjectDir(), TEXT("Data/Battle/shops.json"));
	if (!FFileHelper::LoadFileToString(ItemsText, *ItemsFile) || !ftcore::importItemTable(FT::ToUtf8(ItemsText), ShopItems, &Error))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("Shop: no usable %s; no shop opens: %s"), *ItemsFile, *FT::ToFString(Error));
		return;
	}
	if (!FFileHelper::LoadFileToString(StockText, *StockFile))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("Shop: couldn't read %s; no shop opens."), *StockFile);
		return;
	}
	ShopStockJson = FT::ToUtf8(StockText);
	// Each shop's stock is read now too, so a bad list shows at load, not at the counter.
	for (const ftcore::ShopPlace& P : Read.places)
	{
		ftcore::ShopStock Check;
		if (!ftcore::importWorldShopStock(ShopStockJson, ShopItems, P.world, Check, &Error))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("Shop: %s refused for %s's shop; no shop opens: %s"), *StockFile, *FT::ToFString(P.world),
				*FT::ToFString(Error));
			return;
		}
	}
	ShopPlaces = std::move(Read);
	UE_LOG(LogForgottenThird, Display, TEXT("Shop: loaded %d shop places from %s (%d items priced)%s."), static_cast<int32>(ShopPlaces.places.size()),
		*Folder, static_cast<int32>(ShopItems.size()), bShopTest ? TEXT("; a -ShopTest run") : TEXT(""));
}

void UFTMapLinkSubsystem::ShopStepBegan()
{
	Table(); // loads the tables (the shops with them) on first use
	ShopView.close();
	bShopHint = false;
	ShopTestWait = -1.f;
	ShopHere = -1;
	UWorld* World = GetWorld();
	if (ShopPlaces.empty() || !World)
	{
		return;
	}
	const FString Map = CurrentMap();
	const int32 Here = ftcore::shopPlaceOnMap(ShopPlaces, FT::ToUtf8(Map));
	if (Here < 0)
	{
		return;
	}
	const ftcore::ShopPlace& P = ShopPlaces.places[static_cast<size_t>(Here)];
	const UFTGameInstance* GI = Cast<UFTGameInstance>(GetGameInstance());
	ftcore::MapInfo Info;
	if (!GI || !ftcore::mapInfo(Links, GI->GetWorlds(), P.map, Info) || Info.side <= 0.0)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("Shop: %s's shop is on %s, which has no plan side (not a world's map nor in link_maps); no shop here."),
			*FT::ToFString(P.world), *Map);
		return;
	}
	std::string Error;
	if (!ftcore::importWorldShopStock(ShopStockJson, ShopItems, P.world, ShopStockHere, &Error))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("Shop: %s's stock refused; no shop here: %s"), *FT::ToFString(P.world), *FT::ToFString(Error));
		return;
	}
	ShopHere = Here;
	ShopWorld = World;
	const ftcore::EngineStart E = ftcore::planStartToEngine(ftcore::PlanStart{P.at[0], P.at[1], P.at[2], P.yaw}, Info.side);
	ShopAt = FVector(E.x, E.y, E.z);
	// The marker: a small grey block head-high over the counter spot, with no collision (the built shopfront is the
	// shop; the block only shows where to stand). One per map: a second field step on the same map keeps it.
	if (!ShopMarker.IsValid() || ShopMarker->GetWorld() != World)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AStaticMeshActor* Marker = World->SpawnActor<AStaticMeshActor>(ShopAt + FVector(0.0, 0.0, 220.0), FRotator(0.0, E.yaw, 0.0), Params);
		UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		if (Marker && Cube)
		{
			UStaticMeshComponent* Mesh = Marker->GetStaticMeshComponent();
			Mesh->SetMobility(EComponentMobility::Movable);
			Mesh->SetStaticMesh(Cube);
			Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Marker->SetActorScale3D(FVector(0.3, 0.3, 0.3)); // the cube is 1 m
			Marker->Tags.Add(FName(TEXT("FTShopMarker")));
			ShopMarker = Marker;
		}
	}
	FString Ids;
	for (size_t I = 0; I < ShopStockHere.size(); ++I)
	{
		Ids += (I ? TEXT(", ") : TEXT("")) + FT::ToFString(ShopStockHere[I].view());
	}
	UE_LOG(LogForgottenThird, Display, TEXT("Shop: %s's shop on %s at (%.2f, %.2f, %.2f) m, yaw %.1f; %d items stocked: %s."), *FT::ToFString(P.world),
		*Map, P.at[0], P.at[1], P.at[2], P.yaw, static_cast<int32>(ShopStockHere.size()), *Ids);
	if (bShopTest && !ShopTestedWorlds.Contains(FT::ToFString(P.world)))
	{
		ShopTestWait = kLinkTestDelay * 0.5f; // before a -LinkTest press, which waits kLinkTestDelay
	}
}

bool UFTMapLinkSubsystem::ShopInReach(const FVector& PawnAt) const
{
	// Engine frame (cm): the plan frame's distances, with no conversion and no allocation per frame.
	return ShopHere >= 0 && ShopWorld.Get() == GetWorld() && FVector::Dist2D(PawnAt, ShopAt) <= ftcore::kShopReach * 100.0
		&& FMath::Abs(PawnAt.Z - ShopAt.Z) <= ftcore::kShopRise * 100.0;
}

void UFTMapLinkSubsystem::OpenShop(AFTExploreDirector& Director)
{
	UFTStorySubsystem* Story = GetGameInstance() ? GetGameInstance()->GetSubsystem<UFTStorySubsystem>() : nullptr;
	if (!Story || ShopHere < 0)
	{
		return;
	}
	const ftcore::PartyProgress& Party = Story->GetParty();
	ShopView.open(ShopStockHere, Party.items, ShopItems);
	bShopHint = false;
	UE_LOG(LogForgottenThird, Display, TEXT("Shop: %s's shop opened (gold %d): %d to buy, %d to sell."),
		*FT::ToFString(ShopPlaces.places[static_cast<size_t>(ShopHere)].world), Party.gold,
		static_cast<int32>(ShopView.countOf(ftcore::ShopRowKind::Buy)), static_cast<int32>(ShopView.countOf(ftcore::ShopRowKind::Sell)));
	ShowShop(Director);
}

void UFTMapLinkSubsystem::ShowShop(AFTExploreDirector& Director)
{
	const UFTStorySubsystem* Story = GetGameInstance() ? GetGameInstance()->GetSubsystem<UFTStorySubsystem>() : nullptr;
	FString Text = FString::Printf(TEXT("Shop  (%d gold)"), Story ? Story->GetParty().gold : 0);
	for (size_t I = 0; I < ShopView.count(); ++I)
	{
		const ftcore::ShopRow& R = ShopView.row(I);
		const TCHAR* RowMark = I == ShopView.cursor() ? TEXT("> ") : TEXT("");
		if (R.kind == ftcore::ShopRowKind::Leave)
		{
			Text += FString::Printf(TEXT("    %sLeave"), RowMark);
			continue;
		}
		Text += FString::Printf(TEXT("    %s%s %s %d"), RowMark, R.kind == ftcore::ShopRowKind::Buy ? TEXT("Buy") : TEXT("Sell"),
			*FT::ToFString(R.id.view()), R.price);
	}
	Director.ShowNotice(Text);
}

ftcore::ShopDeal UFTMapLinkSubsystem::DealShop(AFTExploreDirector& Director)
{
	UFTStorySubsystem* Story = GetGameInstance() ? GetGameInstance()->GetSubsystem<UFTStorySubsystem>() : nullptr;
	if (!Story || ShopHere < 0)
	{
		ShopView.close();
		ShopLastDeal = ftcore::ShopDeal{};
		ShopLastDeal.closed = true;
		return ShopLastDeal;
	}
	const FString World = FT::ToFString(ShopPlaces.places[static_cast<size_t>(ShopHere)].world);
	const ftcore::ShopDeal D = Story->DealAtShop(ShopView, ShopItems, ShopStockHere);
	ShopLastDeal = D;
	if (D.closed)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("Shop: %s's shop closed (gold %d)."), *World, D.goldAfter);
		Director.ShowNotice(FString());
		return D;
	}
	const FString Id = FT::ToFString(D.id.view());
	const bool bBuy = D.kind == ftcore::ShopRowKind::Buy;
	if (D.result == ftcore::ShopResult::Ok)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("Shop: %s 1 %s for %d gold at %s's shop (gold %d -> %d; %d carried)."), bBuy ? TEXT("bought") : TEXT("sold"),
			*Id, D.price, *World, D.goldBefore, D.goldAfter, Story->GetParty().items.count(D.id.view()));
	}
	else
	{
		UE_LOG(LogForgottenThird, Display, TEXT("Shop: %s 1 %s at %s's shop refused: %s (gold %d)."), bBuy ? TEXT("buying") : TEXT("selling"), *Id, *World,
			ANSI_TO_TCHAR(ftcore::shopResultName(D.result)), D.goldAfter);
	}
	ShowShop(Director);
	return D;
}

void UFTMapLinkSubsystem::TickShop(AFTExploreDirector& Director, const FVector& PawnAt, float DeltaSeconds)
{
	if (ShopHere < 0)
	{
		return;
	}
	const bool bIn = ShopInReach(PawnAt);
	if (ShopView.isOpen())
	{
		if (!bIn)
		{
			ShopView.close();
			UE_LOG(LogForgottenThird, Display, TEXT("Shop: walked away; the shop screen closed."));
			Director.ShowNotice(FString());
		}
		else if (const APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
		{
			const int32 Dir = FTInputBindings::WasJustPressed(*PC, ftcore::InputAction::TargetNext) ? 1
				: FTInputBindings::WasJustPressed(*PC, ftcore::InputAction::TargetPrev) ? -1 : 0;
			if (Dir != 0)
			{
				ShopView.step(Dir);
				ShowShop(Director);
			}
		}
	}
	else if (bIn != bShopHint)
	{
		bShopHint = bIn;
		Director.ShowNotice(bIn ? FString(TEXT("Shop: Interact to trade")) : FString());
	}
	if (ShopTestWait >= 0.f)
	{
		ShopTestWait -= DeltaSeconds;
		if (ShopTestWait < 0.f)
		{
			RunShopTest(Director);
		}
	}
}

void UFTMapLinkSubsystem::RunShopTest(AFTExploreDirector& Director)
{
	const UFTStorySubsystem* Story = GetGameInstance() ? GetGameInstance()->GetSubsystem<UFTStorySubsystem>() : nullptr;
	if (!Story || ShopHere < 0)
	{
		return;
	}
	const ftcore::ShopPlace& P = ShopPlaces.places[static_cast<size_t>(ShopHere)];
	const FString World = FT::ToFString(P.world);
	// Every press goes through TryUse at the counter's spot (as -LinkTest presses at a link's point); the lead stays
	// where it stands, so the next frame's reach test would close the screen: the whole try runs in this frame.
	UE_LOG(LogForgottenThird, Display, TEXT("Shop: test at %s's shop on %s: presses Interact at its counter's spot (walk-free; the lead is not moved)."),
		*World, *FT::ToFString(P.map));
	TryUse(Director, ShopAt);
	if (!ShopView.isOpen())
	{
		UE_LOG(LogForgottenThird, Error, TEXT("Shop: test: Interact at %s's counter opened no shop."), *World);
		return;
	}
	// The first item the gold covers; with none, the first stocked item, which is refused.
	const int32 Gold = Story->GetParty().gold;
	ftcore::ItemId Pick;
	for (size_t I = 0; I < ShopView.count(); ++I)
	{
		const ftcore::ShopRow& R = ShopView.row(I);
		if (R.kind == ftcore::ShopRowKind::Buy && R.price <= Gold)
		{
			Pick = R.id;
			break;
		}
	}
	bool bBought = false, bSold = false;
	if (Pick.empty())
	{
		UE_LOG(LogForgottenThird, Display, TEXT("Shop: test: %d gold covers no item here; the first stocked item is tried."), Gold);
		ShopView.seek(ftcore::ShopRowKind::Buy, std::string_view());
		TryUse(Director, ShopAt);
	}
	else
	{
		ShopView.seek(ftcore::ShopRowKind::Buy, Pick.view());
		TryUse(Director, ShopAt);
		bBought = ShopLastDeal.kind == ftcore::ShopRowKind::Buy && ShopLastDeal.result == ftcore::ShopResult::Ok;
		if (bBought && ShopView.seek(ftcore::ShopRowKind::Sell, Pick.view()))
		{
			TryUse(Director, ShopAt);
			bSold = ShopLastDeal.kind == ftcore::ShopRowKind::Sell && ShopLastDeal.result == ftcore::ShopResult::Ok;
		}
	}
	ShopView.seek(ftcore::ShopRowKind::Leave, std::string_view());
	TryUse(Director, ShopAt);
	if (bBought && bSold)
	{
		ShopTestedWorlds.Add(World);
	}
	UE_LOG(LogForgottenThird, Display, TEXT("Shop: test at %s's shop done: %s."), *World,
		bBought && bSold ? TEXT("bought and sold back") : TEXT("no buy and sell went through; tried again on this world's next field step here"));
}

void UFTMapLinkSubsystem::LoadCrowd(const FString& Folder)
{
	std::string Text;
	if (!ReadTable(Folder, TEXT("crowd_places.csv"), Text) || Text.empty())
	{
		return; // no stand-ins: the grey worlds stand empty, as before
	}
	const UFTGameInstance* GI = Cast<UFTGameInstance>(GetGameInstance());
	std::string Error;
	if (!GI || !ftcore::importCrowdPlaces(Text, GI->GetWorlds(), CrowdPlaces, &Error))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("Crowd: %s's crowd_places.csv refused; no stand-ins: %s"), *Folder, *FT::ToFString(Error));
		CrowdPlaces = ftcore::CrowdPlaceTable{};
		return;
	}
	if (!ftcore::checkCrowdUntil(CrowdPlaces, States, &Error))
	{
		// A stand-in whose state is missing stays for good (crowdPlaceGone says Unknown): said once here.
		UE_LOG(LogForgottenThird, Warning, TEXT("Crowd: %s: %s; those stand-ins never go."), *Folder, *FT::ToFString(Error));
	}
	UE_LOG(LogForgottenThird, Display, TEXT("Crowd: loaded %d stand-in places from %s."), static_cast<int32>(CrowdPlaces.places.size()), *Folder);
}

void UFTMapLinkSubsystem::LayCrowd()
{
	Table(); // loads the tables (the crowd with them) on first use
	UWorld* World = GetWorld();
	if (CrowdPlaces.empty() || !World || CrowdLaidIn.Get() == World)
	{
		return;
	}
	CrowdLaidIn = World;
	const FString Map = CurrentMap();
	const FTCHARToUTF8 MapUtf8(*Map);
	const std::string_view MapName(MapUtf8.Get(), static_cast<size_t>(MapUtf8.Length()));
	const int32 Rows = ftcore::crowdPlacesOnMap(CrowdPlaces, MapName);
	if (Rows == 0)
	{
		return;
	}
	const UFTGameInstance* GI = Cast<UFTGameInstance>(GetGameInstance());
	ftcore::MapInfo Info;
	if (!GI || !ftcore::mapInfo(Links, GI->GetWorlds(), MapName, Info))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("Crowd: %s has %d stand-in rows but no plan side (not a world's map nor in link_maps); none stood."), *Map, Rows);
		return;
	}
	ftcore::WorldStateRead Read;
	Read.flags = Flags();
	Read.sceneReached = &UFTMapLinkSubsystem::ReadSceneReached;
	Read.sceneCtx = GI->GetSubsystem<UFTStorySubsystem>();
	// The figure: the test human idling where it loads, else a grey post a person's size.
	USkeletalMesh* Skin = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/TestHuman/test_human/SkeletalMeshes/test_human"));
	UAnimSequence* Idle = Skin ? LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Characters/TestHuman/test_human/SkeletalMeshes/test_humanidle")) : nullptr;
	UStaticMesh* Post = Skin ? nullptr : LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	const double SkinYaw = Skin ? FTMeshFacing::FacingYaw(*Skin) : 0.0;
	static const FName kCrowdTag(TEXT("FTCrowdStandIn"));
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	int32 Stood = 0, Gone = 0, Failed = 0;
	FString GoneWith;
	for (const ftcore::CrowdPlace& P : CrowdPlaces.places)
	{
		if (P.map != MapName)
		{
			continue;
		}
		if (ftcore::crowdPlaceGone(P, States, Read) == ftcore::MapFlagState::Set)
		{
			++Gone;
			const FString State = FT::ToFString(P.until);
			if (!GoneWith.Contains(State))
			{
				GoneWith += (GoneWith.IsEmpty() ? TEXT("") : TEXT(", ")) + State;
			}
			continue;
		}
		const ftcore::EngineStart E = ftcore::planStartToEngine(ftcore::PlanStart{P.at[0], P.at[1], P.at[2], P.yaw}, Info.side);
		AActor* Figure = nullptr;
		if (Skin)
		{
			ASkeletalMeshActor* Body = World->SpawnActor<ASkeletalMeshActor>(FVector(E.x, E.y, E.z), FRotator(0.0, E.yaw + SkinYaw, 0.0), Params);
			if (Body)
			{
				USkeletalMeshComponent* C = Body->GetSkeletalMeshComponent();
				C->SetMobility(EComponentMobility::Movable);
				C->SetSkeletalMesh(Skin);
				if (Idle)
				{
					C->SetAnimationMode(EAnimationMode::AnimationSingleNode);
					C->PlayAnimation(Idle, true);
				}
				Figure = Body;
			}
		}
		else if (Post)
		{
			AStaticMeshActor* Box = World->SpawnActor<AStaticMeshActor>(FVector(E.x, E.y, E.z + 87.5), FRotator(0.0, E.yaw, 0.0), Params);
			if (Box)
			{
				UStaticMeshComponent* Mesh = Box->GetStaticMeshComponent();
				Mesh->SetMobility(EComponentMobility::Movable);
				Mesh->SetStaticMesh(Post);
				Box->SetActorScale3D(FVector(0.5, 0.5, 1.75)); // the cylinder is 1 m across and 1 m tall, its pivot at the middle
				Figure = Box;
			}
		}
		if (!Figure)
		{
			++Failed;
			continue;
		}
		Figure->SetActorEnableCollision(false); // stand-ins: nobody walks into them, nor do they block a route
		Figure->Tags.Add(kCrowdTag);
		++Stood;
	}
	UE_LOG(LogForgottenThird, Display, TEXT("Crowd: %d stand-ins on %s (%d rows; %d gone with their state%s%s; %s)."), Stood, *Map, Rows, Gone,
		GoneWith.IsEmpty() ? TEXT("") : TEXT(" "), *GoneWith, Failed > 0 ? *FString::Printf(TEXT("%d failed to spawn"), Failed)
		: Skin ? TEXT("the test human") : TEXT("grey posts"));
}

int32 UFTMapLinkSubsystem::WorldIndexOfCurrentMap()
{
	Table(); // the link maps load with the tables
	const UFTGameInstance* GI = Cast<UFTGameInstance>(GetGameInstance());
	if (!GI)
	{
		return -1;
	}
	const FString Map = CurrentMap();
	const FTCHARToUTF8 MapUtf8(*Map);
	const std::string_view MapName(MapUtf8.Get(), static_cast<size_t>(MapUtf8.Length()));
	ftcore::MapInfo Info;
	if (ftcore::mapInfo(Links, GI->GetWorlds(), MapName, Info))
	{
		return Info.world;
	}
	return GI->GetWorlds().findWorld(MapName);
}
