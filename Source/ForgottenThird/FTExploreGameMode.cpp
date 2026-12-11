#include "FTExploreGameMode.h"

#include "EngineUtils.h"

#include "ForgottenThird.h"
#include "FTExploreCharacter.h"
#include "FTExploreDirector.h"
#include "FTExploreHUD.h"
#include "FTGameInstance.h"
#include "FTPartyVan.h"
#include "FTText.h"

#include "ftcore/SceneStart.h"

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
	Director->FinishSpawning(FTransform(FVector(0.0, 0.0, 200.0)));
	UE_LOG(LogForgottenThird, Display, TEXT("World %s: this map has no explore director; one was spawned for the step at %s beat %d."), *Carry.World,
		*Carry.Scene, Carry.Beat);
}
