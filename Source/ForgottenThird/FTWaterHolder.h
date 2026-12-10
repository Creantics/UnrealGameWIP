#pragma once

// The water of a map built with no world entry (OR:74071 B): FTBuildMassingWorld -Boxes= with grey water rows, canal
// rows or -Sea, and no -World, places one of these in place of a director. It holds only what UFTWaterSubsystem reads
// from a director (its bodies and its ways out) and the swim cells' walk-mesh nulls as components; it plays nothing: no
// objectives, step hosts, followers or HUD read it, so a map without a world entry plays as it did, with its water.
// A map with -World keeps its water on the director, as before.

#include "CoreMinimal.h"
#include "FTWaterSubsystem.h"
#include "GameFramework/Actor.h"

#include "FTWaterHolder.generated.h"

UCLASS()
class FORGOTTENTHIRD_API AFTWaterHolder : public AActor
{
	GENERATED_BODY()

public:
	AFTWaterHolder();

	// The map's water bodies, in the engine's frame, metres (FFTWaterBodyRow, as the director's). Filled by the builder.
	UPROPERTY()
	TArray<FFTWaterBodyRow> WaterBodies;
	// The ways out of the water, in the engine's frame. Filled by the builder.
	UPROPERTY()
	TArray<FFTWaterExitRow> WaterExits;
};
