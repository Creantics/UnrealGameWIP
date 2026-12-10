#include "FTWaterHolder.h"

#include "Components/SceneComponent.h"

AFTWaterHolder::AFTWaterHolder()
{
	PrimaryActorTick.bCanEverTick = false;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}
