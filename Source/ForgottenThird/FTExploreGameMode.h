#pragma once

// Game mode of the exploration demo map: AFTExploreCharacter as the pawn, AFTExploreHUD for the
// objectives and prompts, and no story on play (AFTExploreDirector in the level runs the demo).

#include "CoreMinimal.h"

#include "FTGameMode.h"

#include "FTExploreGameMode.generated.h"

UCLASS()
class FORGOTTENTHIRD_API AFTExploreGameMode : public AFTGameMode
{
	GENERATED_BODY()

public:
	AFTExploreGameMode();

	virtual void StartPlay() override;

private:
	// Spawns an AFTExploreDirector for the carried story step when the map holds none (ftcore::storyDirectorNeeded).
	void SpawnStoryDirector();
	// A world's grey map opened bare with a world boot switch gets a director for that world (ftcore::bareMapDirectorNeeded).
	void SpawnBareMapDirector(bool bStepLive, int32 Directors);
};
