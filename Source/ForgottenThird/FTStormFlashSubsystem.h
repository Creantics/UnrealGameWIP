#pragma once

// The storm's flash, lit inside the cloud (ftcore::stormFlashLight): no light is placed, so nothing under the cloud deck
// takes the flash. Each frame it writes the flash's seven inputs in MPC_Env (FTScene::EnvFlashParameters), which the
// cloud material turns into a glow inside the cloud (Env/Clouds.ush, FTEnvCloudFlash): its luminance at the centre
// (the level x StormSpec::flashCloudLum), its colour (flashKelvin), its centre across the deck and the glow's half,
// tenth and end as distances across the deck at the flash's distance from the camera.
//
// -StormFlash=<x,y,z>: a still's flash, held at its peak (or at -StormFlashLevel=<0..1>), centred at that point (plan
//   frame, metres; the square's side from -WorldEyeSide=, 1000 by default, as the eye shot reads its points). z gives
//   only the distance from the camera, so the glow's size; the glow runs through the layer's whole depth.
// -Storm=<0..1>: a live storm at that rain intensity (ftcore::stormStep, seeded by -StormSeed=, 1 by default): each
//   strike sits at its distance and bearing from the camera (bearing 0 = the plan's north, clockwise),
//   StormSpec::flashBaseM over the camera. Off under -Weather=dry.
// -StormFlashLum=<luminance> sets the glow at a full flash's centre (StormSpec::flashCloudLum otherwise).
// The "Reduce flashes" setting and a special's hold (SetHeld) go to the rule.
//
// Needs MPC_Env and M_Env_Clouds built with the flash inputs (FTBuildEnvMaterials); without them it logs so once and
// does nothing. The glow shows only where the look has a cloud layer with cover (the look's cloud lines).
// Not here: thunder's sound, the bolt, and keeping the flash out of exposure metering (it holds while the look pins
// exposure, min = max EV).
//
// Logs once: "StormFlash: pinned at (x, y) engine cm, level L, glow G, K K, half H m, tenth T m, end E m at D m from the
// camera" (at the first tick with a camera) or "StormFlash: live at rain R, seed S".

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Tickable.h"

#include "ftcore/Storm.h"

#include "FTStormFlashSubsystem.generated.h"

class UMaterialParameterCollectionInstance;

UCLASS()
class FORGOTTENTHIRD_API UFTStormFlashSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickable() const override { return bActive; }

	// A special move's cinematic holds the storm: no flash while held (ftcore::stormStep's held).
	void SetHeld(bool bHold) { bHeld = bHold; }

private:
	// Writes the seven inputs; skips the write when nothing moved (between flashes the glow stays 0 at no cost).
	void WriteFlash(const FVector& At, const ftcore::StormFlashLight& L);
	bool ReduceFlashes() const;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialParameterCollectionInstance> Params;

	ftcore::StormSpec Spec;
	ftcore::StormState State;
	ftcore::StormEvents Events;
	float Written[7] = {-1.f, -1.f, -1.f, -1.f, -1.f, -1.f, -1.f};
	FName Names[7]; // the seven inputs' names (FTScene::EnvFlashParameters), made once at begin play, not per write
	FVector PinnedAt = FVector::ZeroVector; // cm
	FVector StrikeAt = FVector::ZeroVector; // cm: the last live strike's centre
	float PinnedLevel = 1.f;
	float Rain = 0.f;
	bool bActive = false;
	bool bPinned = false;
	bool bHeld = false;
	bool bLogged = false;
};
