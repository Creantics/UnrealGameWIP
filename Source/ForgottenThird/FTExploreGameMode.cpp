#include "FTExploreGameMode.h"

#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"

#include "ForgottenThird.h"
#include "FTExploreCharacter.h"
#include "FTExploreDirector.h"
#include "FTExploreHUD.h"
#include "FTGameInstance.h"
#include "FTMapLinkSubsystem.h"
#include "FTPartyVan.h"
#include "FTText.h"

#include "ftcore/MapLinks.h"
#include "ftcore/SceneStart.h"
#include "ftcore/WorldLayout.h"

AFTExploreGameMode::AFTExploreGameMode()
{
	DefaultPawnClass = AFTExploreCharacter::StaticClass();
	HUDClass = AFTExploreHUD::StaticClass();
	bHostsStory = false;
}

void AFTExploreGameMode::StartPlay()
{
	// Skips AFTGameMode::StartPlay on purpose, as AFTBattleGameMode does: no story here.
	AGameModeBase::StartPlay();
	if (FParse::Param(FCommandLine::Get(), TEXT("VanCourse")))
	{
		AFTPartyVan::SpawnCourse(GetWorld());
	}
	SpawnStoryDirector();
}

void AFTExploreGameMode::SpawnStoryDirector()
{
	// A map built from a world's plan without -World (a grey map) holds no explore director, so its field and in-world
	// arena steps would have no host. One is spawned for the carried step's world; a map with its own keeps it.
	UWorld* World = GetWorld();
	const UFTGameInstance* GI = World ? World->GetGameInstance<UFTGameInstance>() : nullptr;
	if (!GI)
	{
		return;
	}
	const FFTStoryCarry& Carry = GI->StoryCarry;
	int32 Directors = 0;
	for (TActorIterator<AFTExploreDirector> It(World); It; ++It)
	{
		++Directors;
	}
	if (!ftcore::storyDirectorNeeded(Carry.bValid, Carry.bDone, FT::ToUtf8(Carry.World), Directors))
	{
		SpawnBareMapDirector(Carry.bValid && !Carry.bDone, Directors);
		return;
	}
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Spawn.bDeferConstruction = true;
	AFTExploreDirector* Director = World->SpawnActor<AFTExploreDirector>(FVector(0.0, 0.0, 200.0), FRotator::ZeroRotator, Spawn);
	if (!Director)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("World %s: this map has no explore director and one could not be spawned; the step has no host."), *Carry.World);
		return;
	}
	Director->WorldId = Carry.World;
	// A grey map is built in the plan frame: the spawned director carries its side, set before FinishSpawning (which reads
	// the world's boot switches), so plan points land where the build put them.
	const ftcore::SpawnedPlanSide StepSide = ftcore::spawnedDirectorPlanSide(GI->GetWorlds(),
		GI->GetWorlds().findWorld(FT::ToUtf8(Carry.World)), FT::ToUtf8(UGameplayStatics::GetCurrentLevelName(World, true)));
	Director->PlanSide = static_cast<float>(StepSide.side);
	Director->FinishSpawning(FTransform(FVector(0.0, 0.0, 200.0)));
	UE_LOG(LogForgottenThird, Display, TEXT("World %s: this map has no explore director; one was spawned for the step at %s beat %d."), *Carry.World,
		*Carry.Scene, Carry.Beat);
	UE_LOG(LogForgottenThird, Display, TEXT("World %s: the spawned director's plan side: %.0f m (%s)."), *Carry.World, StepSide.side,
		UTF8_TO_TCHAR(StepSide.source));
}

void AFTExploreGameMode::SpawnBareMapDirector(bool bStepLive, int32 Directors)
{
	// A world's grey map opened bare (no story step) for a world boot switch: its director reads the switch
	// (-WorldStartAt, -WorldDistrict, -WorldAutoPlay in BeginWorld). Without one, nothing on the map reads them.
	// Also a bare map opened for -OptionalFights, whose director runs the sweep (FTExploreDirector BeginPlay, bOptionalRun).
	UWorld* World = GetWorld();
	const UFTGameInstance* GI = World ? World->GetGameInstance<UFTGameInstance>() : nullptr;
	if (!GI)
	{
		return;
	}
	FString Unused;
	int32 District = 0;
	const bool bWorldSwitch = FParse::Value(FTBootSwitches(), TEXT("WorldStartAt="), Unused, false)
		|| FParse::Value(FTBootSwitches(), TEXT("WorldDistrict="), District) || FParse::Param(FCommandLine::Get(), TEXT("WorldAutoPlay"));
	const FString MapName = UGameplayStatics::GetCurrentLevelName(World, true);
	const ftcore::WorldTable& Worlds = GI->GetWorlds();
	const int32 Index = Worlds.findWorld(FT::ToUtf8(MapName));
	// An optional-fight sweep (-OptionalFights) gets one too: on a world's map, or on a small map whose row in the links'
	// maps table puts it in a world (a standalone arena map). The links are read only for that, so every other bare launch
	// stays as it was, and a live step keeps SpawnStoryDirector's rule above (the door route in play).
	const bool bOptionalFights = FParse::Param(FCommandLine::Get(), TEXT("OptionalFights"));
	int32 LinkWorld = -1;
	if (bOptionalFights && Index < 0 && !bStepLive && Directors == 0)
	{
		UFTMapLinkSubsystem* MapLinks = GI->GetSubsystem<UFTMapLinkSubsystem>();
		ftcore::MapInfo Info;
		if (MapLinks && ftcore::mapInfo(MapLinks->Table(), Worlds, FT::ToUtf8(MapName), Info))
		{
			LinkWorld = Info.world;
		}
	}
	const int32 WorldIndex = ftcore::bareMapDirectorWorld(bStepLive, Index, LinkWorld, bWorldSwitch, bOptionalFights, Directors);
	if (WorldIndex < 0 || static_cast<size_t>(WorldIndex) >= Worlds.worlds.size())
	{
		return;
	}
	const bool bForSwitch = ftcore::bareMapDirectorNeeded(bStepLive, Index, bWorldSwitch, Directors);
	const FString WorldId = FT::ToFString(Worlds.worlds[static_cast<size_t>(WorldIndex)].id);
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Spawn.bDeferConstruction = true;
	AFTExploreDirector* Director = World->SpawnActor<AFTExploreDirector>(FVector(0.0, 0.0, 200.0), FRotator::ZeroRotator, Spawn);
	if (!Director)
	{
		if (bForSwitch)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("World %s: a bare grey map with a world boot switch, and no director could be spawned; the switch is not read."),
				*WorldId);
		}
		else
		{
			UE_LOG(LogForgottenThird, Error, TEXT("World %s: a bare map (%s) for -OptionalFights, and no director could be spawned; no optional fight is run."),
				*WorldId, *MapName);
		}
		return;
	}
	Director->WorldId = WorldId;
	// The map's plan frame, before FinishSpawning reads -WorldStartAt with it, set as the step's spawn above sets it
	// (spawnedDirectorPlanSide of its world and this map: a world's grey map its side, any other map engine metres).
	const ftcore::SpawnedPlanSide BareSide = ftcore::spawnedDirectorPlanSide(Worlds, WorldIndex, FT::ToUtf8(MapName));
	Director->PlanSide = static_cast<float>(BareSide.side);
	Director->FinishSpawning(FTransform(FVector(0.0, 0.0, 200.0)));
	if (bForSwitch)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("World %s: a bare grey map (%s); a director was spawned for its world boot switches."), *WorldId, *MapName);
	}
	else
	{
		UE_LOG(LogForgottenThird, Display, TEXT("World %s: a bare map (%s) opened for -OptionalFights; a director was spawned for its optional fights (its world from %s)."),
			*WorldId, *MapName, Index >= 0 ? TEXT("the world table") : TEXT("the links' maps table"));
	}
	UE_LOG(LogForgottenThird, Display, TEXT("World %s: the spawned director's plan side: %.0f m (%s)."), *WorldId, BareSide.side,
		UTF8_TO_TCHAR(BareSide.source));
}
