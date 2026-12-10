#include "FTStormFlashSubsystem.h"

#include "FTSceneLook.h"
#include "FTSettingsSubsystem.h"
#include "ForgottenThird.h"

#include "Camera/PlayerCameraManager.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"

#include "ftcore/MassingPlan.h"

#include <cmath>

namespace
{
bool ParsePlanPoint(const TCHAR* Switches, const TCHAR* Key, double& X, double& Y, double& Z)
{
	FString Text;
	if (!FParse::Value(Switches, Key, Text, false))
	{
		return false;
	}
	TArray<FString> Parts;
	Text.ParseIntoArray(Parts, TEXT(","));
	if (Parts.Num() != 3)
	{
		return false;
	}
	X = FCString::Atod(*Parts[0]);
	Y = FCString::Atod(*Parts[1]);
	Z = FCString::Atod(*Parts[2]);
	return FMath::IsFinite(X) && FMath::IsFinite(Y) && FMath::IsFinite(Z);
}
} // namespace

bool UFTStormFlashSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	if (!World || (World->WorldType != EWorldType::Game && World->WorldType != EWorldType::PIE) || !Super::ShouldCreateSubsystem(Outer))
	{
		return false;
	}
	const TCHAR* Switches = FTLookSwitches();
	FString Text;
	return FParse::Value(Switches, TEXT("StormFlash="), Text, false) || FParse::Value(Switches, TEXT("Storm="), Text, false);
}

void UFTStormFlashSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	const TCHAR* Switches = FTLookSwitches();
	float Lum = 0.f;
	if (FParse::Value(Switches, TEXT("StormFlashLum="), Lum) && FMath::IsFinite(Lum) && Lum >= 0.f)
	{
		Spec.flashCloudLum = Lum;
	}
	double X = 0.0, Y = 0.0, Z = 0.0;
	if (ParsePlanPoint(Switches, TEXT("StormFlash="), X, Y, Z))
	{
		double Side = 1000.0;
		FParse::Value(Switches, TEXT("WorldEyeSide="), Side);
		const ftcore::MassingVec At = ftcore::massingEnginePoint(Side, X, Y, Z);
		PinnedAt = FVector(At.x, At.y, At.z) * 100.0;
		FParse::Value(Switches, TEXT("StormFlashLevel="), PinnedLevel);
		PinnedLevel = FMath::IsFinite(PinnedLevel) ? FMath::Clamp(PinnedLevel, 0.f, 1.f) : 1.f;
		bPinned = true;
	}
	else if (FParse::Value(Switches, TEXT("Storm="), Rain) && FMath::IsFinite(Rain) && Rain > 0.f && !FTWeatherDry())
	{
		Rain = FMath::Clamp(Rain, 0.f, 1.f);
		int32 Seed = 1;
		FParse::Value(Switches, TEXT("StormSeed="), Seed);
		State = ftcore::stormStart(static_cast<uint32>(Seed));
		UE_LOG(LogForgottenThird, Display, TEXT("StormFlash: live at rain %.2f, seed %d"), Rain, Seed);
	}
	else
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("StormFlash: -StormFlash= is not x,y,z and -Storm= is not over 0 (or -Weather=dry): no flash."));
		return;
	}

	const FString Path = FString(FTScene::EnvCollection) + TEXT(".") + FPackageName::GetShortName(FTScene::EnvCollection);
	UMaterialParameterCollection* Env = LoadObject<UMaterialParameterCollection>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
	static_assert(UE_ARRAY_COUNT(FTScene::EnvFlashParameters) == UE_ARRAY_COUNT(Names), "one name per flash input");
	int32 Missing = 0;
	for (int32 I = 0; I < static_cast<int32>(UE_ARRAY_COUNT(Names)); ++I)
	{
		Names[I] = FName(FTScene::EnvFlashParameters[I].Name);
		Missing += (Env && Env->GetScalarParameterByName(Names[I])) ? 0 : 1;
	}
	Params = (Env && Missing == 0) ? InWorld.GetParameterCollectionInstance(Env) : nullptr;
	if (!Params)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("StormFlash: %s %s: no flash. Build it with FTBuildEnvMaterials."),
			FTScene::EnvCollection, Env ? *FString::Printf(TEXT("lacks %d of the 7 flash inputs"), Missing) : TEXT("is missing"));
		return;
	}
	bActive = true;
}

bool UFTStormFlashSubsystem::ReduceFlashes() const
{
	const UWorld* World = GetWorld();
	const UGameInstance* GI = World ? World->GetGameInstance() : nullptr;
	const UFTSettingsSubsystem* Settings = GI ? GI->GetSubsystem<UFTSettingsSubsystem>() : nullptr;
	return Settings && Settings->Get().reduceFlashes;
}

void UFTStormFlashSubsystem::WriteFlash(const FVector& At, const ftcore::StormFlashLight& L)
{
	if (!Params)
	{
		return;
	}
	const bool bOn = L.luminance > 0.f && L.noneM > 0.f;
	float V[7];
	V[FTScene::EnvFlashLum] = bOn ? L.luminance : 0.f;
	V[FTScene::EnvFlashKelvin] = L.kelvin;
	V[FTScene::EnvFlashXCm] = static_cast<float>(At.X);
	V[FTScene::EnvFlashYCm] = static_cast<float>(At.Y);
	V[FTScene::EnvFlashHalfCm] = L.halfM * 100.f;
	V[FTScene::EnvFlashTenthCm] = L.tenthM * 100.f;
	V[FTScene::EnvFlashNoneCm] = L.noneM * 100.f;
	// Dark: only the luminance matters, so the rest stay as they were.
	const int32 Count = bOn ? 7 : 1;
	for (int32 I = 0; I < Count; ++I)
	{
		if (V[I] != Written[I])
		{
			Params->SetScalarParameterValue(Names[I], V[I]);
			Written[I] = V[I];
		}
	}
}

void UFTStormFlashSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	UWorld* World = GetWorld();
	const APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	if (!PC || !PC->PlayerCameraManager)
	{
		return;
	}
	const FVector Eye = PC->PlayerCameraManager->GetCameraLocation();
	const bool bReduce = ReduceFlashes();

	if (bPinned)
	{
		// A still's flash: the level held, the glow's size from the centre's distance to the camera.
		const float DistM = static_cast<float>(FVector::Dist(Eye, PinnedAt) / 100.0);
		ftcore::StormFlashLight L;
		L.level = bHeld ? 0.f : PinnedLevel;
		L.luminance = L.level * (FMath::IsFinite(Spec.flashCloudLum) ? FMath::Max(Spec.flashCloudLum, 0.f) : 0.f);
		L.kelvin = Spec.flashKelvin;
		L.halfM = ftcore::stormFlashReachM(Spec.flashHalfDeg, DistM);
		L.tenthM = ftcore::stormFlashReachM(Spec.flashTenthDeg, DistM);
		L.noneM = ftcore::stormFlashReachM(Spec.flashNoneDeg, DistM);
		WriteFlash(PinnedAt, L);
		if (!bLogged)
		{
			bLogged = true;
			UE_LOG(LogForgottenThird, Display, TEXT("StormFlash: pinned at (%.0f, %.0f) engine cm, level %.2f, glow %.2f, %.0f K, half %.1f m, tenth %.1f m, end %.1f m at %.1f m from the camera"),
				PinnedAt.X, PinnedAt.Y, L.level, L.luminance, L.kelvin, L.halfM, L.tenthM, L.noneM, DistM);
		}
		return;
	}

	ftcore::stormStep(Spec, State, DeltaTime, Rain, bHeld, Events);
	if (Events.strikeCount > 0)
	{
		// The step's last strike places the glow: its distance and bearing from the camera, in the deck's base.
		const ftcore::StormStrike& K = Events.strikes[Events.strikeCount - 1];
		const double B = FMath::DegreesToRadians(static_cast<double>(K.bearingDeg));
		StrikeAt = Eye + FVector(std::sin(B), -std::cos(B), 0.0) * (static_cast<double>(K.distanceM) * 100.0) +
			FVector(0.0, 0.0, static_cast<double>(Spec.flashBaseM) * 100.0);
	}
	const float DistM = static_cast<float>(FVector::Dist(Eye, StrikeAt) / 100.0);
	WriteFlash(StrikeAt, ftcore::stormFlashLight(Spec, State, bReduce, bHeld, DistM));
}

TStatId UFTStormFlashSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UFTStormFlashSubsystem, STATGROUP_Tickables);
}
