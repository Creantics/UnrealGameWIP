#include "FTArenaFighter.h"

#include "AnimationRuntime.h"
#include "Animation/AnimSequence.h"
#include "Camera/CameraComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/SpringArmComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "TimerManager.h"
#include "UObject/ConstructorHelpers.h"

#include "FTBeatFighterAnimInstance.h"
#include "FTLocomotionAnimInstance.h"
#include "FTMeshFacing.h"
#include "FTRim.h"
#include "ForgottenThird.h"

#include "ftcore/ArenaCamera.h"
#include "ftcore/ArenaFight.h"
#include "ftcore/LookReview.h"
#include "ftcore/Physics.h"

namespace
{
const TCHAR* const kArenaHumanMesh = TEXT("/Game/Characters/TestHuman/test_human/SkeletalMeshes/test_human.test_human");
const TCHAR* const kArenaHumanIdle = TEXT("/Game/Characters/TestHuman/test_human/SkeletalMeshes/test_humanidle.test_humanidle");
const TCHAR* const kArenaHumanWalk = TEXT("/Game/Characters/TestHuman/test_human/SkeletalMeshes/test_humanwalk.test_humanwalk");

// The test human is about this tall (cm), and its walk clip covers about this much ground a second (m/s).
constexpr float kArenaHumanHeight = 178.f;
constexpr float kArenaHumanWalkSpeed = 1.4f;
// Above this ground speed (m/s) the human walks.
constexpr float kArenaWalkFrom = 0.6f;
// A lead's body is about this tall when its mesh says nothing sensible (cm), and never taller or shorter than these.
constexpr float kArenaLeadHeight = 175.f;
constexpr float kArenaLeadMinHeight = 140.f;
constexpr float kArenaLeadMaxHeight = 210.f;
// The boom's own location lag speed (USpringArmComponent::CameraLagSpeed): the classic lens's, and SetCameraLag(0)'s.
constexpr float kArenaBoomLagSpeed = 9.f;

const FLinearColor kArenaBlade(0.75f, 0.78f, 0.82f);
const FLinearColor kArenaShield(0.32f, 0.36f, 0.42f);
const FLinearColor kArenaShieldParry(1.f, 0.85f, 0.3f);
// Pale ink-white at the old orange's luminance (about 0.61): the blockable tell, apart from the dodge's red and the
// gold kept for the lead's Load.
const FLinearColor kFighterTellBlock(0.63f, 0.615f, 0.575f);
// The parameter SetBodyPulse drives on the character masters.
const FName kFighterEmissive(TEXT("Emissive"));
const FLinearColor kFighterTellDodge(1.f, 0.12f, 0.08f);
const FLinearColor kFighterTellFlash(1.f, 1.f, 0.85f);

// The arm at rest: the blade held low and a little to the right of straight ahead.
const FRotator kArenaArmRest(-60.0, 20.0, 0.0);

float ArenaEase(float T)
{
	T = FMath::Clamp(T, 0.f, 1.f);
	return T * T * (3.f - 2.f * T);
}

FRotator FighterLerp(const FRotator& A, const FRotator& B, float T)
{
	return FRotator(FMath::Lerp(A.Pitch, B.Pitch, static_cast<double>(T)), FMath::Lerp(A.Yaw, B.Yaw, static_cast<double>(T)),
		FMath::Lerp(A.Roll, B.Roll, static_cast<double>(T)));
}

bool ArenaSameColor(const FLinearColor& A, const FLinearColor& B)
{
	return FMath::Abs(A.R - B.R) < 0.004f && FMath::Abs(A.G - B.G) < 0.004f && FMath::Abs(A.B - B.B) < 0.004f;
}

// Where the arm points through each part of a swing: wound (end of startup) and through (end of active).
void ArenaSwingKeys(EFTArenaSwing Swing, FRotator& OutWound, FRotator& OutThrough)
{
	switch (Swing)
	{
	case EFTArenaSwing::Across:
		OutWound = FRotator(-5.0, 115.0, 0.0);
		OutThrough = FRotator(-15.0, -85.0, 0.0);
		break;
	case EFTArenaSwing::Backhand:
		OutWound = FRotator(-5.0, -85.0, 0.0);
		OutThrough = FRotator(-15.0, 115.0, 0.0);
		break;
	case EFTArenaSwing::Overhead:
		OutWound = FRotator(125.0, 0.0, 0.0);
		OutThrough = FRotator(-55.0, 0.0, 0.0);
		break;
	case EFTArenaSwing::Thrust:
	default:
		OutWound = FRotator(-8.0, 0.0, 0.0);
		OutThrough = FRotator(-12.0, 0.0, 0.0);
		break;
	}
}

UStaticMeshComponent* ArenaPart(AFTArenaFighter* Owner, const TCHAR* Name, USceneComponent* Parent, UStaticMesh* Mesh)
{
	UStaticMeshComponent* Part = Owner->CreateDefaultSubobject<UStaticMeshComponent>(Name);
	Part->SetupAttachment(Parent);
	Part->SetStaticMesh(Mesh);
	Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Part->SetGenerateOverlapEvents(false);
	Part->SetCanEverAffectNavigation(false);
	return Part;
}
} // namespace

AFTArenaFighter::AFTArenaFighter()
{
	PrimaryActorTick.bCanEverTick = false;
	// Core owns every facing: the controller's rotation only aims the camera.
	bUseControllerRotationYaw = false;
	bUseControllerRotationPitch = false;
	bUseControllerRotationRoll = false;
	AutoPossessAI = EAutoPossessAI::Disabled;

	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeFinder(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereFinder(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderFinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> MaterialFinder(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	ShapeMaterial = MaterialFinder.Object;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;
	Root->SetMobility(EComponentMobility::Movable);
	Visual = CreateDefaultSubobject<USceneComponent>(TEXT("Visual"));
	Visual->SetupAttachment(Root);
	Rim = CreateDefaultSubobject<UFTRimComponent>(TEXT("Rim"));
	Rim->SetupAttachment(Visual);
	Rim->bAllowed = false; // Setup turns it on for the player's figure

	Body = ArenaPart(this, TEXT("Body"), Visual, CylinderFinder.Object);
	Head = ArenaPart(this, TEXT("Head"), Visual, SphereFinder.Object);
	Visor = ArenaPart(this, TEXT("Visor"), Visual, CubeFinder.Object);
	Arm = CreateDefaultSubobject<USceneComponent>(TEXT("Arm"));
	Arm->SetupAttachment(Visual);
	Blade = ArenaPart(this, TEXT("Blade"), Arm, CubeFinder.Object);
	Shield = ArenaPart(this, TEXT("Shield"), Visual, CubeFinder.Object);
	for (int32 I = 0; I < TellSegments; ++I)
	{
		Tell[I] = ArenaPart(this, *FString::Printf(TEXT("Tell%d"), I), Root, CubeFinder.Object);
		Tell[I]->SetCastShadow(false);
	}

	Skin = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Skin"));
	Skin->SetupAttachment(Visual);
	Skin->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Skin->SetGenerateOverlapEvents(false);
	// The mesh faces +Y; the figure faces +X.
	Skin->SetRelativeRotation(FRotator(0.0, -90.0, 0.0));
	Skin->SetVisibility(false);

	// The camera: over the right shoulder, aimed by the controller's rotation (the game mode steers it).
	Boom = CreateDefaultSubobject<USpringArmComponent>(TEXT("Boom"));
	Boom->SetupAttachment(Root);
	Boom->SetRelativeLocation(FVector(0.0, 0.0, 150.0));
	Boom->TargetArmLength = 640.f;
	Boom->SocketOffset = FVector(0.0, 120.0, 70.0);
	Boom->bUsePawnControlRotation = true;
	// The camera may leave the zone's walls but not pass through the scene: the arm probes the world and is pulled in.
	Boom->bDoCollisionTest = true;
	Boom->ProbeSize = ftcore::kArenaBoomProbe * 100.f; // the probe the zone's lens clearance counts (ArenaCamera.h)
	Boom->ProbeChannel = ECC_Camera;
	Boom->bEnableCameraLag = true;
	Boom->CameraLagSpeed = kArenaBoomLagSpeed;
	Boom->bEnableCameraRotationLag = true;
	Boom->CameraRotationLagSpeed = 10.f;
	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(Boom, USpringArmComponent::SocketName);
	Camera->SetFieldOfView(70.f);
}

void AFTArenaFighter::SetCameraTilt(float Degrees)
{
	if (Camera)
	{
		Camera->SetRelativeRotation(FRotator(static_cast<double>(Degrees), 0.0, 0.0));
	}
}

void AFTArenaFighter::SetBoomRotation(const FRotator& Rotation)
{
	if (!Boom)
	{
		return;
	}
	if (GetController())
	{
		Boom->bUsePawnControlRotation = true;
		Boom->SetUsingAbsoluteRotation(false);
		return;
	}
	// Absolute: the body turning under it (its facing) does not drag the boom between this and the arm's tick.
	Boom->bUsePawnControlRotation = false;
	Boom->SetUsingAbsoluteRotation(true);
	Boom->SetWorldRotation(Rotation);
}

void AFTArenaFighter::SetCameraRig(float ArmMeters, float PivotMeters, float SideMeters, float UpMeters, float FovDegrees)
{
	Boom->TargetArmLength = ArmMeters * 100.f;
	Boom->SetRelativeLocation(FVector(0.0, 0.0, PivotMeters * 100.f));
	Boom->SocketOffset = FVector(0.0, SideMeters * 100.f, UpMeters * 100.f);
	Camera->SetFieldOfView(FovDegrees);
}

#if !UE_BUILD_SHIPPING
void AFTArenaFighter::SoakForReview()
{
	const float FeetZ = GetActorLocation().Z;
	int32 Slots = 0;
	TInlineComponentArray<USkeletalMeshComponent*> Meshes(this);
	for (USkeletalMeshComponent* Mesh : Meshes)
	{
		for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
		{
			UMaterialInterface* Material = Mesh->GetMaterial(Slot);
			UMaterialInstanceDynamic* Held = Cast<UMaterialInstanceDynamic>(Material);
			if (Held && WetMids.Contains(TWeakObjectPtr<UMaterialInstanceDynamic>(Held)))
			{
				++Slots; // already soaked; the values hold
				continue;
			}
			float Unused = 0.f;
			if (!Material || !Material->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("Wetness")), Unused))
			{
				continue;
			}
			UMaterialInstanceDynamic* Dynamic = Mesh->CreateAndSetMaterialInstanceDynamic(Slot);
			if (!Dynamic)
			{
				continue;
			}
			Dynamic->SetScalarParameterValue(TEXT("Wetness"), WetReview.X);
			Dynamic->SetScalarParameterValue(TEXT("WetLineZ"), FeetZ + WetReview.Y);
			WetMids.Add(Dynamic);
			++Slots;
		}
	}
	if (Slots != WetSlots)
	{
		WetSlots = Slots;
		UE_LOG(LogForgottenThird, Display, TEXT("FTArenaFighter: wet review on %d garment slots (wetness %.2f, line %.0f cm above the feet)."),
			Slots, WetReview.X, WetReview.Y);
	}
}
#endif

void AFTArenaFighter::SetCameraLag(float Seconds, float MaxMeters)
{
	if (!Boom)
	{
		return;
	}
	Boom->CameraLagMaxDistance = MaxMeters > 0.f ? MaxMeters * 100.f : 0.f;
	if (Seconds > 0.f)
	{
		Boom->bEnableCameraLag = true;
		Boom->CameraLagSpeed = 1.f / Seconds;
	}
	else if (Seconds == 0.f)
	{
		Boom->bEnableCameraLag = true; // the boom's own, as the constructor set it
		Boom->CameraLagSpeed = kArenaBoomLagSpeed;
	}
	else
	{
		Boom->bEnableCameraLag = false;
	}
}

void AFTArenaFighter::Setup(bool bPlayer, float BodyRadius, const FLinearColor& InBaseColor, float HeightMeters, const FFTLeadLook* Look)
{
	BaseColor = InBaseColor;
	Radius = FMath::Clamp(BodyRadius, 0.2f, 6.f) * 100.f;
	// A wider body stands taller: 175 cm at Core's default 0.4 m, up to 1.6x that, unless the data gives a height.
	Height = HeightMeters > 0.f ? FMath::Clamp(HeightMeters, 0.5f, 30.f) * 100.f : FMath::Clamp(Radius / 40.f, 0.8f, 1.6f) * 175.f;

	SkinKind = ESkin::Shapes;
	bPlayerFigure = bPlayer;
	Rim->bAllowed = bPlayer;
	Rim->bRequirePlayerPawn = false; // the player's figure writes whoever possesses it
	Rim->SetRelativeLocation(FVector(0.0, 0.0, Height * 0.8));
	// Wetness proof in the arena, as -ExploreWet does in explore: -ArenaWet=<Wetness>,<line cm above the feet> holds the
	// player's garments at that state (pieces worn later take it within a second). The world drives these in play.
	// Not in Shipping; no flag, no timer (ftcore::look::findWetReview).
#if !UE_BUILD_SHIPPING
	if (bPlayer)
	{
		const FTCHARToUTF8 Line(FCommandLine::Get());
		if (const std::optional<ftcore::look::WetReview> Wet = ftcore::look::findWetReview(std::string_view(Line.Get(), Line.Length()), "ArenaWet"))
		{
			WetReview = FVector2f(Wet->wetness, Wet->lineCm);
			GetWorldTimerManager().SetTimer(WetTimer, this, &AFTArenaFighter::SoakForReview, 1.f, true, 0.5f);
		}
	}
#endif
	if (bPlayer && !FMath::IsNearlyEqual(GNearClippingPlane, ftcore::kArenaLensNearClip * 100.f, 0.01f))
	{
		// The zone's lens clearance counts this near plane; a changed one leaves the walls' lens checks short.
		UE_LOG(LogForgottenThird, Warning, TEXT("Arena: the near clip plane is %.2f cm, but the lens clearance counts %.2f cm (ArenaCamera.h)."),
			GNearClippingPlane, ftcore::kArenaLensNearClip * 100.f);
	}
	bool bLead = false;
	if (bPlayer)
	{
		bLead = Look && WearLook(*Look);
		if (Look && !bLead)
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("FTArenaFighter: the look %s has no body; using the test human."), *Look->Name);
		}
		// Quietly: a checkout without the test human plays with the body of shapes.
		HumanMesh = LoadObject<USkeletalMesh>(nullptr, kArenaHumanMesh, nullptr, LOAD_NoWarn | LOAD_Quiet);
		HumanIdle = LoadObject<UAnimSequence>(nullptr, kArenaHumanIdle, nullptr, LOAD_NoWarn | LOAD_Quiet);
		HumanWalk = LoadObject<UAnimSequence>(nullptr, kArenaHumanWalk, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!bLead && HumanMesh && HumanIdle && HumanWalk)
		{
			SkinKind = ESkin::TestHuman;
		}
	}
	else
	{
		// An enemy is never looked through.
		Camera->Deactivate();
	}

	if (ShapeMaterial)
	{
		BodyMaterial = UMaterialInstanceDynamic::Create(ShapeMaterial, this);
		BladeMaterial = UMaterialInstanceDynamic::Create(ShapeMaterial, this);
		ShieldMaterial = UMaterialInstanceDynamic::Create(ShapeMaterial, this);
		TellMaterial = UMaterialInstanceDynamic::Create(ShapeMaterial, this);
		Body->SetMaterial(0, BodyMaterial);
		Head->SetMaterial(0, BodyMaterial);
		Blade->SetMaterial(0, BladeMaterial);
		Shield->SetMaterial(0, ShieldMaterial);
		for (int32 I = 0; I < TellSegments; ++I)
		{
			Tell[I]->SetMaterial(0, TellMaterial);
		}
		BladeMaterial->SetVectorParameterValue(TEXT("Color"), kArenaBlade);
		UMaterialInstanceDynamic* VisorMaterial = UMaterialInstanceDynamic::Create(ShapeMaterial, this);
		VisorMaterial->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.03f, 0.03f, 0.04f));
		Visor->SetMaterial(0, VisorMaterial);
	}

	// The body of shapes: a cylinder to the shoulders, a head, a visor on the front of it (which way it faces).
	const float BodyTall = Height * 0.8f;
	const float HeadSize = Height * 0.2f;
	Body->SetRelativeLocation(FVector(0.0, 0.0, BodyTall * 0.5f));
	Body->SetRelativeScale3D(FVector(Radius * 2.f / 100.f, Radius * 2.f / 100.f, BodyTall / 100.f));
	Head->SetRelativeLocation(FVector(0.0, 0.0, BodyTall + HeadSize * 0.45f));
	Head->SetRelativeScale3D(FVector(HeadSize / 100.f));
	Visor->SetRelativeLocation(FVector(HeadSize * 0.4f, 0.0, BodyTall + HeadSize * 0.5f));
	Visor->SetRelativeScale3D(FVector(0.08f, HeadSize * 0.7f / 100.f, HeadSize * 0.22f / 100.f));
	if (SkinKind == ESkin::TestHuman)
	{
		Height = kArenaHumanHeight;
		Body->SetVisibility(false);
		Head->SetVisibility(false);
		Visor->SetVisibility(false);
		Skin->SetSkeletalMesh(HumanMesh);
		Skin->SetVisibility(true);
		Skin->PlayAnimation(HumanIdle, true);
		bWalking = false;
	}
	else if (bLead)
	{
		// WearLook set the body, the pieces and the clips; the height comes from its mesh.
		const USkeletalMesh* Mesh = Skin->GetSkeletalMeshAsset();
		Height = Mesh ? FMath::Clamp(static_cast<float>(Mesh->GetBounds().BoxExtent.Z) * 2.f, kArenaLeadMinHeight, kArenaLeadMaxHeight)
					  : kArenaLeadHeight;
		Body->SetVisibility(false);
		Head->SetVisibility(false);
		Visor->SetVisibility(false);
		// The shapes' blade too: a worn body carries only real weapon meshes (the partner has none yet), never the placeholder cube.
		Blade->SetVisibility(false);
		Skin->SetVisibility(true);
	}

	// The weapon: from the right shoulder, a blade a little over half the body's height.
	const float BladeLength = bPlayer ? 115.f : Height * 0.6f;
	Arm->SetRelativeLocation(FVector(0.0, Radius * 0.95f, Height * 0.68f));
	Arm->SetRelativeRotation(kArenaArmRest);
	Blade->SetRelativeLocation(FVector(BladeLength * 0.5f, 0.0, 0.0));
	Blade->SetRelativeScale3D(FVector(BladeLength / 100.f, bPlayer ? 0.05f : 0.09f, bPlayer ? 0.12f : 0.18f));
	// The shield: a plate in front of the chest, shown while guarding.
	Shield->SetRelativeLocation(FVector(Radius + 14.f, 0.0, Height * 0.55f));
	Shield->SetRelativeScale3D(FVector(0.07f, 0.7f, 0.85f));
	Shield->SetVisibility(false);
	bShieldShown = false;
	SetTellVisible(false);
}

int32 AFTArenaFighter::KnockOutShapes(float DirX, float DirY, float KnockbackMetres, float MinSpeed, float Lift,
	const ftcore::RagdollProfile& Profile, const FLinearColor& Tint, FVector& OutImpulseNs)
{
	OutImpulseNs = FVector::ZeroVector;
	if (SkinKind != ESkin::Shapes || ShapeKoCount > 0)
	{
		return 0;
	}
	if (BodyMaterial)
	{
		BodyMaterial->SetVectorParameterValue(TEXT("Color"), Tint);
	}
	// The visor rides on the head as it falls (it stays a part without a body of its own).
	if (Visor && Head && Visor->IsVisible())
	{
		Visor->AttachToComponent(Head, FAttachmentTransformRules::KeepWorldTransform);
	}
	// Kilograms per piece: a body's worth in all, most of it in the trunk.
	struct FShapePiece
	{
		UStaticMeshComponent* Part;
		float Kilograms;
	};
	const FShapePiece ShapePieces[] = {{Body.Get(), 56.f}, {Head.Get(), 6.f}, {Blade.Get(), 3.f}};
	float TotalMass = 0.f;
	for (const FShapePiece& Piece : ShapePieces)
	{
		UStaticMeshComponent* Part = Piece.Part;
		if (!Part || !Part->IsVisible() || !Part->GetStaticMesh() || ShapeKoCount >= static_cast<int32>(UE_ARRAY_COUNT(ShapeKoBodies)))
		{
			continue;
		}
		Part->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
		Part->SetCollisionObjectType(ECC_PhysicsBody);
		Part->SetCollisionResponseToAllChannels(ECR_Block);
		Part->SetCollisionResponseToChannel(ECC_PhysicsBody, ECR_Ignore);
		Part->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
		Part->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
		Part->SetCollisionResponseToChannel(ECC_Visibility, ECR_Ignore);
		Part->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		Part->SetMassOverrideInKg(NAME_None, Piece.Kilograms, true);
		Part->SetLinearDamping(Profile.linearDamping);
		Part->SetAngularDamping(Profile.angularDamping);
		Part->SetSimulatePhysics(true);
		ShapeKoBodies[ShapeKoCount++] = Part;
		TotalMass += Piece.Kilograms;
	}
	if (ShapeKoCount == 0)
	{
		return 0;
	}
	const ftcore::KoBlowImpulse Push = ftcore::koBlowImpulse(TotalMass, KnockbackMetres, Profile.friction, MinSpeed, DirX, DirY, Lift);
	const float Impulse[3] = {Push.x, Push.y, Push.z};
	UStaticMeshComponent* const Struck = ShapeKoBodies[0]; // the body cylinder, the piece a blow meets (or the first let go)
	const float StruckMass = Struck == Body.Get() ? ShapePieces[0].Kilograms : TotalMass / static_cast<float>(ShapeKoCount);
	const ftcore::KoImpulseSplit Split = ftcore::splitKoImpulse(Profile, Impulse, TotalMass, StruckMass);
	const FVector Whole(ftcore::physMetresToCm(Split.wholeDeltaV[0]), ftcore::physMetresToCm(Split.wholeDeltaV[1]),
		ftcore::physMetresToCm(Split.wholeDeltaV[2]));
	for (int32 I = 0; I < ShapeKoCount; ++I)
	{
		ShapeKoBodies[I]->SetPhysicsLinearVelocity(Whole);
	}
	Struck->AddImpulse(FVector(Split.localImpulse[0], Split.localImpulse[1], Split.localImpulse[2]) * ftcore::kPhysCmPerMetre);
	OutImpulseNs = FVector(Push.x, Push.y, Push.z);
	return ShapeKoCount;
}

void AFTArenaFighter::ShapeKoSpeeds(float& OutLinear, float& OutAngular, bool& bOutAnyAwake) const
{
	OutLinear = 0.f;
	OutAngular = 0.f;
	bOutAnyAwake = false;
	for (int32 I = 0; I < ShapeKoCount; ++I)
	{
		const UStaticMeshComponent* Part = ShapeKoBodies[I];
		if (!Part || !Part->IsSimulatingPhysics() || !Part->RigidBodyIsAwake())
		{
			continue;
		}
		bOutAnyAwake = true;
		OutLinear = FMath::Max(OutLinear, static_cast<float>(Part->GetPhysicsLinearVelocity().Size()) / ftcore::kPhysCmPerMetre);
		OutAngular = FMath::Max(OutAngular, static_cast<float>(Part->GetPhysicsAngularVelocityInRadians().Size()));
	}
}

void AFTArenaFighter::SleepShapeKo()
{
	for (int32 I = 0; I < ShapeKoCount; ++I)
	{
		if (ShapeKoBodies[I])
		{
			ShapeKoBodies[I]->PutRigidBodyToSleep();
		}
	}
}

bool AFTArenaFighter::WearLook(const FFTLeadLook& Look)
{
	const FFTLoadedLook Loaded = FTLook::LoadLook(Look, TEXT("FTArenaFighter"));
	if (!Loaded.Body)
	{
		return false;
	}
	Skin->SetSkeletalMesh(Loaded.Body);
	// Turn the body to face the figure's forward (+X).
	Skin->SetRelativeRotation(FRotator(0.0, FTMeshFacing::FacingYaw(*Loaded.Body), 0.0));
	Skin->SetAnimInstanceClass(UFTLocomotionAnimInstance::StaticClass());
	WornFronts = Loaded.Fronts;
	const int32 Cloth = FTLook::AddPieces(*this, *Skin, Loaded.Pieces, Pieces, TEXT("FTArenaFighter"));
	FTLook::AddGrooms(*this, *Skin, Pieces, Look.Grooms, Grooms, TEXT("FTArenaFighter"));
	FTLook::SwapMaterials(*Skin, Pieces, Look.MaterialSwaps, TEXT("FTArenaFighter"));
	if (UFTLocomotionAnimInstance* Anim = Cast<UFTLocomotionAnimInstance>(Skin->GetAnimInstance()))
	{
		Anim->SetBaseClips(Loaded.Clips, true); // with the traversals: the land roll plays the dodge (RollWithClip)
	}
	else
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("FTArenaFighter: no locomotion anim instance; %s stays in the ref pose."), *Look.Name);
	}
	SkinKind = ESkin::Lead;
	TieMeshTicks();
	UE_LOG(LogForgottenThird, Display, TEXT("FTArenaFighter: %s: body %s facing %.0f, %d pieces (%d with cloth), %d grooms, clips from %s."),
		*Look.Name, *Loaded.Body->GetName(), Skin->GetRelativeRotation().Yaw, Pieces.Num(), Cloth, Grooms.Num(), *Loaded.ClipFolder);
	return true;
}

bool AFTArenaFighter::SetupSkinned(USkeletalMesh* Mesh, float HoverMeters, float Scale, float YawOffset, float HeightMeters, bool bBreakPulse)
{
	if (!Mesh)
	{
		return false;
	}
	SkinKind = ESkin::Creature;
	SkinHover = FMath::Max(HoverMeters, 0.f) * 100.f;
	Height = FMath::Max(HeightMeters, 0.5f) * Scale * 100.f + SkinHover;
	// The shapes (the body, head and visor, the weapon arm's blade) are the placeholder: the mesh replaces them.
	Body->SetVisibility(false);
	Head->SetVisibility(false);
	Visor->SetVisibility(false);
	Blade->SetVisibility(false);
	Skin->SetSkeletalMesh(Mesh);
	PulseMaterials.Reset(); // a new mesh: its own materials, made dynamic only for a break tell
	PulseBase.Reset();
	PulseGlow = 0.f;
	if (bBreakPulse)
	{
		MakePulseMaterials();
	}
	Skin->SetAnimInstanceClass(UFTBeatFighterAnimInstance::StaticClass());
	Skin->SetRelativeLocation(FVector(0.0, 0.0, SkinHover));
	Skin->SetRelativeRotation(FRotator(0.0, FTMeshFacing::FacingYaw(*Mesh) + YawOffset, 0.0));
	Skin->SetRelativeScale3D(FVector(Scale));
	Skin->SetVisibility(true);
	TieMeshTicks();
	return true;
}

void AFTArenaFighter::PlayClip(const UAnimSequence* Clip, float Time, bool bLoop, float DeltaSeconds, bool bHoldRoot, float Blend, bool bAdditiveIn)
{
	UFTBeatFighterAnimInstance* Anim = SkinKind == ESkin::Creature ? Cast<UFTBeatFighterAnimInstance>(Skin->GetAnimInstance()) : nullptr;
	if (Anim)
	{
		Anim->SetHoldRoot(bHoldRoot);
		Anim->SetFadeRestart(true); // a second hit while the first one's reaction plays
		Anim->SetPose(Clip, Time, bLoop, DeltaSeconds, Blend > 0.f ? Blend : UFTBeatFighterAnimInstance::BlendSeconds, bAdditiveIn);
	}
}

void AFTArenaFighter::SetTellVisible(bool bVisible)
{
	if (bTellShown == bVisible)
	{
		return;
	}
	bTellShown = bVisible;
	for (int32 I = 0; I < TellSegments; ++I)
	{
		Tell[I]->SetVisibility(bVisible);
	}
}

FVector AFTArenaFighter::GetAnchor() const
{
	return GetActorLocation() + FVector(0.0, 0.0, Height + 45.0);
}

FVector AFTArenaFighter::GetChest() const
{
	return GetActorLocation() + FVector(0.0, 0.0, Height * 0.6);
}

void AFTArenaFighter::SetBladeShown(bool bShown)
{
	if (Blade)
	{
		Blade->SetVisibility(bShown);
	}
}

bool AFTArenaFighter::GetSkinPoint(FName Name, FVector& Out) const
{
	if (SkinKind != ESkin::Creature || !Skin || !Skin->DoesSocketExist(Name))
	{
		return false;
	}
	Out = Skin->GetSocketLocation(Name);
	return true;
}

bool AFTArenaFighter::PrepareCarried(TConstArrayView<FFTCarriedPiece> Split)
{
	USkeletalMesh* Mesh = Skin ? Skin->GetSkeletalMeshAsset() : nullptr;
	if (SkinKind != ESkin::Creature || !Mesh || Carried.Num() > 0)
	{
		return false;
	}
	MakeCarried(Mesh, Split, bSplit);
	return Carried.Num() > 0;
}

bool AFTArenaFighter::SplitCarried(FName HideSlot, TConstArrayView<FFTCarriedPiece> Split)
{
	USkeletalMesh* Mesh = Skin ? Skin->GetSkeletalMeshAsset() : nullptr;
	if (SkinKind != ESkin::Creature || !Mesh || bSplit)
	{
		return false;
	}
	bSplit = true;
	// The swap is two visibility changes on one frame: the piece's sections go and the parts (made hidden by
	// PrepareCarried, else made now) show, so no frame draws neither.
	ShowSlot(Mesh, HideSlot, false);
	if (Carried.Num() > 0)
	{
		for (UStaticMeshComponent* C : Carried)
		{
			if (C)
			{
				C->SetVisibility(true);
			}
		}
	}
	else
	{
		MakeCarried(Mesh, Split, true);
	}
	return true;
}

void AFTArenaFighter::MakePulseMaterials()
{
	PulseMaterials.Reset();
	PulseBase.Reset();
	PulseGlow = 0.f;
	const FHashedMaterialParameterInfo Info(kFighterEmissive);
	const int32 Count = Skin->GetNumMaterials();
	for (int32 M = 0; M < Count; ++M)
	{
		UMaterialInterface* Material = Skin->GetMaterial(M);
		FLinearColor Base = FLinearColor::Black;
		if (!Material || !Material->GetVectorParameterValue(Info, Base))
		{
			continue;
		}
		if (UMaterialInstanceDynamic* Dynamic = Skin->CreateDynamicMaterialInstance(M))
		{
			PulseMaterials.Add(Dynamic);
			PulseBase.Add(Base);
		}
	}
	UE_LOG(LogForgottenThird, Log, TEXT("Arena: %s: the break tell can glow on %d of %d materials (Emissive)."),
		Skin->GetSkeletalMeshAsset() ? *Skin->GetSkeletalMeshAsset()->GetName() : TEXT("?"), PulseMaterials.Num(), Count);
}

void AFTArenaFighter::SetBodyPulse(float Glow)
{
	Glow = FMath::Max(Glow, 0.f);
	if (SkinKind != ESkin::Creature || (Glow == 0.f && PulseGlow == 0.f))
	{
		return;
	}
	PulseGlow = Glow;
	const FLinearColor Warm(1.f, 0.86f, 0.7f);
	for (int32 M = 0; M < PulseMaterials.Num(); ++M)
	{
		if (PulseMaterials[M])
		{
			PulseMaterials[M]->SetVectorParameterValue(kFighterEmissive, PulseBase[M] + Warm * Glow);
		}
	}
}

void AFTArenaFighter::ShowSlot(USkeletalMesh* Mesh, FName HideSlot, bool bShow)
{
	// The whole piece: every LOD's sections drawn with its slot.
	const TArray<FSkeletalMaterial>& Materials = Mesh->GetMaterials();
	const int32 Slot = Materials.IndexOfByPredicate([HideSlot](const FSkeletalMaterial& M) { return M.MaterialSlotName == HideSlot; });
	const FSkeletalMeshRenderData* Render = Mesh->GetResourceForRendering();
	if (Slot == INDEX_NONE || !Render)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("Arena: %s has no material slot %s; the carried piece stays whole on it."), *Mesh->GetName(), *HideSlot.ToString());
	}
	else
	{
		for (int32 Lod = 0; Lod < Render->LODRenderData.Num(); ++Lod)
		{
			const TArray<FSkelMeshRenderSection>& Sections = Render->LODRenderData[Lod].RenderSections;
			for (int32 S = 0; S < Sections.Num(); ++S)
			{
				if (Sections[S].MaterialIndex == Slot)
				{
					Skin->ShowMaterialSection(Slot, S, bShow, Lod);
				}
			}
		}
	}
}

void AFTArenaFighter::MakeCarried(USkeletalMesh* Mesh, TConstArrayView<FFTCarriedPiece> Split, bool bVisible)
{
	// Each part was modelled where it sits in its hand at rest, in the mesh's own space: turned about its centre and moved
	// there by the piece's tweak, then held at that place against the hand's rest pose, so the clip that swings the hand
	// swings it.
	const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
	for (const FFTCarriedPiece& Piece : Split)
	{
		UStaticMesh* Part = LoadObject<UStaticMesh>(nullptr, *Piece.Mesh, nullptr, LOAD_NoWarn | LOAD_Quiet);
		const int32 Bone = Ref.FindBoneIndex(Piece.Bone);
		if (!Part || Bone == INDEX_NONE)
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("Arena: carried part %s (bone %s) is missing; skipped."), *Piece.Mesh, *Piece.Bone.ToString());
			continue;
		}
		const FTransform Hand = FAnimationRuntime::GetComponentSpaceTransformRefPose(Ref, Bone);
		const FVector Centre = Part->GetBounds().Origin;
		const FTransform Rest = FTransform(FQuat::Identity, -Centre)
			* FTransform(Piece.Turn.Quaternion(), Centre + Piece.OffsetMeters * 100.0);
		const FTransform InHand = Rest * Hand.Inverse();
		UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
		C->SetStaticMesh(Part);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetCastShadow(true);
		C->SetupAttachment(Skin, Piece.Bone);
		C->SetRelativeTransform(InHand);
		C->SetVisibility(bVisible);
		C->RegisterComponent();
		Carried.Add(C);
	}
}

void AFTArenaFighter::MendCarried()
{
	if (!bSplit)
	{
		return;
	}
	bSplit = false;
	const USkeletalMesh* Mesh = Skin ? Skin->GetSkeletalMeshAsset() : nullptr;
	const FSkeletalMeshRenderData* Render = Mesh ? Mesh->GetResourceForRendering() : nullptr;
	for (int32 Lod = 0; Render && Lod < Render->LODRenderData.Num(); ++Lod)
	{
		Skin->ShowAllMaterialSections(Lod);
	}
	// The parts stay on their bones, hidden, for the next split.
	for (UStaticMeshComponent* C : Carried)
	{
		if (C)
		{
			C->SetVisibility(false);
		}
	}
}

void AFTArenaFighter::ResetFeet()
{
	AirLift = LastFloorNeed = 0.f; // a restart: no lift kept from a jump
	if (UFTLocomotionAnimInstance* Anim = Cast<UFTLocomotionAnimInstance>(Skin->GetAnimInstance()))
	{
		Anim->ResetFeet();
	}
}

void AFTArenaFighter::PoseAfter(AActor* Host)
{
	UntieMeshTicks();
	PoseHost = Host;
	TieMeshTicks();
}

void AFTArenaFighter::UntieMeshTicks()
{
	if (AActor* Host = PoseHost.Get())
	{
		TInlineComponentArray<USkeletalMeshComponent*> Meshes(this);
		for (USkeletalMeshComponent* Mesh : Meshes)
		{
			Mesh->RemoveTickPrerequisiteActor(Host);
		}
	}
	PoseHost.Reset();
}

void AFTArenaFighter::EndPlay(const EEndPlayReason::Type Reason)
{
	UntieMeshTicks();
	Super::EndPlay(Reason);
}

void AFTArenaFighter::TieMeshTicks()
{
	AActor* Host = PoseHost.Get();
	if (!Host)
	{
		return;
	}
	TInlineComponentArray<USkeletalMeshComponent*> Meshes(this);
	for (USkeletalMeshComponent* Mesh : Meshes)
	{
		Mesh->AddTickPrerequisiteActor(Host); // kept once: a tick's prerequisites are unique
	}
}

namespace
{
// The span of each dash clip played over a locked dodge (clip seconds, back, left, right): from the take-off (both
// balls off the floor) to the landing; the let-go plays the settle as it fades. Not from the crouch before it: blended
// in over the standing pose, the crouch's bent legs put a foot 12 cm under the floor. PROVISIONAL: measured on
// the engine's example dash clips retargeted (the retarget keeps their timing, so one span serves every lead).
struct FDashSpan
{
	float From, To;
};
constexpr FDashSpan kDashSpans[UFTLocomotionAnimInstance::NumDashClips] = {{0.20f, 0.73f}, {0.23f, 0.70f}, {0.27f, 0.77f}};
}

bool AFTArenaFighter::CanSideDash() const
{
#if !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(), TEXT("ArenaNoDash")))
	{
		return false;
	}
#endif
	const UFTLocomotionAnimInstance* Anim =
		SkinKind == ESkin::Lead && Skin ? Cast<UFTLocomotionAnimInstance>(Skin->GetAnimInstance()) : nullptr;
	return Anim && Anim->HasTraversalClip(UFTLocomotionAnimInstance::FirstDashClip + 1) &&
		Anim->HasTraversalClip(UFTLocomotionAnimInstance::FirstDashClip + 2);
}

float AFTArenaFighter::GetReadyAlpha() const
{
	const UFTLocomotionAnimInstance* Anim =
		SkinKind == ESkin::Lead && Skin ? Cast<UFTLocomotionAnimInstance>(Skin->GetAnimInstance()) : nullptr;
	return Anim ? Anim->GetReadyAlpha() : 0.f;
}

bool AFTArenaFighter::RollWithClip(const FFTArenaPose& Pose)
{
	UFTLocomotionAnimInstance* Anim = SkinKind == ESkin::Lead ? Cast<UFTLocomotionAnimInstance>(Skin->GetAnimInstance()) : nullptr;
	const float Dt = GetWorld() ? GetWorld()->GetDeltaSeconds() : 0.f;
	// The roll's floor lift comes down with the clip as it fades out (kRollLiftOut, the traversal's fade), not in one frame.
	constexpr float kRollLiftOut = 0.25f;
	// A locked dodge back from the target keeps facing it: a hop back on the dash clip (the squash without one), not a
	// forward roll. A side dash across it (drawn side-on) leaps to the body's right or left on those dash clips.
	const int32 Dash = Pose.bDodgeBack ? UFTLocomotionAnimInstance::FirstDashClip
		: Pose.DodgeSide > 0 ? UFTLocomotionAnimInstance::FirstDashClip + 2
		: Pose.DodgeSide < 0 ? UFTLocomotionAnimInstance::FirstDashClip + 1
		: INDEX_NONE;
#if UE_BUILD_SHIPPING
	constexpr bool bNoDash = false;
#else
	// -ArenaNoDash: the squash in place of the dash clips, for side-by-side captures.
	static const bool bNoDash = FParse::Param(FCommandLine::Get(), TEXT("ArenaNoDash"));
#endif
	const bool bDash = Dash != INDEX_NONE && Anim && !bNoDash && Anim->HasTraversalClip(Dash);
	// The dashes tightened (chosen): the arc flattened (the body lowered by kDashFlatten of the lower ball's height over
	// its standing height, nothing at take-off or landing, the feet never under) and the trunk pitched back toward
	// upright by kDashUpright degrees. -ArenaDashTall plays the clips as they are, to compare by feel; not in shipping.
#if UE_BUILD_SHIPPING
	constexpr bool bDashTight = true;
#else
	static const bool bDashTight = !FParse::Param(FCommandLine::Get(), TEXT("ArenaDashTall"));
#endif
	constexpr float kDashFlatten = 0.4f, kDashUpright = 15.f;
	if (Anim)
	{
		// Held while the dash plays and while it fades (the pitch goes with the clip's weight), so it does not snap.
		const bool bPlaying = bDash && Pose.bDodging && !Pose.bLying;
		bDashPitched = bDashTight && (bPlaying || (bDashPitched && RollClip < 0 && RollFadeLog > 0.f) ||
										 (bDashPitched && RollClip >= UFTLocomotionAnimInstance::FirstDashClip));
		Anim->SetTraversalTrunkPitch(bDashPitched ? kDashUpright : 0.f); // + stands the hop's trunk up (checked on a capture: - bent it further)
	}
	if (!Anim || !Pose.bDodging || Pose.bLying || (Dash != INDEX_NONE && !bDash))
	{
		if (RollClip >= 0 && Anim)
		{
			// Back up: the clip plays on at the roll's pace as it fades, and the walk may turn under it (the drawn body
			// turning back to the lock).
			Anim->LetGoTraversal(RollRate, true);
		}
		if (RollClip >= 0)
		{
			RollLiftFall = FMath::Abs(RollLift) / kRollLiftOut;
			RollFadeLog = kRollLiftOut;
		}
		RollFadeLog = FMath::Max(0.f, RollFadeLog - Dt);
		// Back to none from either side (a tight dash lowers the body: its lift is under 0).
		RollLift = RollLift > 0.f ? FMath::Max(0.f, RollLift - RollLiftFall * Dt) : FMath::Min(0.f, RollLift + RollLiftFall * Dt);
#if !UE_BUILD_SHIPPING
		if ((RollLift != 0.f || RollFadeLog > 0.f) && FParse::Param(FCommandLine::Get(), TEXT("ArenaRollFloor")))
		{
			auto Over = [this](const TCHAR* Bone)
			{
				return Skin->GetBoneIndex(FName(Bone)) != INDEX_NONE ? Skin->GetBoneLocation(FName(Bone)).Z - GetActorLocation().Z : 0.0;
			};
			UE_LOG(LogForgottenThird, Display, TEXT("Arena roll floor: fading, head %.1f balls %.1f %.1f cm over the floor, lifted %.1f."),
				Over(TEXT("head")), Over(TEXT("ball_l")), Over(TEXT("ball_r")), RollLift);
		}
#endif
		RollClip = -1;
		RollFraction = 0.f;
		bRollPlanFailed = false;
		return false;
	}
	// A roll begun on the tick the last one ended (its fraction starts over) is a new roll: planned afresh.
	const float Fraction = FMath::Clamp(Pose.DodgeFraction, 0.f, 1.f);
	if (Fraction < RollFraction)
	{
		RollClip = -1;
		bRollPlanFailed = false;
	}
	RollFraction = Fraction;
	if (RollClip < 0 && bDash)
	{
		const FDashSpan& Span = kDashSpans[Dash - UFTLocomotionAnimInstance::FirstDashClip];
		RollClip = Dash;
		// Clamped to the clip's own length, so a shorter retarget still plays to its end and never past it.
		const float Length = Anim->TraversalClipLength(Dash);
		RollTo = FMath::Min(Span.To, Length);
		RollFrom = FMath::Min(Span.From, RollTo);
		RollRate = Pose.DodgeTime > 0.f ? (RollTo - RollFrom) / Pose.DodgeTime : 1.f;
		UE_LOG(LogForgottenThird, Display, TEXT("Arena: %s dashes on clip %d, %.2f-%.2f s of %.2f s over %.2f s (x%.2f)."), *GetName(),
			RollClip, RollFrom, RollTo, Length, Pose.DodgeTime, RollRate);
	}
	if (RollClip < 0 && !bRollPlanFailed)
	{
		// A new roll: off the planted foot (the lower ball), the clip from where it is down on the floor to back up,
		// fitted to the roll's time (the rules' time, distance and invulnerability stay); its root is held, so the
		// figure moves only as the rules move it.
		const FName BallL(TEXT("ball_l")), BallR(TEXT("ball_r"));
		int Foot = -1;
		if (Skin->GetBoneIndex(BallL) != INDEX_NONE && Skin->GetBoneIndex(BallR) != INDEX_NONE)
		{
			Foot = Skin->GetBoneLocation(BallL).Z <= Skin->GetBoneLocation(BallR).Z ? 0 : 1;
		}
		const ftcore::TraversalSet& Set = Anim->GetTraversal();
		const ftcore::TraversalPlan Plan = Set.planRoll(0.f, Foot);
		if (!Plan.ok())
		{
			// No roll clip on this skin: the squash for this roll, without planning again every tick.
			bRollPlanFailed = true;
			RollLift = 0.f;
			return false;
		}
		const ftcore::TraversalClipInfo& Info = Set.clip(static_cast<std::size_t>(Plan.clip));
		RollClip = Plan.clip;
		RollFrom = Info.touchdown;
		RollTo = FMath::Clamp(Info.land, RollFrom, Info.length);
		RollRate = Pose.DodgeTime > 0.f ? (RollTo - RollFrom) / Pose.DodgeTime : 1.f;
		UE_LOG(LogForgottenThird, Display, TEXT("Arena: %s rolls on clip %d (foot %d), %.2f-%.2f s over %.2f s (x%.2f)."), *GetName(),
			RollClip, Foot, RollFrom, RollTo, Pose.DodgeTime, RollRate);
	}
	if (RollClip < 0)
	{
		RollLift = 0.f;
		return false;
	}
	// Kept out of the floor: the clip rolls over the head and pushes off a toe a little under the standing floor, so
	// the body is lifted by what the last pose (the clip's, over its held root) has of the balls under their height
	// standing and of the head bone nearer the floor than the skull's back.
	constexpr double kSkullCm = 9.0;
	const FName BallL(TEXT("ball_l")), BallR(TEXT("ball_r")), HeadBone(TEXT("head"));
	ReadFloorBones();
	{
		const double Base = Skin->GetComponentLocation().Z;
		const double Scale = Skin->GetComponentScale().Z;
		double Need = 0.0;
		// A dash keeps its feet on the floor or over it: no lift (what a roll left eases away).
		if (!bDash && Skin->GetBoneIndex(BallL) != INDEX_NONE && Skin->GetBoneIndex(BallR) != INDEX_NONE)
		{
			const double Ball = FMath::Min(Skin->GetBoneLocation(BallL).Z, Skin->GetBoneLocation(BallR).Z) - Base;
			Need = FMath::Max(Need, RollFloorBall * Scale - Ball);
		}
		if (!bDash && Skin->GetBoneIndex(HeadBone) != INDEX_NONE)
		{
			Need = FMath::Max(Need, kSkullCm * Scale - (Skin->GetBoneLocation(HeadBone).Z - Base));
		}
		// A tight dash: lowered by part of the lower ball's height over its standing height (the bones are the clip's,
		// over the skin, so the lowering itself is not in them). It follows the pose's own smooth curve, except that a
		// lift still fading from a roll just before (up to kRollLiftOut) comes down to it at kDashLiftIn, not in one frame.
		if (bDash && bDashTight && Skin->GetBoneIndex(BallL) != INDEX_NONE && Skin->GetBoneIndex(BallR) != INDEX_NONE)
		{
			constexpr float kDashLiftIn = 240.f; // cm/s: faster than the clip's own lowering, so it is caught within ~0.15 s
			const double Ball = FMath::Min(Skin->GetBoneLocation(BallL).Z, Skin->GetBoneLocation(BallR).Z) - Base;
			const float Want = -kDashFlatten * static_cast<float>(FMath::Max(0.0, Ball - RollFloorBall * Scale));
			RollLift = RollLift > Want ? FMath::Max(Want, RollLift - kDashLiftIn * Scale * Dt) : Want;
		}
		else
		{
			// Taken from the last pose, so eased toward: up at most kRollLiftRise, down at most kRollLiftFall (cm/s), no
			// pop from one frame's bones.
			constexpr float kRollLiftRise = 90.f, kRollLiftFall = 45.f;
			const float Want = static_cast<float>(Need);
			RollLift = Want > RollLift ? FMath::Min(Want, RollLift + kRollLiftRise * Scale * Dt)
									   : FMath::Max(Want, RollLift - kRollLiftFall * Scale * Dt);
		}
	}
	Anim->SetTraversal(RollClip, FMath::Lerp(RollFrom, RollTo, Fraction));
#if !UE_BUILD_SHIPPING
	// -ArenaRollFloor: the last evaluated pose's lowest pelvis, head and balls over the floor the figure stands on.
	static const bool bRollFloor = FParse::Param(FCommandLine::Get(), TEXT("ArenaRollFloor"));
	if (bRollFloor)
	{
		const double Base = GetActorLocation().Z;
		auto Over = [this, Base](const TCHAR* Bone)
		{
			return Skin->GetBoneIndex(FName(Bone)) != INDEX_NONE ? Skin->GetBoneLocation(FName(Bone)).Z - Base : 0.0;
		};
		UE_LOG(LogForgottenThird, Display, TEXT("Arena roll floor: %.2f of the roll, pelvis %.1f head %.1f balls %.1f %.1f cm over the floor, lifted %.1f."),
			Fraction, Over(TEXT("pelvis")), Over(TEXT("head")), Over(TEXT("ball_l")), Over(TEXT("ball_r")), RollLift);
	}
#endif
	return true;
}

void AFTArenaFighter::ReadFloorBones()
{
	if (RollFloorBall < 1e8f || !Skin)
	{
		return;
	}
	RollFloorBall = 0.f;
	if (const USkinnedAsset* Asset = Skin->GetSkinnedAsset())
	{
		const FReferenceSkeleton& Ref = Asset->GetRefSkeleton();
		const int32 L = Ref.FindBoneIndex(TEXT("ball_l")), R = Ref.FindBoneIndex(TEXT("ball_r")), H = Ref.FindBoneIndex(TEXT("head"));
		if (L != INDEX_NONE && R != INDEX_NONE)
		{
			RollFloorBall = static_cast<float>(FMath::Min(FAnimationRuntime::GetComponentSpaceTransformRefPose(Ref, L).GetLocation().Z,
				FAnimationRuntime::GetComponentSpaceTransformRefPose(Ref, R).GetLocation().Z));
		}
		if (H != INDEX_NONE)
		{
			StandHead = static_cast<float>(FAnimationRuntime::GetComponentSpaceTransformRefPose(Ref, H).GetLocation().Z);
		}
	}
}

void AFTArenaFighter::ApplyPose(const FFTArenaPose& Pose)
{
	SetActorLocationAndRotation(Pose.Feet, FRotator(0.0, Pose.Yaw, 0.0));

	// The whole body: lean back, crouch and lean along a roll, or lie flat. A skinned enemy's clips do all that, and a
	// lead's land-roll clip its roll.
	const bool bRollClip = RollWithClip(Pose);
	FRotator Lean = FRotator::ZeroRotator;
	FVector Lift = FVector::ZeroVector;
	float Squash = 1.f;
	if (SkinKind == ESkin::Creature)
	{
		// The mesh stands as the clip poses it.
	}
	else if (Pose.bLying)
	{
		Lean.Pitch = 84.0;
		Lift.Z = Radius * 0.7f;
		AirLift = LastFloorNeed = 0.f; // down or dead in the air: no lift kept from the jump
	}
	else
	{
		Lean.Pitch = Pose.LeanBack;
		Lean.Roll = Pose.Wobble;
		// The roll's lift, and as its clip fades out, what is left of it coming down.
		Lift.Z = RollLift;
		// The jump: the arc's height, and on a lead's clips (from the last evaluated pose, over the skin's base, so the
		// lift itself is not in them) the balls kept out of the floor through the push-off and the landing and, in the
		// air, the head carried up the whole arc over its standing height (the clip's own air tucks the legs and drops
		// the head: its root's rise is held). The head's share eases in over the first kHeadEase of the arc and out over
		// its last, where the clip's legs reach for the floor. Eased toward at kAirLiftMove (a blow cutting the jump short
		// brings the body down at that, not in one frame).
		constexpr float kAirLiftMove = 500.f; // cm/s; the arc's own speed is at most 4 * jumpHeight / jumpAir
		constexpr float kHeadEase = 0.3f;
		const float AirDt = GetWorld() ? GetWorld()->GetDeltaSeconds() : 0.f;
		float AirWant = Pose.AirHeight;
		float FloorNeed = 0.f; // the lift that keeps the lower ball on the floor: not eased (the feet never go under)
		if (SkinKind == ESkin::Lead && Skin && Pose.JumpClock >= 0.f)
		{
			ReadFloorBones();
			const FName BallL(TEXT("ball_l")), BallR(TEXT("ball_r")), HeadBone(TEXT("head"));
			const double Base = Skin->GetComponentLocation().Z;
			const double Scale = Skin->GetComponentScale().Z;
			if (Skin->GetBoneIndex(BallL) != INDEX_NONE && Skin->GetBoneIndex(BallR) != INDEX_NONE)
			{
				const double Ball = FMath::Min(Skin->GetBoneLocation(BallL).Z, Skin->GetBoneLocation(BallR).Z) - Base;
				// The pose read is last frame's: through the push-off a foot still dropping is led by its last frame's
				// drop (not on the landing, where the crossfade to the ground clips would overshoot it).
				const float Need = static_cast<float>(RollFloorBall * Scale - Ball);
				FloorNeed = Need + (Pose.bAir ? FMath::Max(0.f, Need - LastFloorNeed) : 0.f);
				LastFloorNeed = Need;
				AirWant = FMath::Max(AirWant, FloorNeed);
			}
			if (Pose.AirFraction >= 0.f && StandHead > 0.f && Skin->GetBoneIndex(HeadBone) != INDEX_NONE)
			{
				const float U = Pose.AirFraction;
				const float W = FMath::SmoothStep(0.f, kHeadEase, U) * FMath::SmoothStep(0.f, kHeadEase, 1.f - U);
				const float Gap = static_cast<float>(StandHead * Scale - (Skin->GetBoneLocation(HeadBone).Z - Base));
				AirWant = FMath::Max(AirWant, Pose.AirHeight + W * FMath::Max(0.f, Gap));
			}
		}
		if (SkinKind == ESkin::Lead && Pose.JumpClock >= 0.f && !Pose.bAir)
		{
			// Landed: the landing's crossfades move the feet a few cm a frame, so the lift follows them smoothed
			// (kGroundLiftTau), the balls let at most kGroundSink under the floor meanwhile; the stand-up eases.
			constexpr float kGroundLiftTau = 0.04f; // s
			constexpr float kGroundSink = 3.f;      // cm
			AirLift += (FMath::Max(AirWant, FloorNeed) - AirLift) * FMath::Min(1.f, AirDt / kGroundLiftTau);
			AirLift = FMath::Max(AirLift, FloorNeed - kGroundSink);
		}
		else
		{
			AirLift = AirWant >= AirLift ? FMath::Min(AirWant, AirLift + kAirLiftMove * AirDt) : FMath::Max(AirWant, AirLift - kAirLiftMove * AirDt);
			AirLift = FMath::Max(AirLift, FloorNeed);
		}
		Lift.Z += AirLift;
#if !UE_BUILD_SHIPPING
		// -ArenaJumpFloor: each frame on the jump's clock and 0.4 s after it, the last evaluated pose's pelvis, head and
		// balls over the floor the figure stands on, and the arc's lift (the jump sheets' floor numbers).
		static const bool bJumpFloor = FParse::Param(FCommandLine::Get(), TEXT("ArenaJumpFloor"));
		if (bJumpFloor && Skin && (Pose.JumpClock >= 0.f || JumpFloorAfter > 0.f))
		{
			JumpFloorAfter = Pose.JumpClock >= 0.f ? 0.4f : FMath::Max(0.f, JumpFloorAfter - AirDt);
			const double Base = GetActorLocation().Z;
			auto Over = [this, Base](const TCHAR* Bone)
			{
				return Skin->GetBoneIndex(FName(Bone)) != INDEX_NONE ? Skin->GetBoneLocation(FName(Bone)).Z - Base : 0.0;
			};
			UE_LOG(LogForgottenThird, Display, TEXT("Arena jump floor: clock %.3f, %s, pelvis %.1f head %.1f balls %.1f %.1f cm over the floor, lifted %.1f."),
				Pose.JumpClock, Pose.bAir ? TEXT("air") : TEXT("ground"), Over(TEXT("pelvis")), Over(TEXT("head")), Over(TEXT("ball_l")),
				Over(TEXT("ball_r")), AirLift);
		}
#endif
		if (!bRollClip && Pose.bDodging)
		{
			const float Arc = FMath::Sin(PI * FMath::Clamp(Pose.DodgeFraction, 0.f, 1.f));
			Squash = 1.f - 0.42f * Arc;
			Lean.Pitch += -28.0 * Pose.DodgeLocal.X * Arc;
			Lean.Roll += 28.0 * Pose.DodgeLocal.Y * Arc;
		}
	}
	Visual->SetRelativeLocationAndRotation(Lift, Lean);
	Visual->SetRelativeScale3D(FVector(1.0, 1.0, Squash));

	if (SkinKind == ESkin::TestHuman)
	{
		const bool bWalk = Pose.Speed > kArenaWalkFrom && !Pose.bLying;
		if (bWalk != bWalking)
		{
			bWalking = bWalk;
			Skin->PlayAnimation(bWalk ? HumanWalk.Get() : HumanIdle.Get(), true);
		}
		if (bWalking)
		{
			Skin->SetPlayRate(FMath::Clamp(Pose.Speed / kArenaHumanWalkSpeed, 0.6f, 2.4f));
		}
	}
	else if (SkinKind == ESkin::Lead)
	{
		// The locomotion blends idle, walk and run from the ground speed (cm/s); the dodge and the guard are the figure's own
		// overlay, and the swings too unless the lead's strike clips play over it (FTLeadWeapons.h). An unknown intent plays
		// no starts or stops.
		if (UFTLocomotionAnimInstance* Anim = Cast<UFTLocomotionAnimInstance>(Skin->GetAnimInstance()))
		{
			Anim->SetGroundSpeed(Pose.bLying || Pose.bDodging ? 0.f : Pose.Speed * 100.f);
			Anim->SetLegYaw(Pose.bLying || Pose.bDodging ? 0.f : Pose.LegYaw);
			if (Pose.bLying && !bWasLying)
			{
				Anim->ResetFeet(); // down: nothing held stays to drag the legs when it stands
			}
			Anim->SetFootLock(Pose.bFootLock && !Pose.bLying && !Pose.bDodging);
			Anim->SetReady(Pose.bReady && !Pose.bLying && !Pose.bDodging && !Pose.bAttacking && !Pose.bAir && Pose.LeanBack <= 0.f,
				Pose.ReadyStance);
			// The jump's clips: take-off, rise and fall while in the air, the land clip at touch-down, fitted to the
			// kit's clock: the take-off's air span to Core's air time, entered for its push-off over the startup, and a
			// standing landing's dip played fast and handed back to the idle kLandHandBack before the landing lock
			// ends, so the idle's crossfade is mostly in by the first free frame (the body stands when it can act).
			if (JumpAirTime > 0.f)
			{
				constexpr float kLandHandBack = 0.09f, kLandRate = 2.5f;
				ftcore::LocoTuning& Tune = Anim->Tuning();
				Tune.jumpAir = JumpAirTime;
				Tune.jumpLead = JumpStartup;
				Tune.landPlay = FMath::Max(0.05f, JumpLandLock - kLandHandBack);
				Tune.landRate = kLandRate;
				// A moving landing crouches about twice as deep: handed back at once, it rises over the crossfade
				// instead of in the last frames before the lock ends.
				Tune.landPlayMoving = 0.02f;
			}
			Anim->SetAir(Pose.bAir && !Pose.bLying, Pose.AirRise);
			// Where the walk heads, so the legs start and stop with the clips made for it (in cm).
			const bool bWalks = !Pose.bLying && !Pose.bDodging && Pose.WantSpeed >= 0.f;
			Anim->SetIntent(bWalks ? Pose.WantSpeed * 100.f : -1.f, bWalks && Pose.StopDistance >= 0.f ? Pose.StopDistance * 100.f : -1.f);
		}
	}
	bWasLying = Pose.bLying;

	// The arm: rest, or the swing through the attack's parts.
	FRotator ArmRotation = kArenaArmRest;
	FVector ArmReach = FVector::ZeroVector;
	if (Pose.bAttacking)
	{
		FRotator Wound, Through;
		ArenaSwingKeys(Pose.Swing, Wound, Through);
		const float T = ArenaEase(Pose.PartFraction);
		switch (static_cast<ftcore::ArenaPart>(Pose.Part))
		{
		case ftcore::ArenaPart::Startup:
			ArmRotation = FighterLerp(kArenaArmRest, Wound, T);
			if (Pose.Swing == EFTArenaSwing::Thrust)
			{
				ArmReach.X = -30.f * T;
			}
			break;
		case ftcore::ArenaPart::Active:
			ArmRotation = FighterLerp(Wound, Through, T);
			if (Pose.Swing == EFTArenaSwing::Thrust)
			{
				ArmReach.X = FMath::Lerp(-30.f, 45.f, T);
			}
			break;
		case ftcore::ArenaPart::Recovery:
			ArmRotation = FighterLerp(Through, kArenaArmRest, T);
			if (Pose.Swing == EFTArenaSwing::Thrust)
			{
				ArmReach.X = FMath::Lerp(45.f, 0.f, T);
			}
			break;
		default:
			break;
		}
	}
	else if (Pose.bHealing)
	{
		ArmRotation = FRotator(35.0, -40.0, 0.0);
	}
	else if (Pose.bGuard)
	{
		ArmRotation = FRotator(60.0, -10.0, 0.0);
	}
	Arm->SetRelativeLocation(FVector(ArmReach.X, Radius * 0.95f, Height * 0.68f));
	Arm->SetRelativeRotation(ArmRotation);

	// The guard plate is an enemy's: a lead guards with what the kit gives (gauntlets, a pistol, a stance), never a shield.
	const bool bShield = !bPlayerFigure && Pose.bGuard && !Pose.bLying;
	if (bShield != bShieldShown)
	{
		bShieldShown = bShield;
		Shield->SetVisibility(bShield);
	}
	if (bShield && ShieldMaterial)
	{
		const FLinearColor ShieldColor = Pose.bParrying ? kArenaShieldParry : kArenaShield;
		if (!ArenaSameColor(ShieldColor, LastShield))
		{
			LastShield = ShieldColor;
			ShieldMaterial->SetVectorParameterValue(TEXT("Color"), ShieldColor);
		}
	}

	if (BodyMaterial && !ArenaSameColor(Pose.Tint, LastTint))
	{
		LastTint = Pose.Tint;
		BodyMaterial->SetVectorParameterValue(TEXT("Color"), Pose.Tint);
	}

	// The floor tell: an arc of short bars at the move's reach, as wide as it sweeps, growing from 40% of the
	// reach to all of it through the startup, then flashing pale as it goes active. A lane (a shot) is two
	// dashed rails instead, its edges, running out from the body and growing the same way.
	const bool bTell = Pose.TellReach > 1.f;
	SetTellVisible(bTell);
	if (bTell && Pose.TellWidth > 1.f)
	{
		const float Reach = Pose.TellReach * (Pose.TellFlash > 0.f ? 1.f : (0.4f + 0.6f * ArenaEase(Pose.TellFraction)));
		const int32 PerRail = TellSegments / 2;
		const float Dash = Reach / static_cast<float>(PerRail);
		for (int32 I = 0; I < TellSegments; ++I)
		{
			const int32 Along = I % PerRail;
			const float Side = (I < PerRail ? 0.5f : -0.5f) * Pose.TellWidth;
			const FVector At(Dash * (static_cast<float>(Along) + 0.5f), Side, 2.0);
			Tell[I]->SetRelativeLocationAndRotation(At, FRotator::ZeroRotator);
			Tell[I]->SetRelativeScale3D(FVector(Dash * 0.7f / 100.f, 0.14f, 0.03f));
		}
	}
	else if (bTell)
	{
		const float Reach = Pose.TellReach * (Pose.TellFlash > 0.f ? 1.f : (0.4f + 0.6f * ArenaEase(Pose.TellFraction)));
		const float Half = FMath::Clamp(Pose.TellHalfAngle, 0.1f, PI);
		const float Step = 2.f * Half / static_cast<float>(TellSegments);
		const float Chord = FMath::Max(10.f, 2.f * Reach * FMath::Sin(Step * 0.5f) + 4.f);
		for (int32 I = 0; I < TellSegments; ++I)
		{
			const float A = -Half + Step * (static_cast<float>(I) + 0.5f);
			const FVector At(Reach * FMath::Cos(A), Reach * FMath::Sin(A), 2.0);
			Tell[I]->SetRelativeLocationAndRotation(At, FRotator(0.0, FMath::RadiansToDegrees(A) + 90.0, 0.0));
			Tell[I]->SetRelativeScale3D(FVector(Chord / 100.f, 0.14f, 0.03f));
		}
	}
	if (bTell)
	{
		if (TellMaterial)
		{
			const FLinearColor Base = Pose.bTellUnblockable ? kFighterTellDodge : kFighterTellBlock;
			const FLinearColor Color = FMath::Lerp(Base, kFighterTellFlash, FMath::Clamp(Pose.TellFlash, 0.f, 1.f));
			if (!ArenaSameColor(Color, LastTell))
			{
				LastTell = Color;
				TellMaterial->SetVectorParameterValue(TEXT("Color"), Color);
			}
		}
	}
}
