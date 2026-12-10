#include "FTWorldEyeShotSubsystem.h"

#include "FTExploreCharacter.h"

#include "Animation/SkeletalMeshActor.h"
#include "Camera/CameraActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Camera/CameraComponent.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Components/LightComponent.h"
#include "Components/LocalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Components/StaticMeshComponent.h"
#include "DynamicRHI.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "FTCharacterFillSubsystem.h"
#include "FTLampPoolSubsystem.h"
#include "FTLookSubsystem.h"
#include "FTNightLightData.h"
#include "FTNightLook.h"
#include "FTSceneLook.h"
#include "FTWorldClockSubsystem.h"
#include "FTWorldWaveSubsystem.h"
#include "ForgottenThird.h"
#include "GameFramework/HUD.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "ShaderCompiler.h"
#include "UnrealClient.h"

#include "ftcore/DeleteGuard.h"
#include "ftcore/LookTable.h"
#include "ftcore/MassingPlan.h"

namespace
{
// How long the saved still may take to reach the disk, in ticks.
constexpr int32 kPendingTicks = 6000;

// ftcore::stillDeleteAllowed: a named .png file, a full path strictly under Root (the first still's own folder), with no
// dot segment. Logged with its verdict, as the commandlets log theirs.
bool StillDeleteAllowed(const FString& Path, const FString& Root)
{
	const bool bAllowed = ftcore::stillDeleteAllowed(std::string_view(TCHAR_TO_UTF8(*Path)), std::string_view(TCHAR_TO_UTF8(*Root)));
	UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: delete '%s' (root '%s'): guard %s."), *Path, *Root,
		bAllowed ? TEXT("allowed") : TEXT("refused"));
	return bAllowed;
}

// "x,y,z" as three numbers, or false.
bool ParseTriple(const TCHAR* Key, double& X, double& Y, double& Z)
{
	FString Text;
	if (!FParse::Value(FCommandLine::Get(), Key, Text, false))
	{
		return false;
	}
	TArray<FString> Parts;
	Text.ParseIntoArray(Parts, TEXT(","));
	if (Parts.Num() != 3 || !Parts[0].IsNumeric() || !Parts[1].IsNumeric() || !Parts[2].IsNumeric())
	{
		return false;
	}
	X = FCString::Atod(*Parts[0]);
	Y = FCString::Atod(*Parts[1]);
	Z = FCString::Atod(*Parts[2]);
	return true;
}
} // namespace

bool UFTWorldEyeShotSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	FTDemoBootNoteWorld(Outer); // this world's boot row, not the last one's (see ForgottenThird.h)
	FString Shot;
	// Through the look switches' gate: no still, so none of the -WorldEye* readers below, in Shipping.
	return World && World->WorldType == EWorldType::Game && FParse::Value(FTLookSwitches(), TEXT("WorldEyeShot="), Shot) &&
		!Shot.IsEmpty() && Super::ShouldCreateSubsystem(Outer);
}

void UFTWorldEyeShotSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	FParse::Value(FCommandLine::Get(), TEXT("WorldEyeShot="), File);
	if (File.IsEmpty())
	{
		// The subsystem is made from the look switches (the command line, then the map's boot row), but the still's file
		// comes from the command line alone: a shot named only in a boot row has no file to write or clear.
		UE_LOG(LogForgottenThird, Error, TEXT("WorldEyeShot: -WorldEyeShot=<file> must be on the command line; no still."));
		Finish(1);
		return;
	}
	// The still's own folder is the root every still delete is judged against. A relative still, one at a drive's top or
	// anything but a named .png ends the run here, before any delete (the old still must go for the new one to prove itself).
	StillRoot = FPaths::GetPath(File);
	if (!StillDeleteAllowed(File, StillRoot))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("WorldEyeShot: -WorldEyeShot=%s must be a full path to a .png file in a folder below a drive's top; no still."), *File);
		Finish(1);
		return;
	}
	double EyeX = 0.0, EyeY = 0.0, EyeZ = 0.0, AtX = 0.0, AtY = 0.0, AtZ = 0.0;
	if (!ParseTriple(TEXT("WorldEye="), EyeX, EyeY, EyeZ) || !ParseTriple(TEXT("WorldEyeAt="), AtX, AtY, AtZ))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("WorldEyeShot: -WorldEye=<x,y,z> and -WorldEyeAt=<x,y,z> are both needed."));
		Finish(1);
		return;
	}
	double Side = 1000.0;
	double Lens = 35.0;
	FParse::Value(FCommandLine::Get(), TEXT("WorldEyeSide="), Side);
	FParse::Value(FCommandLine::Get(), TEXT("WorldEyeLens="), Lens);
	FParse::Value(FCommandLine::Get(), TEXT("WorldEyeDelay="), Delay);
	FParse::Value(FCommandLine::Get(), TEXT("WorldEyeGpuMs="), GpuFrames);
	if (!FParse::Value(FCommandLine::Get(), TEXT("WorldEyeSize="), Size) || Size.IsEmpty())
	{
		Size = TEXT("2560x1440");
	}
	if (Lens <= 0.0 || Side <= 0.0)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("WorldEyeShot: -WorldEyeLens and -WorldEyeSide must be above 0."));
		Finish(1);
		return;
	}
	const ftcore::MassingVec EyeM = ftcore::massingEnginePoint(Side, EyeX, EyeY, EyeZ);
	const ftcore::MassingVec AtM = ftcore::massingEnginePoint(Side, AtX, AtY, AtZ);
	const FVector From(EyeM.x * 100.0, EyeM.y * 100.0, EyeM.z * 100.0);
	const FVector To(AtM.x * 100.0, AtM.y * 100.0, AtM.z * 100.0);
	const FRotator Facing = (To - From).Rotation();
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	// The vista camera standard: a cine camera on a full-frame (36 x 24 mm) filmback when any of -WorldEyeFocal,
	// -WorldEyeFocus or -WorldEyeAperture is given; else the plain camera as before.
	double Focal = 0.0, Aperture = 0.0, Blur = 0.5;
	FString Focus;
	const bool bFocal = FParse::Value(FCommandLine::Get(), TEXT("WorldEyeFocal="), Focal);
	const bool bFocus = FParse::Value(FCommandLine::Get(), TEXT("WorldEyeFocus="), Focus) && !Focus.IsEmpty();
	const bool bAperture = FParse::Value(FCommandLine::Get(), TEXT("WorldEyeAperture="), Aperture);
	FParse::Value(FCommandLine::Get(), TEXT("WorldEyeBlur="), Blur);
	const bool bCine = bFocal || bFocus || bAperture;
	if (bCine)
	{
		Lens = bFocal ? Focal : 50.0;
		if (Lens < 35.0 || Lens > 135.0)
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("WorldEyeShot: -WorldEyeFocal=%.1f is outside the standard's 35 to 135 mm; clamped."), Lens);
			Lens = FMath::Clamp(Lens, 35.0, 135.0);
		}
		Aperture = bAperture ? FMath::Clamp(Aperture, 1.2, 22.0) : 4.8;
	}
	Eye = bCine ? InWorld.SpawnActor<ACineCameraActor>(From, Facing, Spawn) : InWorld.SpawnActor<ACameraActor>(From, Facing, Spawn);
	if (!Eye)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("WorldEyeShot: the eye's camera could not be spawned."));
		Finish(1);
		return;
	}
	// Horizontal field of view for the lens on a 36 mm-wide frame.
	const double Fov = FMath::RadiansToDegrees(2.0 * FMath::Atan(18.0 / Lens));
	UCameraComponent* Camera = Eye->GetCameraComponent();
	if (UCineCameraComponent* Cine = Cast<UCineCameraComponent>(Camera))
	{
		// Focus: a plan point (x,y,z) measured from the eye, or a distance in metres; default the point looked at.
		double FocusM = FVector::Dist(From, To) / 100.0;
		double FX = 0.0, FY = 0.0, FZ = 0.0;
		if (bFocus && ParseTriple(TEXT("WorldEyeFocus="), FX, FY, FZ))
		{
			const ftcore::MassingVec F = ftcore::massingEnginePoint(Side, FX, FY, FZ);
			FocusM = FVector::Dist(From, FVector(F.x, F.y, F.z) * 100.0) / 100.0;
		}
		else if (bFocus && Focus.IsNumeric())
		{
			FocusM = FCString::Atod(*Focus);
		}
		Cine->Filmback.SensorWidth = 36.f;
		Cine->Filmback.SensorHeight = 24.f;
		Cine->LensSettings.MinFStop = 1.2f;
		Cine->LensSettings.MaxFStop = 22.f;
		Cine->SetCurrentFocalLength(static_cast<float>(Lens));
		Cine->CurrentAperture = static_cast<float>(Aperture);
		Cine->FocusSettings.FocusMethod = ECameraFocusMethod::Manual;
		Cine->FocusSettings.ManualFocusDistance = static_cast<float>(FMath::Max(FocusM, 0.2) * 100.0);
		Cine->PostProcessSettings.bOverride_MotionBlurAmount = true;
		Cine->PostProcessSettings.MotionBlurAmount = static_cast<float>(FMath::Clamp(Blur, 0.0, 1.0));
		Cine->PostProcessBlendWeight = 1.f;
		UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: cine camera, full frame 36 x 24 mm, %.1f mm at f/%.1f, focus %.1f m, motion blur %.2f."),
			Lens, Aperture, FMath::Max(FocusM, 0.2), FMath::Clamp(Blur, 0.0, 1.0));
	}
	else
	{
		Camera->SetFieldOfView(static_cast<float>(Fov));
	}
	Camera->SetConstraintAspectRatio(false);
	double WalkX = 0.0, WalkY = 0.0, WalkZ = 0.0;
	if (ParseTriple(TEXT("WorldEyeWalkTo="), WalkX, WalkY, WalkZ))
	{
		float Speed = 1.4f;
		FParse::Value(FCommandLine::Get(), TEXT("WorldEyeWalkSpeed="), Speed);
		FParse::Value(FCommandLine::Get(), TEXT("WorldEyeWalkFps="), WalkFps);
		FParse::Value(FCommandLine::Get(), TEXT("WorldEyeEvery="), WalkEvery);
		WalkEvery = FMath::Max(WalkEvery, 1);
		const ftcore::MassingVec WalkM = ftcore::massingEnginePoint(Side, WalkX, WalkY, WalkZ);
		WalkFrom = From;
		WalkTo = FVector(WalkM.x * 100.0, WalkM.y * 100.0, WalkM.z * 100.0);
		WalkFrames = FMath::Clamp(FMath::CeilToInt32(FVector::Dist(WalkFrom, WalkTo) / 100.0 / FMath::Max(Speed, 0.05f) * FMath::Max(WalkFps, 1.f)), 1, 3600);
		bWalk = true;
		UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: walk to engine %s at %.2f m/s, %d frames at %.0f a second."), *WalkTo.ToString(), Speed, WalkFrames, WalkFps);
	}
	// -WorldEyeLeadCam: the view stays on the lead's own camera (the eye's camera is not used), turned to
	// -WorldEyeLeadYaw / -WorldEyeLeadPitch (control degrees; a positive pitch looks up, swinging the camera down behind
	// the lead). With -WorldEyeFrames=<n> it saves n frames like a walk, during which the lead walks at -WorldEyeLeadGo=<x,y>
	// (plan frame) and -WorldEyeLeadDip=<pitch>,<from>,<to> eases the pitch to <pitch> at the share <from> of the frames,
	// holds it and eases back by the share <to>.
	bLeadCam = FParse::Param(FCommandLine::Get(), TEXT("WorldEyeLeadCam"));
	// -WorldEyeLeadGo=<x,y> without -WorldEyeLeadCam: the lead walks at the point from -WorldEyeLeadGoEarly=<s> seconds
	// before the wait ends, so the still (and the frame time) catch it moving. -WorldEyeLeadGoJump: held up for a second,
	// it presses jump (the way out of the water at a wall).
	{
		FString Go, GoX, GoY;
		if (FParse::Value(FCommandLine::Get(), TEXT("WorldEyeLeadGo="), Go, false) && Go.Split(TEXT(","), &GoX, &GoY))
		{
			const ftcore::MassingVec GoM = ftcore::massingEnginePoint(Side, FCString::Atod(*GoX), FCString::Atod(*GoY), 0.0);
			LeadGoTo = FVector(GoM.x * 100.0, GoM.y * 100.0, 0.0);
			bLeadGo = true;
		}
		// -WorldEyeLeadRoute=<x,y>;<x,y>...: the walk goes on to each of these in turn.
		FString Route;
		TArray<FString> Stops;
		if (FParse::Value(FCommandLine::Get(), TEXT("WorldEyeLeadRoute="), Route, false) && Route.ParseIntoArray(Stops, TEXT(";")) > 0)
		{
			for (const FString& Stop : Stops)
			{
				FString StopX, StopY;
				if (Stop.Split(TEXT(","), &StopX, &StopY))
				{
					const ftcore::MassingVec StopM = ftcore::massingEnginePoint(Side, FCString::Atod(*StopX), FCString::Atod(*StopY), 0.0);
					LeadRoute.Add(FVector(StopM.x * 100.0, StopM.y * 100.0, 0.0));
				}
			}
		}
		FParse::Value(FCommandLine::Get(), TEXT("WorldEyeLeadGoEarly="), GoEarly);
		bGoJump = FParse::Param(FCommandLine::Get(), TEXT("WorldEyeLeadGoJump"));
	}
#if !UE_BUILD_SHIPPING
	// -WorldEyeExtra=<skeletal mesh>@x,y,z,yaw;...: a skeletal mesh actor stood there (plan frame, metres; the feet at z),
	// in its reference pose with its own materials. A stand-in character for a still: the wave's audit takes it like any
	// other skeletal actor (an enemy behind the front, say). Not in a shipped build.
	{
		FString Extra;
		TArray<FString> Items;
		if (FParse::Value(FCommandLine::Get(), TEXT("WorldEyeExtra="), Extra, false) && Extra.ParseIntoArray(Items, TEXT(";")) > 0)
		{
			for (const FString& Item : Items)
			{
				FString MeshPath, Where;
				TArray<FString> P;
				if (!Item.Split(TEXT("@"), &MeshPath, &Where) || Where.ParseIntoArray(P, TEXT(",")) < 3)
				{
					UE_LOG(LogForgottenThird, Warning, TEXT("WorldEyeShot: -WorldEyeExtra item \"%s\" is not <mesh>@x,y,z[,yaw]; skipped."), *Item);
					continue;
				}
				USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, *MeshPath);
				if (!Mesh)
				{
					UE_LOG(LogForgottenThird, Warning, TEXT("WorldEyeShot: -WorldEyeExtra: no skeletal mesh %s; skipped."), *MeshPath);
					continue;
				}
				const ftcore::MassingVec ExtraM = ftcore::massingEnginePoint(Side, FCString::Atod(*P[0]), FCString::Atod(*P[1]), FCString::Atod(*P[2]));
				const FVector ExtraAt(ExtraM.x * 100.0, ExtraM.y * 100.0, ExtraM.z * 100.0);
				const FRotator Turn(0.0, P.Num() > 3 ? FCString::Atod(*P[3]) : 0.0, 0.0);
				FActorSpawnParameters Params;
				Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				if (ASkeletalMeshActor* Stand = InWorld.SpawnActor<ASkeletalMeshActor>(ExtraAt, Turn, Params))
				{
					Stand->GetSkeletalMeshComponent()->SetSkeletalMesh(Mesh);
					UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: extra %s stood at engine %s, yaw %.1f."), *Mesh->GetName(), *ExtraAt.ToString(), Turn.Yaw);
				}
			}
		}
	}
#endif
	SideM = Side;
	// -WorldEyeList=<file>: more eyes after this one in the same run, one a line as
	// name|eye x,y,z|at x,y,z|lens mm|lead x,y,z or -|go x,y or -|early s  (plan frame; a line starting with # is skipped).
	// Each is shot like the first (the wait, the frame time, the still as <name>.png beside the first), the lead set
	// down where its line says or sent back to where it started.
	{
		FString List;
		TArray<FString> Lines;
		if (FParse::Value(FCommandLine::Get(), TEXT("WorldEyeList="), List) && !List.IsEmpty() && FFileHelper::LoadFileToStringArray(Lines, *List))
		{
			for (const FString& Line : Lines)
			{
				TArray<FString> Cells;
				Line.TrimStartAndEnd().ParseIntoArray(Cells, TEXT("|"), false);
				TArray<FString> E, A, L, G;
				if (Line.TrimStart().StartsWith(TEXT("#")) || Cells.Num() < 4 || Cells[1].ParseIntoArray(E, TEXT(",")) != 3 || Cells[2].ParseIntoArray(A, TEXT(",")) != 3)
				{
					continue;
				}
				FNextEye Next;
				Next.Name = Cells[0].TrimStartAndEnd();
				const ftcore::MassingVec NextEyeM = ftcore::massingEnginePoint(Side, FCString::Atod(*E[0]), FCString::Atod(*E[1]), FCString::Atod(*E[2]));
				const ftcore::MassingVec NextAtM = ftcore::massingEnginePoint(Side, FCString::Atod(*A[0]), FCString::Atod(*A[1]), FCString::Atod(*A[2]));
				Next.From = FVector(NextEyeM.x, NextEyeM.y, NextEyeM.z) * 100.0;
				Next.To = FVector(NextAtM.x, NextAtM.y, NextAtM.z) * 100.0;
				Next.Lens = FMath::Max(FCString::Atod(*Cells[3]), 8.0);
				if (Cells.Num() > 4 && Cells[4].ParseIntoArray(L, TEXT(",")) == 3)
				{
					const ftcore::MassingVec LeadM = ftcore::massingEnginePoint(Side, FCString::Atod(*L[0]), FCString::Atod(*L[1]), FCString::Atod(*L[2]));
					Next.Lead = FVector(LeadM.x, LeadM.y, LeadM.z) * 100.0;
					Next.bLead = true;
				}
				if (Cells.Num() > 5 && Cells[5].ParseIntoArray(G, TEXT(",")) == 2)
				{
					const ftcore::MassingVec GoM = ftcore::massingEnginePoint(Side, FCString::Atod(*G[0]), FCString::Atod(*G[1]), 0.0);
					Next.GoTo = FVector(GoM.x * 100.0, GoM.y * 100.0, 0.0);
					Next.bGo = true;
				}
				Next.GoEarly = Cells.Num() > 6 ? FCString::Atof(*Cells[6]) : 0.f;
				NextEyes.Add(MoveTemp(Next));
			}
			UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: %d more eyes from %s."), NextEyes.Num(), *List);
		}
	}
	if (bLeadCam)
	{
		FParse::Value(FCommandLine::Get(), TEXT("WorldEyeLeadYaw="), LeadYaw);
		FParse::Value(FCommandLine::Get(), TEXT("WorldEyeLeadPitch="), LeadPitch);
		int32 Frames = 0;
		if (FParse::Value(FCommandLine::Get(), TEXT("WorldEyeFrames="), Frames) && Frames > 0)
		{
			FParse::Value(FCommandLine::Get(), TEXT("WorldEyeWalkFps="), WalkFps);
			bWalk = true;
			WalkFrames = FMath::Min(Frames, 3600);
			WalkFrom = WalkTo = From;
		}
		FString Dip;
		TArray<FString> DipParts;
		if (FParse::Value(FCommandLine::Get(), TEXT("WorldEyeLeadDip="), Dip, false) && Dip.ParseIntoArray(DipParts, TEXT(",")) == 3)
		{
			DipPitch = FCString::Atof(*DipParts[0]);
			DipFrom = FCString::Atof(*DipParts[1]);
			DipTo = FCString::Atof(*DipParts[2]);
			bDip = true;
		}
		UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: the lead's own camera, yaw %.1f, pitch %.1f%s%s."), LeadYaw, LeadPitch,
			bDip ? *FString::Printf(TEXT(", dipping to %.1f over %.2f to %.2f of %d frames"), DipPitch, DipFrom, DipTo, WalkFrames) : TEXT(""),
			bLeadGo ? TEXT(", the lead walking") : TEXT(""));
	}
	// The same name again only proves the new still landed once the old one is gone. File passed the still guard above.
	IFileManager::Get().Delete(*File, false, true, true);
	bActive = true;
	// A fixed-step capture holds the world wave's clock from the first frame on (Tick keeps it at -1 until the walk), so a
	// boot wave (-WorldWaveAt) never sees game time and never starts early.
	if (bWalk)
	{
		if (UFTWorldWaveSubsystem* WaveClock = InWorld.GetSubsystem<UFTWorldWaveSubsystem>())
		{
			WaveClock->SetClock(-1.0);
		}
	}
	UE_LOG(LogForgottenThird, Display,
		TEXT("WorldEyeShot: eye (%.2f, %.2f, %.2f) to (%.2f, %.2f, %.2f) in the plan frame, %.1f mm (%.1f degrees across), "
			 "engine eye %s, yaw %.2f, pitch %.2f; %s to %s after %.1f s."),
		EyeX, EyeY, EyeZ, AtX, AtY, AtZ, Lens, Fov, *From.ToString(), Facing.Yaw, Facing.Pitch, *Size, *File, Delay);
}

void UFTWorldEyeShotSubsystem::Tick(float DeltaTime)
{
	if (!bActive)
	{
		return;
	}
	UWorld* World = GetWorld();
	// A fixed-step capture holds the world wave's clock: -1 (no wave yet) until the walk's first frame.
	if (bWalk && WalkFrame == 0)
	{
		if (UFTWorldWaveSubsystem* WaveClock = World ? World->GetSubsystem<UFTWorldWaveSubsystem>() : nullptr)
		{
			WaveClock->SetClock(-1.0);
		}
	}
	APlayerController* Player = World ? World->GetFirstPlayerController() : nullptr;
	if (Player && Eye)
	{
		// Anything that sets the view (the lead's own camera on possession) is overruled until the still is saved.
		if (bLeadCam)
		{
			// The lead's own camera, its control turned as asked (and dipped over a capture's frames).
			float Pitch = LeadPitch;
			if (bDip && WalkFrames > 0)
			{
				const float Share = static_cast<float>(WalkFrame) / static_cast<float>(WalkFrames);
				const float Ease = 0.12f;
				const float In = FMath::SmoothStep(DipFrom, DipFrom + Ease, Share);
				const float Out = FMath::SmoothStep(DipTo - Ease, DipTo, Share);
				Pitch = FMath::Lerp(LeadPitch, DipPitch, In * (1.f - Out));
			}
			Player->SetControlRotation(FRotator(Pitch, LeadYaw, 0.0));
			if (APawn* LeadPawn = Player->GetPawn(); LeadPawn && Player->GetViewTarget() != LeadPawn)
			{
				Player->SetViewTarget(LeadPawn);
			}
		}
		else if (Player->GetViewTarget() != Eye)
		{
			Player->SetViewTarget(Eye);
		}
		// The HUD's canvas would land in the still; the look is what is being judged.
		if (AHUD* Hud = Player->GetHUD())
		{
			Hud->bShowHUD = false;
		}
	}
	if (bShot)
	{
		if (IFileManager::Get().FileExists(*File))
		{
			if (StartNextEye())
			{
				return;
			}
			UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: %s saved; quitting."), *File);
			Finish(0);
		}
		else if (++PendingTicks >= kPendingTicks)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("WorldEyeShot: %s never arrived."), *File);
			Finish(1);
		}
		return;
	}
	// A material still compiling draws as the engine's default: the wait starts over until every shader is in.
	if (GShaderCompilingManager && GShaderCompilingManager->GetNumRemainingJobs() > 0)
	{
		Waited = 0.f;
		return;
	}
	if (!bLookApplied)
	{
		ApplyLook(*World);
		// -WorldEyeLead=<x,y,z>: the lead stands there (plan frame, metres, z its feet) for the still, to judge it in a
		// reflection or against the scene; it is set down a little high and falls to the ground under it.
		double LeadX = 0.0, LeadY = 0.0, LeadZ = 0.0;
		if (APawn* Lead = Player ? Player->GetPawn() : nullptr)
		{
			LeadHome = Lead->GetActorLocation();
			bLeadHome = true;
		}
		if (ParseTriple(TEXT("WorldEyeLead="), LeadX, LeadY, LeadZ))
		{
			double LeadSide = 1000.0;
			FParse::Value(FCommandLine::Get(), TEXT("WorldEyeSide="), LeadSide);
			const ftcore::MassingVec At = ftcore::massingEnginePoint(LeadSide, LeadX, LeadY, LeadZ);
			PlaceLead(FVector(At.x, At.y, At.z) * 100.0 + FVector(0.0, 0.0, 110.0));
		}
		bLookApplied = true;
		Waited = 0.f;
		return;
	}
	Waited += DeltaTime;
	// The lead's walk for a still from the eye: begun a little before the wait ends.
	if (bLeadGo && !bLeadCam && !bGoStarted && Player && Waited >= Delay - GoEarly)
	{
		bGoStarted = true;
		if (AFTExploreCharacter* LeadBody = Cast<AFTExploreCharacter>(Player->GetPawn()))
		{
			LeadBody->BeginLeadGo(LeadGoTo, bGoJump);
			for (const FVector& Stop : LeadRoute)
			{
				LeadBody->AddLeadGo(Stop);
			}
		}
	}
	if (Waited < Delay || !Player)
	{
		return;
	}
	// The GPU's frame time over the settled view; the first frame's sample is a frame behind, so it is skipped.
	if (GpuFrames > 0 && GpuSampled < GpuFrames + 1)
	{
		const double Ms = FPlatformTime::ToMilliseconds64(RHIGetGPUFrameCycles(0));
		if (GpuSampled == 0)
		{
			GpuSamples.Reset(GpuFrames);
		}
		if (GpuSampled > 0)
		{
			GpuSamples.Add(static_cast<float>(Ms));
			GpuSumMs += Ms;
			GpuMinMs = GpuSampled == 1 ? Ms : FMath::Min(GpuMinMs, Ms);
			GpuMaxMs = GpuSampled == 1 ? Ms : FMath::Max(GpuMaxMs, Ms);
		}
		if (++GpuSampled <= GpuFrames)
		{
			return;
		}
		const FIntPoint ViewSize = GEngine && GEngine->GameViewport ? GEngine->GameViewport->Viewport->GetSizeXY() : FIntPoint::ZeroValue;
		UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: GPU %.3f ms a frame on average over %d frames (%.3f to %.3f) at %d x %d for %s."),
			GpuSumMs / GpuFrames, GpuFrames, GpuMinMs, GpuMaxMs, ViewSize.X, ViewSize.Y, *FPaths::GetBaseFilename(File));
		// The spread: one slow frame (a spike) against a view that costs more throughout.
		if (GpuSamples.Num() > 0)
		{
			GpuSamples.Sort();
			const float Median = GpuSamples[GpuSamples.Num() / 2];
			const float P95 = GpuSamples[FMath::Min(GpuSamples.Num() - 1, (GpuSamples.Num() * 95) / 100)];
			int32 Spikes = 0;
			for (const float S : GpuSamples)
			{
				Spikes += S > Median + 2.f ? 1 : 0;
			}
			UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: GPU spread median %.3f ms, p95 %.3f ms, %d frames over median + 2 ms, for %s."),
				Median, P95, Spikes, *FPaths::GetBaseFilename(File));
		}
	}
	// The walk: one step and one frame a tick, then the still from the far end.
	if (bWalk && Eye && WalkFrame < WalkFrames)
	{
		++WalkFrame;
		// The wave clock steps with the frames, not with game time: frame n is (n - 1) / WalkFps seconds in.
		if (UFTWorldWaveSubsystem* WaveClock = World ? World->GetSubsystem<UFTWorldWaveSubsystem>() : nullptr)
		{
			WaveClock->SetClock((WalkFrame - 1) / static_cast<double>(FMath::Max(WalkFps, 1.f)));
		}
		if (WalkFrame == 1)
		{
			// What ties the saved frames to lines logged with the engine's frame.
			UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: walk frame 1 is engine frame %llu."), static_cast<unsigned long long>(GFrameCounter));
		}
		if (WalkFrame == 1 && bLeadGo)
		{
			if (AFTExploreCharacter* LeadBody = Cast<AFTExploreCharacter>(Player->GetPawn()))
			{
				LeadBody->BeginLeadGo(LeadGoTo, bGoJump);
			for (const FVector& Stop : LeadRoute)
			{
				LeadBody->AddLeadGo(Stop);
			}
			}
		}
		Eye->SetActorLocation(FMath::Lerp(WalkFrom, WalkTo, static_cast<double>(WalkFrame) / WalkFrames));
		// -WorldEyeEvery=<n>: only every n-th frame is saved (a long walk at a few frames a second of play).
		if (WalkEvery <= 1 || WalkFrame % WalkEvery == 0)
		{
			FScreenshotRequest::RequestScreenshot(FString::Printf(TEXT("%s_f%04d.png"), *FPaths::ChangeExtension(File, TEXT("")), WalkFrame), false, false);
		}
		return;
	}
	// The game viewport handles HighResShot; the engine's own Exec doesn't.
	UGameViewportClient* Viewport = GEngine ? GEngine->GameViewport.Get() : nullptr;
	if (!Viewport)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("WorldEyeShot: no game viewport to shoot from."));
		Finish(1);
		return;
	}
	// -WorldEyePathTrace=<samples>: a reference still. The path tracer takes the settled view over, one sample a frame
	// with the camera still, and the still is the viewport itself (a HighResShot would restart the samples), so its
	// size is the window's (-ResX, -ResY).
	static int32 PathSamples = -1;
	static int32 PathFrames = 0;
	if (PathSamples < 0)
	{
		PathSamples = 0;
		FParse::Value(FCommandLine::Get(), TEXT("WorldEyePathTrace="), PathSamples);
		if (PathSamples > 0)
		{
			Viewport->EngineShowFlags.SetPathTracing(true);
			Viewport->Exec(World, *FString::Printf(TEXT("r.PathTracing.SamplesPerPixel %d"), PathSamples), *GLog);
			Viewport->Exec(World, TEXT("r.PathTracing.MaxBounces 8"), *GLog);
			UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: path tracing, %d samples a pixel."), PathSamples);
		}
	}
	if (PathSamples > 0)
	{
		// A few frames over the sample count, for the denoiser and the frame the samples finish on.
		if (++PathFrames < PathSamples + 8)
		{
			return;
		}
		FScreenshotRequest::RequestScreenshot(File, false, false);
		UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: path-traced still after %d frames."), PathFrames);
		bShot = true;
		return;
	}
	// Where the wave's front meets the lead's body against the ground under its feet, at the still's own frame.
	if (const UFTWorldWaveSubsystem* Wave = World ? World->GetSubsystem<UFTWorldWaveSubsystem>() : nullptr)
	{
		if (const APawn* LeadPawn = Player->GetPawn())
		{
			Wave->LogBodyBoundary(*LeadPawn);
		}
	}
	if (World)
	{
		LogNearActors(*World);
	}
	// -WorldEyeExecAtShot="cmd;cmd": console commands run on the settled frame of every still (a one-frame diagnostic
	// such as r.LumenScene.DumpStats, which -ExecCmds would fire on the first frame after the map's load).
	{
		FString AtShot;
		if (FParse::Value(FCommandLine::Get(), TEXT("WorldEyeExecAtShot="), AtShot, false) && !AtShot.IsEmpty())
		{
			TArray<FString> Cmds;
			AtShot.TrimQuotes().ParseIntoArray(Cmds, TEXT(";"), true);
			for (const FString& Cmd : Cmds)
			{
				Viewport->Exec(World, *Cmd.TrimStartAndEnd(), *GLog);
				UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: at the shot, ran '%s'."), *Cmd.TrimStartAndEnd());
			}
		}
	}
	// -WorldEyeViewport: the still is the viewport itself, with the temporal filter's history (a HighResShot renders a
	// fresh view with none, so per-frame dither the filter resolves in play shows in it raw); its size is the window's.
	if (FParse::Param(FCommandLine::Get(), TEXT("WorldEyeViewport")))
	{
		FScreenshotRequest::RequestScreenshot(File, false, false);
		UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: viewport still (temporal history kept) after %.1f s settled."), Waited);
		bShot = true;
		return;
	}
	Viewport->Exec(World, *FString::Printf(TEXT("HighResShot %s filename=\"%s\""), *Size, *File), *GLog);
	UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: shooting after %.1f s settled."), Waited);
	bShot = true;
}

void UFTWorldEyeShotSubsystem::LogNearActors(const UWorld& World) const
{
	FString Arg;
	if (!Eye || !FParse::Value(FCommandLine::Get(), TEXT("WorldEyeNear="), Arg, false))
	{
		return;
	}
	TArray<FString> Parts;
	Arg.ParseIntoArray(Parts, TEXT(","));
	const double RangeM = Parts.Num() > 0 ? FCString::Atod(*Parts[0]) : 0.0;
	const int32 MaxShown = Parts.Num() > 1 ? FMath::Max(FCString::Atoi(*Parts[1]), 0) : 40;
	const FString Still = FPaths::GetBaseFilename(File);
	if (!FMath::IsFinite(RangeM) || RangeM <= 0.0)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("WorldEyeShot: near %s: -WorldEyeNear='%s' is not a distance over 0 m; nothing listed."), *Still, *Arg);
		return;
	}
	const FVector From = Eye->GetActorLocation();
	const FVector Axis = Eye->GetActorForwardVector();
	double HalfFovDeg = 30.0;
	if (const UCameraComponent* Camera = Eye->GetCameraComponent())
	{
		const UCineCameraComponent* Cine = Cast<UCineCameraComponent>(Camera);
		HalfFovDeg = 0.5 * (Cine ? static_cast<double>(Cine->GetHorizontalFieldOfView()) : static_cast<double>(Camera->FieldOfView));
	}
	const double RangeSq = FMath::Square(RangeM * 100.0);
	// One piece: a placed mesh (a static mesh component) or one instance of an instanced component, the way the build
	// lays the table's level rows (in the cells' instanced components) and its sloped rows (one actor each).
	struct FNear
	{
		const AActor* Actor;
		const UStaticMeshComponent* Comp;
		int32 Instance; // -1: the component itself
		FTransform Xf;  // the piece's world transform
		FBox Local;     // the mesh's own bounds
		double DistCm;
	};
	TArray<FNear> Near;
	int32 MapActors = 0;
	int32 Pieces = 0;
	const auto Consider = [&](const AActor* Actor, const UStaticMeshComponent* Comp, int32 Instance, const FTransform& Xf)
	{
		++Pieces;
		const FBox Local = Comp->GetStaticMesh()->GetBoundingBox();
		const FBox WorldBox = Local.TransformBy(Xf);
		const double DistSq = WorldBox.ComputeSquaredDistanceToPoint(From);
		if (DistSq <= RangeSq)
		{
			Near.Add({Actor, Comp, Instance, Xf, Local, FMath::Sqrt(DistSq)});
		}
	};
	for (TActorIterator<AActor> It(const_cast<UWorld*>(&World)); It; ++It)
	{
		const AActor* Actor = *It;
		// The map's own actors: LISTSPAWNEDACTORS lists the others (UEngine::HandleListSpawnedActorsCommand skips the
		// net startup actors, those placed in the level).
		if (!Actor || !Actor->IsNetStartupActor() || Actor == Eye)
		{
			continue;
		}
		++MapActors;
		TInlineComponentArray<UStaticMeshComponent*> Comps(Actor);
		for (const UStaticMeshComponent* Comp : Comps)
		{
			if (!Comp || !Comp->GetStaticMesh() || !Comp->IsVisible())
			{
				continue;
			}
			if (const UInstancedStaticMeshComponent* Inst = Cast<UInstancedStaticMeshComponent>(Comp))
			{
				const int32 Count = Inst->GetInstanceCount();
				for (int32 I = 0; I < Count; ++I)
				{
					FTransform Xf;
					if (Inst->GetInstanceTransform(I, Xf, true))
					{
						Consider(Actor, Comp, I, Xf);
					}
				}
			}
			else
			{
				Consider(Actor, Comp, -1, Comp->GetComponentTransform());
			}
		}
	}
	Near.Sort([](const FNear& A, const FNear& B) { return A.DistCm < B.DistCm; });
	const auto PlanOf = [this](const FVector& At) { return FVector(At.X / 100.0 + SideM * 0.5, SideM * 0.5 - At.Y / 100.0, At.Z / 100.0); };
	const int32 Shown = FMath::Min(Near.Num(), MaxShown);
	for (int32 I = 0; I < Shown; ++I)
	{
		const FNear& N = Near[I];
#if WITH_EDITOR
		const FString Label = N.Actor->GetActorLabel();
#else
		const FString Label = N.Actor->GetName();
#endif
		const FString Piece = N.Instance >= 0 ? FString::Printf(TEXT("%s/%s#%d"), *Label, *N.Comp->GetName(), N.Instance) : Label;
		const FVector Centre = N.Xf.TransformPosition(N.Local.GetCenter());
		const FVector PlanCentre = PlanOf(Centre);
		// Along the piece's own axes, in metres; its yaw as the plan reads it (counter-clockwise from east).
		const FVector SizeM = N.Local.GetSize() * N.Xf.GetScale3D().GetAbs() / 100.0;
		const FRotator Rot = N.Xf.Rotator();
		const FVector To = (Centre - From).GetSafeNormal();
		const double OffDeg = To.IsNearlyZero() ? 0.0 : FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(To, Axis), -1.0, 1.0)));
		UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: near %s %d/%d: %s mesh %s at %.2f m, centre (%.2f, %.2f, %.2f) size (%.2f, %.2f, %.2f) rot %.1f (pitch %.1f, roll %.1f) in the plan frame, %.1f degrees off the view's axis, %s"),
			*Still, I + 1, Near.Num(), *Piece, *N.Comp->GetStaticMesh()->GetName(), N.DistCm / 100.0, PlanCentre.X, PlanCentre.Y, PlanCentre.Z,
			SizeM.X, SizeM.Y, SizeM.Z, -Rot.Yaw, Rot.Pitch, Rot.Roll, OffDeg, OffDeg <= HalfFovDeg ? TEXT("in view") : TEXT("out of view"));
	}
	UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: near %s: %d within %.1f m (%d shown) of %d pieces in %d map actors"), *Still, Near.Num(), RangeM,
		Shown, Pieces, MapActors);
}

void UFTWorldEyeShotSubsystem::PlaceLead(const FVector& At)
{
	UWorld* World = GetWorld();
	APlayerController* Player = World ? World->GetFirstPlayerController() : nullptr;
	APawn* Lead = Player ? Player->GetPawn() : nullptr;
	if (!Lead)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("WorldEyeShot: the lead was to be placed but the player has no pawn yet."));
		return;
	}
	if (AFTExploreCharacter* LeadBody = Cast<AFTExploreCharacter>(Lead))
	{
		LeadBody->EndLeadGo();
	}
	const bool bMoved = Lead->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
	UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: lead %s %s at engine %s."), *Lead->GetName(), bMoved ? TEXT("set") : TEXT("NOT set"),
		*Lead->GetActorLocation().ToString());
#if !UE_BUILD_SHIPPING
	// -WorldEyeLeadFace=eye|away: the placed lead turns (yaw only) to face the eye or to face away from it, for a face still
	// or an over-the-shoulder one. The controller turns with him so the pawn keeps the yaw. Not in a shipped build.
	FString Face;
	if (Eye && FParse::Value(FCommandLine::Get(), TEXT("WorldEyeLeadFace="), Face) && (Face == TEXT("eye") || Face == TEXT("away")))
	{
		FVector ToEye = Eye->GetActorLocation() - Lead->GetActorLocation();
		ToEye.Z = 0.0;
		if (!ToEye.IsNearlyZero())
		{
			const FRotator Yaw(0.0, (Face == TEXT("eye") ? ToEye : -ToEye).Rotation().Yaw, 0.0);
			Lead->SetActorRotation(Yaw, ETeleportType::TeleportPhysics);
			Player->SetControlRotation(Yaw);
			UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: lead turned to yaw %.1f (%s the eye)."), Yaw.Yaw,
				Face == TEXT("eye") ? TEXT("facing") : TEXT("away from"));
		}
	}
#endif
}

bool UFTWorldEyeShotSubsystem::StartNextEye()
{
	if (!NextEyes.IsValidIndex(NextEye) || !Eye)
	{
		return false;
	}
	const FNextEye& Next = NextEyes[NextEye++];
	UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: %s saved; next eye %s (%d of %d more)."), *File, *Next.Name, NextEye, NextEyes.Num());
	File = FPaths::Combine(FPaths::GetPath(File), Next.Name + TEXT(".png"));
	if (!StillDeleteAllowed(File, StillRoot))
	{
		// A list name that is empty or climbs out of the first still's folder: the run ends failed, nothing deleted.
		UE_LOG(LogForgottenThird, Error, TEXT("WorldEyeShot: the next eye's still %s is not a named .png under %s; stopping."), *File, *StillRoot);
		Finish(1);
		return true;
	}
	IFileManager::Get().Delete(*File, false, true, true);
	Eye->SetActorLocationAndRotation(Next.From, (Next.To - Next.From).Rotation());
	if (UCameraComponent* Camera = Eye->GetCameraComponent())
	{
		if (UCineCameraComponent* Cine = Cast<UCineCameraComponent>(Camera))
		{
			Cine->SetCurrentFocalLength(static_cast<float>(Next.Lens));
		}
		else
		{
			Camera->SetFieldOfView(static_cast<float>(FMath::RadiansToDegrees(2.0 * FMath::Atan(18.0 / Next.Lens))));
		}
		// Item 5 of the look compile: each listed eye prints its pose and lens as the first eye does, the lens
		// and the degrees read back from the camera itself (not the list's number), so the print proves what was set.
		const UCineCameraComponent* SetCine = Cast<UCineCameraComponent>(Camera);
		const double SetLens = SetCine ? static_cast<double>(SetCine->CurrentFocalLength) : Next.Lens;
		const double SetFov = SetCine ? static_cast<double>(SetCine->GetHorizontalFieldOfView()) : static_cast<double>(Camera->FieldOfView);
		const auto PlanOf = [this](const FVector& At) { return FVector(At.X / 100.0 + SideM * 0.5, SideM * 0.5 - At.Y / 100.0, At.Z / 100.0); };
		const FVector EyePlan = PlanOf(Next.From), AtPlan = PlanOf(Next.To);
		UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: eye %s (%.2f, %.2f, %.2f) to (%.2f, %.2f, %.2f) in the plan frame, %.1f mm (%.1f degrees "
			"across); %s to %s."), *Next.Name, EyePlan.X, EyePlan.Y, EyePlan.Z, AtPlan.X, AtPlan.Y, AtPlan.Z, SetLens, SetFov, *Size, *File);
	}
	if (Next.bLead)
	{
		PlaceLead(Next.Lead + FVector(0.0, 0.0, 110.0));
	}
	else if (bLeadHome)
	{
		PlaceLead(LeadHome);
	}
	bLeadGo = Next.bGo;
	LeadGoTo = Next.GoTo;
	GoEarly = Next.GoEarly;
	bGoStarted = false;
	bShot = false;
	Waited = 0.f;
	PendingTicks = 0;
	GpuSampled = 0;
	GpuSumMs = 0.0;
	GpuSamples.Reset();
	return true;
}

TStatId UFTWorldEyeShotSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UFTWorldEyeShotSubsystem, STATGROUP_Tickables);
}

void UFTWorldEyeShotSubsystem::ApplyLook(UWorld& World)
{
	// A day still of a Solhaven map (or any map given -WorldEyeSunHour) takes the clock's sun at its start hour (or at
	// -WorldEyeSunHour), the one a played day starts with, whatever sun the map was built with; a running clock
	// (-TimeOfDay) keeps its own.
	const UFTWorldClockSubsystem* DayClock = World.GetSubsystem<UFTWorldClockSubsystem>();
	float SunHour = static_cast<float>(ftcore::kWorldClockStartHours);
	bool bSunHour = FParse::Value(FCommandLine::Get(), TEXT("WorldEyeSunHour="), SunHour);
	// -WorldEyeDusk: the evening hour the sun stands at the dusk's peak (FTNightLook.h).
	if (!bSunHour && FParse::Param(FCommandLine::Get(), TEXT("WorldEyeDusk")))
	{
		SunHour = static_cast<float>(ftcore::duskStillHour(FTNight::Dusk(), ftcore::WorldClockSpec{}.latitudeDeg));
		bSunHour = true;
	}
	const FTCHARToUTF8 MapName(*World.GetMapName());
	const bool bSolhaven =
		ftcore::lookWorldForMap(std::string_view(MapName.Get(), static_cast<size_t>(MapName.Length()))) == "solhaven";
	if (!FParse::Param(FCommandLine::Get(), TEXT("WorldEyeNight")) && (bSolhaven || bSunHour) && !(DayClock && DayClock->IsRunning()))
	{
		const FRotator SunAt = FTClock::SunRotation(ftcore::WorldClockSpec{}, SunHour);
		int32 Turned = 0;
		for (TActorIterator<ADirectionalLight> It(&World); It; ++It)
		{
			if (It->ActorHasTag(UFTCharacterFillSubsystem::LightTag))
			{
				continue;
			}
			if (ULightComponent* Light = It->GetLightComponent())
			{
				Light->SetMobility(EComponentMobility::Movable);
				Light->SetWorldRotation(SunAt);
				++Turned;
			}
		}
		UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: day sun at %.2f h (pitch %.1f, yaw %.1f) on %d directional lights."),
			SunHour, SunAt.Pitch, SunAt.Yaw, Turned);
		// A low sun's hour takes the clock's dusk and dimming night too (sky, lens, fill, fog, windows).
		const FTNight::FSkyFrame Sky = FTNight::FrameAt(ftcore::WorldClockSpec{}, SunHour);
		if (bSunHour && (Sky.Dusk.amount > 0.f || Sky.NightAmount > 0.f))
		{
			FTNight::ApplyStill(World, Sky);
		}
	}
	// The ground's wetness on a Solhaven map, as the running clock sets it: the look's own times the night frame's share
	// (dry by day unless the weather wets it, full at night).
	if (bSolhaven)
	{
		const bool bWetNight = FParse::Param(FCommandLine::Get(), TEXT("WorldEyeNight"));
		const UFTLookSubsystem* Look = World.GetSubsystem<UFTLookSubsystem>();
		const FString LookPath = FTScene::LookCollection;
		UMaterialParameterCollection* LookCollection = LoadObject<UMaterialParameterCollection>(
			nullptr, *(LookPath + TEXT(".") + FPackageName::GetShortName(LookPath)), nullptr, LOAD_NoWarn | LOAD_Quiet);
		UMaterialParameterCollectionInstance* LookParams = LookCollection ? World.GetParameterCollectionInstance(LookCollection) : nullptr;
		// -WorldEyeWet=<0..1>: that wetness instead (a wet and a dry proof of one hour).
		const float WetOverride = FTWorldEyeWet();
		const float Wet = WetOverride >= 0.f ? WetOverride
			: Look ? Look->GetLook().wetness * ftcore::nightFrame(FTNight::Look(), bWetNight ? 1.f : 0.f).wetShare : 0.f;
		const bool bWet = Look && LookParams && LookParams->SetScalarParameterValue(TEXT("Wetness"), Wet);
		UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: wetness %.3f %s."), Wet, bWet ? TEXT("written") : TEXT("not written (no look or MPC_Look)"));
		// A day still: no lights, full daylight in the rooms (a dusk hour's and the night's own writes go over this).
		if (!bWetNight && !(DayClock && DayClock->IsRunning()))
		{
			const FTNight::FSkyFrame DaySky = FTNight::FrameAt(ftcore::WorldClockSpec{}, SunHour);
			FTNight::WriteWindowLights(World, DaySky.Lights, DaySky.Daylight);
		}
		// For a still alone (the clock does not run under a still): -WindowParallax=<0..1>, 0 shows every room and shop
		// display case flat; -ShopDayLevel= and -ShopNightLevel=.
		const TCHAR* const Switches[] = {TEXT("WindowParallax="), TEXT("ShopDayLevel="), TEXT("ShopNightLevel=")};
		const TCHAR* const Names[] = {TEXT("Parallax"), TEXT("ShopDayLevel"), TEXT("ShopNightLevel")};
		for (int32 S = 0; S < 3; ++S)
		{
			float Value = -1.f;
			if (FParse::Value(FCommandLine::Get(), Switches[S], Value) && Value >= 0.f)
			{
				const FString WindowPath = FTScene::WindowCollection;
				UMaterialParameterCollection* WindowCollection = LoadObject<UMaterialParameterCollection>(
					nullptr, *(WindowPath + TEXT(".") + FPackageName::GetShortName(WindowPath)), nullptr, LOAD_NoWarn | LOAD_Quiet);
				UMaterialParameterCollectionInstance* WindowParams = WindowCollection ? World.GetParameterCollectionInstance(WindowCollection) : nullptr;
				const bool bSet = WindowParams && WindowParams->SetScalarParameterValue(Names[S], S < 1 ? FMath::Clamp(Value, 0.f, 1.f) : Value);
				UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: window collection %s %.2f %s."), Names[S], Value, bSet ? TEXT("written") : TEXT("not written"));
			}
		}
	}
	// Dev only: -WorldEyeCard=<x,y,z> (plan metres, as -WorldEye) lays a grey card on the ground there, -WorldEyeCardSize=<m>
	// a side (default 1): M_WorldSurface at 0.18 albedo, 0.9 rough, no mottle and no weather, 1 cm thick, casting nothing,
	// so a still shows the light's own colour in sun and shade beside the road's.
	double CardX = 0.0, CardY = 0.0, CardZ = 0.0;
	if (ParseTriple(TEXT("WorldEyeCard="), CardX, CardY, CardZ))
	{
		double CardSide = 1000.0, CardM = 1.0;
		FParse::Value(FCommandLine::Get(), TEXT("WorldEyeSide="), CardSide);
		FParse::Value(FCommandLine::Get(), TEXT("WorldEyeCardSize="), CardM);
		const ftcore::MassingVec CardAt = ftcore::massingEnginePoint(CardSide, CardX, CardY, CardZ);
		UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"), nullptr, LOAD_NoWarn | LOAD_Quiet);
		UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Rendering/M_WorldSurface.M_WorldSurface"), nullptr, LOAD_NoWarn | LOAD_Quiet);
		FActorSpawnParameters Spawn;
		Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AStaticMeshActor* Card = (Cube && Base)
			? World.SpawnActor<AStaticMeshActor>(FVector(CardAt.x * 100.0, CardAt.y * 100.0, CardAt.z * 100.0 + 1.0), FRotator::ZeroRotator, Spawn)
			: nullptr;
		if (Card)
		{
			UMaterialInstanceDynamic* Grey = UMaterialInstanceDynamic::Create(Base, Card);
			Grey->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.18f, 0.18f, 0.18f));
			Grey->SetScalarParameterValue(TEXT("Roughness"), 0.9f);
			Grey->SetScalarParameterValue(TEXT("Metallic"), 0.f);
			Grey->SetScalarParameterValue(TEXT("Variation"), 0.f);
			Grey->SetScalarParameterValue(TEXT("Weather"), 0.f);
			Grey->SetScalarParameterValue(TEXT("Street"), 0.f);
			UStaticMeshComponent* Mesh = Card->GetStaticMeshComponent();
			Mesh->SetMobility(EComponentMobility::Movable);
			Mesh->SetStaticMesh(Cube);
			Mesh->SetMaterial(0, Grey);
			Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Mesh->SetCastShadow(false);
			Card->SetActorScale3D(FVector(CardM, CardM, 0.01));
		}
		UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: grey card %s at %.1f, %.1f, %.1f m (%.2f m)."), Card ? TEXT("laid") : TEXT("not laid"),
			CardAt.x, CardAt.y, CardAt.z, CardM);
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("WorldEyeNight")))
	{
		// The night spec the running clock reaches at full night (FTNightLook.h), so a still and a played night match: the
		// moon's share of the map's sun, the sky fill's share of the map's sky light (net), the exposure, the lamps' and
		// shop lights' candelas and reach in metres, the fog's kept colour and the city's glow. The -WorldEyeNight*
		// switches below override it for a still alone.
		const ftcore::NightLook& Spec = FTNight::Look();
		const ftcore::NightFrame Frame = ftcore::nightFrame(Spec, 1.f);
		float SunShare = Spec.moonShare, SkyFill = Spec.skyFill, Ev = Spec.exposureEV100, LampCd = Spec.lampCandela,
			  LampRadius = Spec.lampReachM, ShopCd = Spec.shopCandela, ShopRadius = Spec.shopReachM, Glow = -1.f;
		FParse::Value(FCommandLine::Get(), TEXT("WorldEyeNightSun="), SunShare);
		FParse::Value(FCommandLine::Get(), TEXT("WorldEyeNightSky="), SkyFill);
		FParse::Value(FCommandLine::Get(), TEXT("WorldEyeNightEV="), Ev);
		float EvRange = Spec.exposureRangeEV;
		FParse::Value(FCommandLine::Get(), TEXT("WorldEyeNightEVRange="), EvRange);
		EvRange = FMath::Max(EvRange, 0.f);
		FParse::Value(FCommandLine::Get(), TEXT("WorldEyeNightLamp="), LampCd);
		FParse::Value(FCommandLine::Get(), TEXT("WorldEyeNightLampRadius="), LampRadius);
		FParse::Value(FCommandLine::Get(), TEXT("WorldEyeNightShop="), ShopCd);
		FParse::Value(FCommandLine::Get(), TEXT("WorldEyeNightShopRadius="), ShopRadius);
		FParse::Value(FCommandLine::Get(), TEXT("WorldEyeNightGlow="), Glow);
		SunShare = FMath::Max(SunShare, 1e-4f);
		const FString Path = FTScene::WindowCollection;
		UMaterialParameterCollection* Collection =
			LoadObject<UMaterialParameterCollection>(nullptr, *(Path + TEXT(".") + FPackageName::GetShortName(Path)), nullptr, LOAD_NoWarn | LOAD_Quiet);
		UMaterialParameterCollectionInstance* Windows = Collection ? World.GetParameterCollectionInstance(Collection) : nullptr;
		// The lights all on, no daylight in the rooms, and the glass values a look sets.
		FTNight::WriteWindowLights(World, 1.f, 0.f);
		const bool bNight = Windows && Windows->SetScalarParameterValue(TEXT("Night"), 1.f);
		const bool bGlow = Glow >= 0.f && Windows && Windows->SetScalarParameterValue(TEXT("NightGlow"), Glow);
		int32 Suns = 0, Skies = 0, Volumes = 0;
		for (TActorIterator<ADirectionalLight> It(&World); It; ++It)
		{
			if (It->ActorHasTag(UFTCharacterFillSubsystem::LightTag))
			{
				continue; // the characters' own fill, not the moon
			}
			ULightComponent* Light = It->GetLightComponent();
			// On a Solhaven map the moon stands where the clock puts it at midnight (or -WorldEyeSunHour), not at the
			// built sun's angle.
			if (bSolhaven || bSunHour)
			{
				Light->SetMobility(EComponentMobility::Movable);
				Light->SetWorldRotation(FTClock::SunRotation(ftcore::WorldClockSpec{}, bSunHour ? SunHour : 0.f));
			}
			Light->SetIntensity(Light->Intensity * SunShare);
			Light->SetLightColor(FTNight::Color(Spec.moonTint), false);
			++Suns;
		}
		// The sky dome near black, as the clock's full night (the night frame's skyLuminance on the atmosphere's factor).
		FTNight::FDuskScene Dome;
		Dome.Apply(World, ftcore::DuskFrame{}, Frame.skyLuminance, true);
		// A real-time capture of the atmosphere already dims (and tints) with the sun and the dome, so it is lifted back by
		// the moon's share and the dome's to land at SkyFill of the map's: the fill the street keeps where no lamp reaches.
		for (TActorIterator<ASkyLight> It(&World); It; ++It)
		{
			USkyLightComponent* Light = It->GetLightComponent();
			Light->SetIntensity(Light->Intensity * (Light->bRealTimeCapture ? SkyFill / SunShare / Frame.skyLuminance : SkyFill));
			Light->SetLightColor(FTNight::Color(Spec.skyTint));
			++Skies;
		}
		// The height fog keeps its share of its own colour and takes the city's warm glow, as the clock's full night.
		int32 Fogs = 0;
		const FLinearColor FogGlow(Frame.fogGlow[0], Frame.fogGlow[1], Frame.fogGlow[2]);
		for (TActorIterator<AExponentialHeightFog> It(&World); It; ++It)
		{
			if (UExponentialHeightFogComponent* Fog = It->GetComponent())
			{
				Fog->SetFogInscatteringColor(Fog->FogInscatteringLuminance * Frame.fogKeep + FogGlow);
				++Fogs;
			}
		}
		// The street lamps and shop spill lights the massing build placed, off until now (on the actor's tag or the
		// light's own), and the lamps' heads. The build's lamps are bright enough for a street at a city night's exposure;
		// at this one they would burn out, so they take LampCd.
		int32 Lamps = 0, Shops = 0, Heads = 0, Lenses = 0;
		TArray<FVector> LampAt;
		const FString LampPath = FTScene::NightLampMaterial;
		UMaterialInterface* LampMaterial = LoadObject<UMaterialInterface>(nullptr,
			*(LampPath + TEXT(".") + FPackageName::GetShortName(LampPath)), nullptr, LOAD_NoWarn | LOAD_Quiet);
		// A map whose lights are data (AFTNightLights) lights the nearest of them from the lamp pool, forced to night at
		// the same values, instead of the tagged light actors; its lens instances already wear the lamp material.
		UFTLampPoolSubsystem* Pool = World.GetSubsystem<UFTLampPoolSubsystem>();
		const bool bPooled = Pool && Pool->ForceNight(LampCd, LampRadius * 100.f, ShopCd, ShopRadius * 100.f);
		if (bPooled)
		{
			Lamps = Pool->GetLampCount();
			Shops = Pool->GetShopCount();
			for (TActorIterator<AFTNightLights> It(&World); It; ++It)
			{
				UInstancedStaticMeshComponent* Mesh = It->LampHeads;
				if (Mesh && LampMaterial && Mesh->GetInstanceCount() > 0)
				{
					Mesh->SetMaterial(0, LampMaterial);
					Heads += Mesh->GetInstanceCount();
				}
			}
			UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: night from the lamp pool: %d+%d lights over %d lamps and %d shops."),
				Pool->GetLampPoolSize(), Pool->GetShopPoolSize(), Lamps, Shops);
		}
		for (TActorIterator<AActor> It(&World); !bPooled && It; ++It)
		{
			const bool bLampActor = It->ActorHasTag(FTScene::NightLampTag);
			const bool bShopActor = It->ActorHasTag(FTScene::NightShopTag);
			const bool bHeadActor = It->ActorHasTag(FTScene::NightLampHeadTag);
			TInlineComponentArray<UActorComponent*> Components(*It);
			for (UActorComponent* Component : Components)
			{
				ULightComponent* Light = Cast<ULightComponent>(Component);
				const bool bLamp = Light && (bLampActor || Component->ComponentHasTag(FTScene::NightLampTag));
				const bool bShop = Light && !bLamp && (bShopActor || Component->ComponentHasTag(FTScene::NightShopTag));
				if (bLamp || bShop)
				{
					Light->SetMobility(EComponentMobility::Movable);
					Light->SetVisibility(true);
					Light->SetHiddenInGame(false);
					Light->SetCastShadows(false);
					if (ULocalLightComponent* Local = Cast<ULocalLightComponent>(Light))
					{
						Local->SetIntensityUnits(ELightUnits::Candelas);
						Local->SetAttenuationRadius((bLamp ? LampRadius : ShopRadius) * 100.f);
					}
					Light->SetIntensity(bLamp ? LampCd : ShopCd);
					Light->SetLightColor(FLinearColor::White);
					Light->SetUseTemperature(true);
					Light->SetTemperature(bLamp ? Spec.lampKelvin : Spec.shopKelvin);
					if (bLamp)
					{
						LampAt.Add(Light->GetComponentLocation());
						++Lamps;
					}
					else
					{
						++Shops;
					}
				}
				UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Component);
				if (Mesh && LampMaterial && (bHeadActor || Mesh->ComponentHasTag(FTScene::NightLampHeadTag)))
				{
					for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
					{
						Mesh->SetMaterial(Slot, LampMaterial);
					}
					++Heads;
				}
			}
		}
		// A map whose lamps carry no head of their own gets a stand-in: a glowing lens, 30 cm across and 2 cm thick, hung
		// just under each lamp's light (which sits just under the lens), clear of the head's mesh.
		UStaticMesh* Disc = (!bPooled && Heads == 0 && LampMaterial && LampAt.Num() > 0)
			? LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"), nullptr, LOAD_NoWarn | LOAD_Quiet)
			: nullptr;
		for (int32 L = 0; Disc && L < LampAt.Num(); ++L)
		{
			const FVector At = LampAt[L];
			FActorSpawnParameters Spawn;
			Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			AStaticMeshActor* Lens = World.SpawnActor<AStaticMeshActor>(At - FVector(0.0, 0.0, 2.0), FRotator::ZeroRotator, Spawn);
			if (!Lens)
			{
				continue;
			}
			UStaticMeshComponent* Mesh = Lens->GetStaticMeshComponent();
			Mesh->SetMobility(EComponentMobility::Movable);
			Mesh->SetStaticMesh(Disc);
			Mesh->SetMaterial(0, LampMaterial);
			Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Mesh->SetCastShadow(false);
			Lens->SetActorScale3D(FVector(0.3, 0.3, 0.02));
			++Lenses;
		}
		for (TActorIterator<APostProcessVolume> It(&World); It; ++It)
		{
			// The night's exposure range round Ev (as the clock's from half night) and its white balance.
			It->Settings.bOverride_AutoExposureMinBrightness = true;
			It->Settings.AutoExposureMinBrightness = Ev - EvRange;
			It->Settings.bOverride_AutoExposureMaxBrightness = true;
			It->Settings.AutoExposureMaxBrightness = Ev + EvRange;
			It->Settings.bOverride_WhiteTemp = true;
			It->Settings.WhiteTemp = Frame.whiteKelvin;
			++Volumes;
		}
		const FString GlowText = bGlow ? FString::SanitizeFloat(Glow) : FString(TEXT("as built"));
		UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: night: windows' Night %s, NightGlow %s; %d moons at %.3f of the map's sun, %d skies at "
			"x%.3f luminance and %d sky lights at %.3f fill; %d fogs with the city glow; %d street lamps at %.0f cd (%.0f m), %d shop lights at %.0f cd, %d lamp heads and %d stand-in lenses%s; exposure EV %.1f +- %.2f, white %.0f K in %d volumes."),
			bNight ? TEXT("1") : TEXT("unset (no window collection)"), *GlowText, Suns, SunShare, Dome.NumSkies(), Frame.skyLuminance, Skies,
			SkyFill, Fogs, Lamps, LampCd, LampRadius, Shops, ShopCd, Heads, Lenses, LampMaterial ? TEXT("") : TEXT(" (no lamp material)"), Ev, EvRange,
			Frame.whiteKelvin, Volumes);
	}
	// -WorldEyeGlassOverPicture: the glass proof front as glass over a picture, for a still of that state from the map
	// that holds its true panes: the panes and the bay behind them hidden, the glazed piece's cut-out glass slot back on
	// the kit's glass.
	if (FParse::Param(FCommandLine::Get(), TEXT("WorldEyeGlassOverPicture")))
	{
		UMaterialInterface* KitGlass = nullptr;
		for (TObjectIterator<UMaterialInstanceConstant> It; It; ++It)
		{
			if (It->GetOutermost() != World.GetOutermost())
			{
				continue;
			}
			const FString Name = It->GetName();
			if (Name.StartsWith(TEXT("MI_Kit_jpk_glass_")) || (!KitGlass && Name == TEXT("MI_Kit_jpk_glass")))
			{
				KitGlass = *It;
			}
		}
		int32 Hidden = 0, Swapped = 0;
		for (TObjectIterator<UStaticMeshComponent> It; It; ++It)
		{
			if (It->GetWorld() != &World)
			{
				continue;
			}
			if (It->ComponentHasTag(TEXT("GlassProofPane")) || It->ComponentHasTag(TEXT("GlassProofBay")))
			{
				It->SetVisibility(false);
				++Hidden;
				continue;
			}
			for (int32 Slot = 0; KitGlass && Slot < It->GetNumMaterials(); ++Slot)
			{
				const UMaterialInterface* Material = It->GetMaterial(Slot);
				if (Material && Material->GetName() == TEXT("M_Look_GlassHole"))
				{
					It->SetMaterial(Slot, KitGlass);
					++Swapped;
				}
			}
		}
		// The bay's ceiling fixtures go with it.
		for (TActorIterator<AActor> It(&World); It; ++It)
		{
			if (It->ActorHasTag(FTNight::BayLightTag))
			{
				It->Destroy();
				++Hidden;
			}
		}
		UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: glass over a picture on the proof front: %d pane, bay and fixture parts hidden, %d cut-out slots back on %s."),
			Hidden, Swapped, KitGlass ? *KitGlass->GetName() : TEXT("nothing (no kit glass in the map)"));
	}
	// -WorldEyeGlassNoPane: the proof front's true panes hidden (its bay stays), for a still that measures the bay as
	// seen without the glass against the same view through it.
	if (FParse::Param(FCommandLine::Get(), TEXT("WorldEyeGlassNoPane")))
	{
		int32 Hidden = 0;
		for (TObjectIterator<UStaticMeshComponent> It; It; ++It)
		{
			if (It->GetWorld() == &World && It->ComponentHasTag(TEXT("GlassProofPane")))
			{
				It->SetVisibility(false);
				++Hidden;
			}
		}
		UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: the proof front's panes hidden: %d components."), Hidden);
	}
	// -WorldEyeGlassNoSpec: the proof front's true panes kept, their specular forced to 0 (SpecScale), for a diagnostic
	// still that shows what the pane's reflection lays over the bay.
	if (FParse::Param(FCommandLine::Get(), TEXT("WorldEyeGlassNoSpec")))
	{
		int32 Set = 0;
		for (TObjectIterator<UStaticMeshComponent> It; It; ++It)
		{
			if (It->GetWorld() != &World || !It->ComponentHasTag(TEXT("GlassProofPane")))
			{
				continue;
			}
			for (int32 Slot = 0; Slot < It->GetNumMaterials(); ++Slot)
			{
				if (UMaterialInstanceDynamic* Dynamic = It->CreateAndSetMaterialInstanceDynamic(Slot))
				{
					Dynamic->SetScalarParameterValue(TEXT("SpecScale"), 0.f);
					++Set;
				}
			}
		}
		UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: the proof front's panes with no specular: %d slots."), Set);
	}
	// -WorldEyeDayEV=<ev>: a day or dusk still at one fixed exposure, so two stills' levels compare.
	float DayEv = 0.f;
	if (FParse::Value(FCommandLine::Get(), TEXT("WorldEyeDayEV="), DayEv))
	{
		int32 Locked = 0;
		for (TActorIterator<APostProcessVolume> It(&World); It; ++It)
		{
			It->Settings.bOverride_AutoExposureMinBrightness = true;
			It->Settings.AutoExposureMinBrightness = DayEv;
			It->Settings.bOverride_AutoExposureMaxBrightness = true;
			It->Settings.AutoExposureMaxBrightness = DayEv;
			++Locked;
		}
		UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: exposure locked at EV %.2f in %d volumes."), DayEv, Locked);
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("WorldEyePlainWalls")))
	{
		TMap<UMaterialInterface*, UMaterialInterface*> Plain;
		int32 Swapped = 0;
		for (TObjectIterator<UStaticMeshComponent> It; It; ++It)
		{
			if (It->GetWorld() != &World)
			{
				continue;
			}
			for (int32 Slot = 0; Slot < It->GetNumMaterials(); ++Slot)
			{
				UMaterialInterface* Material = It->GetMaterial(Slot);
				const FString Name = Material ? Material->GetName() : FString();
				if (!Name.StartsWith(TEXT("MIW_")))
				{
					continue;
				}
				UMaterialInterface*& To = Plain.FindOrAdd(Material);
				if (!To)
				{
					const FString Path = FTScene::SurfaceInstancePackage(Name.RightChop(4));
					To = LoadObject<UMaterialInterface>(nullptr, *(Path + TEXT(".") + FPackageName::GetShortName(Path)), nullptr, LOAD_NoWarn | LOAD_Quiet);
				}
				if (To)
				{
					It->SetMaterial(Slot, To);
					++Swapped;
				}
			}
		}
		UE_LOG(LogForgottenThird, Display, TEXT("WorldEyeShot: plain walls: %d slots of %d window instances back on their surfaces."), Swapped, Plain.Num());
	}
}

void UFTWorldEyeShotSubsystem::Finish(int32 Code)
{
	bActive = false;
	FTRequestExit(Code, TEXT("WorldEyeShot"));
}
