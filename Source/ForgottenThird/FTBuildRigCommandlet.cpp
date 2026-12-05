#include "FTBuildRigCommandlet.h"

#include "ForgottenThird.h"
#include "FTLocomotionAnimInstance.h"

#if WITH_EDITOR
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Retargeter/IKRetargeter.h"
#include "RetargetEditor/IKRetargetBatchOperation.h"
#include "RetargetEditor/IKRetargeterController.h"
#include "RetargetEditor/IKRetargeterPoseGenerator.h"
#include "Retargeter/IKRetargetChainMapping.h"
#include "Retargeter/RetargetOps/RootMotionGeneratorOp.h"
#include "Retargeter/RetargetOps/FKChainsOp.h"
#include "Retargeter/RetargetOps/RunIKRigOp.h"
#include "Rig/IKRigDefinition.h"
#include "RigEditor/IKRigAutoCharacterizer.h"
#include "RigEditor/IKRigController.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "ftcore/AnimImport.h"
#include "ftcore/DeleteGuard.h"
#include "ftcore/TwistBake.h"

namespace
{
constexpr double kMoveDegrees = 0.1;
constexpr double kMoveCm = 0.01;

bool Differs(const FTransform& A, const FTransform& B)
{
	return FMath::RadiansToDegrees(A.GetRotation().AngularDistance(B.GetRotation())) > kMoveDegrees
		|| FVector::Dist(A.GetTranslation(), B.GetTranslation()) > kMoveCm;
}

// A bone's component-space transform at Key, composed up the parent chain from the clip's tracks
// (the bind pose where a bone has no track).
FTransform ComponentTransform(const IAnimationDataModel& Model, const FReferenceSkeleton& Skeleton, int32 Bone, int32 Key)
{
	FTransform Result = FTransform::Identity;
	TArray<FTransform> Keys;
	for (int32 B = Bone; B != INDEX_NONE; B = Skeleton.GetParentIndex(B))
	{
		Keys.Reset();
		Model.GetBoneTrackTransforms(Skeleton.GetBoneName(B), Keys);
		const FTransform Local = Keys.IsValidIndex(Key) ? Keys[Key] : Skeleton.GetRefBonePose()[B];
		Result = Result * Local;
	}
	return Result;
}

// A Mixamo skeleton's bone-name prefix ("mixamorig_"), or empty for any other skeleton.
FString MixamoPrefixOf(const FReferenceSkeleton& Skeleton)
{
	std::vector<std::string> Names;
	Names.reserve(Skeleton.GetNum());
	for (int32 Bone = 0; Bone < Skeleton.GetNum(); ++Bone)
	{
		Names.emplace_back(TCHAR_TO_UTF8(*Skeleton.GetBoneName(Bone).ToString()));
	}
	std::string Prefix;
	return ftcore::animimport::MixamoPrefix(Names, Prefix) ? FString(UTF8_TO_TCHAR(Prefix.c_str())) : FString();
}

// The bone standing for a UE mannequin bone (pelvis, head, upperarm_l...): that name, else on a Mixamo skeleton (Prefix
// not empty) its Mixamo counterpart. INDEX_NONE when neither is there.
int32 FindBone(const FReferenceSkeleton& Skeleton, const FString& Prefix, const TCHAR* Name)
{
	const int32 Bone = Skeleton.FindBoneIndex(Name);
	if (Bone != INDEX_NONE || Prefix.IsEmpty())
	{
		return Bone;
	}
	const char* Mixamo = ftcore::animimport::MixamoBoneFor(TCHAR_TO_UTF8(Name));
	return Mixamo ? Skeleton.FindBoneIndex(*(Prefix + UTF8_TO_TCHAR(Mixamo))) : INDEX_NONE;
}

// The ref pose in component space, one transform per bone.
TArray<FTransform> RefComponentPose(const FReferenceSkeleton& Skeleton)
{
	TArray<FTransform> Pose;
	Pose.SetNum(Skeleton.GetNum());
	for (int32 Bone = 0; Bone < Skeleton.GetNum(); ++Bone)
	{
		const int32 Parent = Skeleton.GetParentIndex(Bone);
		Pose[Bone] = Parent == INDEX_NONE ? Skeleton.GetRefBonePose()[Bone] : Skeleton.GetRefBonePose()[Bone] * Pose[Parent];
	}
	return Pose;
}

// The way a body faces in its ref pose: degrees from +Y (toward +X positive) of its feet's foot-to-ball lines, summed.
double FacingYaw(const FReferenceSkeleton& Skeleton, const FString& Prefix)
{
	const TArray<FTransform> Ref = RefComponentPose(Skeleton);
	FVector Sum = FVector::ZeroVector;
	static const TCHAR* const Feet[][2] = {{TEXT("foot_l"), TEXT("ball_l")}, {TEXT("foot_r"), TEXT("ball_r")}};
	for (const auto& Foot : Feet)
	{
		const int32 A = FindBone(Skeleton, Prefix, Foot[0]), B = FindBone(Skeleton, Prefix, Foot[1]);
		if (A != INDEX_NONE && B != INDEX_NONE)
		{
			Sum += (Ref[B].GetTranslation() - Ref[A].GetTranslation()).GetSafeNormal2D();
		}
	}
	return Sum.IsNearlyZero() ? 0.0 : FMath::RadiansToDegrees(FMath::Atan2(Sum.X, Sum.Y));
}

// Every bone's component-space transform at every key (bone-major: [Bone * Keys + Key]), each track read once.
TArray<FTransform> AllComponentPoses(const IAnimationDataModel& Model, const FReferenceSkeleton& Skeleton, int32 Keys)
{
	TArray<FTransform> Out;
	Out.SetNum(Skeleton.GetNum() * Keys);
	TArray<FTransform> Track;
	for (int32 Bone = 0; Bone < Skeleton.GetNum(); ++Bone)
	{
		Track.Reset();
		Model.GetBoneTrackTransforms(Skeleton.GetBoneName(Bone), Track);
		const int32 Parent = Skeleton.GetParentIndex(Bone);
		for (int32 Key = 0; Key < Keys; ++Key)
		{
			const FTransform Local = Track.IsValidIndex(Key) ? Track[Key] : Skeleton.GetRefBonePose()[Bone];
			Out[Bone * Keys + Key] = Parent == INDEX_NONE ? Local : Local * Out[Parent * Keys + Key];
		}
	}
	return Out;
}

// Logs a mesh's proportions in its ref pose (cm, left and right averaged), for comparing two rigs: upper arm, forearm,
// thigh, shin, foot (ankle to ball), clavicle (to the shoulder), pelvis to neck, neck to head, pelvis and head heights,
// shoulder and hip widths, and the way it faces.
void LogProportions(const USkeletalMesh& Mesh)
{
	const FReferenceSkeleton& Skeleton = Mesh.GetRefSkeleton();
	const FString Prefix = MixamoPrefixOf(Skeleton);
	const TArray<FTransform> Ref = RefComponentPose(Skeleton);
	auto Pos = [&](const TCHAR* Name, FVector& Out)
	{
		const int32 Bone = FindBone(Skeleton, Prefix, Name);
		if (Bone != INDEX_NONE)
		{
			Out = Ref[Bone].GetTranslation();
		}
		return Bone != INDEX_NONE;
	};
	auto Span = [&](const TCHAR* A, const TCHAR* B)
	{
		FVector P, Q;
		return Pos(A, P) && Pos(B, Q) ? FVector::Dist(P, Q) : -1.0;
	};
	auto Both = [&](const TCHAR* A, const TCHAR* B)
	{
		const double L = Span(*(FString(A) + TEXT("_l")), *(FString(B) + TEXT("_l")));
		const double R = Span(*(FString(A) + TEXT("_r")), *(FString(B) + TEXT("_r")));
		return L < 0.0 || R < 0.0 ? -1.0 : 0.5 * (L + R);
	};
	FVector Pelvis = FVector::ZeroVector, Head = FVector::ZeroVector;
	Pos(TEXT("pelvis"), Pelvis);
	Pos(TEXT("head"), Head);
	UE_LOG(LogForgottenThird, Display,
		TEXT("FTBuildRig: proportions %s%s: upper arm %.2f, forearm %.2f, thigh %.2f, shin %.2f, foot %.2f, clavicle %.2f, pelvis-neck %.2f, neck-head %.2f, pelvis height %.2f, head height %.2f, shoulders %.2f, hips %.2f cm; faces %.1f deg from +Y"),
		*Mesh.GetName(), Prefix.IsEmpty() ? TEXT("") : *(TEXT(" (Mixamo, prefix ") + Prefix + TEXT(")")), Both(TEXT("upperarm"), TEXT("lowerarm")),
		Both(TEXT("lowerarm"), TEXT("hand")), Both(TEXT("thigh"), TEXT("calf")), Both(TEXT("calf"), TEXT("foot")), Both(TEXT("foot"), TEXT("ball")),
		Both(TEXT("clavicle"), TEXT("upperarm")), Span(TEXT("pelvis"), TEXT("neck_01")), Span(TEXT("neck_01"), TEXT("head")), Pelvis.Z, Head.Z,
		Span(TEXT("upperarm_l"), TEXT("upperarm_r")), Span(TEXT("thigh_l"), TEXT("thigh_r")), FacingYaw(Skeleton, Prefix));
}

// Logs the clip's gait as the game measures it at load (UFTLocomotionAnimInstance::MeasureClip):
// the planted feet's ground speed relative to the root bone (the capsule speed at which the clip
// plays at rate 1 with no sliding), strides per loop and where the left foot plants; and the
// root's own speed, which for a clip with root motion should match the ground speed.
void LogFootSpeed(const UAnimSequence& Clip, const FReferenceSkeleton& Skeleton)
{
	const IAnimationDataModel* Model = Clip.GetDataModel();
	const int32 Frames = Model ? Model->GetNumberOfKeys() : 0;
	const double Length = Model ? Model->GetPlayLength() : 0.0;
	if (Frames < 3 || Length <= 0.0)
	{
		return;
	}
	const ftcore::LocoClipInfo Gait = UFTLocomotionAnimInstance::MeasureClip(Clip);
	if (Gait.groundSpeed <= 0.f)
	{
		return;
	}
	auto Travel = [&](int32 Bone)
	{
		return (ComponentTransform(*Model, Skeleton, Bone, Frames - 1).GetTranslation() - ComponentTransform(*Model, Skeleton, Bone, 0).GetTranslation())
				   .Size2D()
			/ Length;
	};
	// The pelvis carries the body: its travel should match the root's, or the root runs ahead of the feet.
	const int32 Pelvis = Skeleton.FindBoneIndex(TEXT("pelvis"));
	UE_LOG(LogForgottenThird, Display,
		TEXT("FTBuildRig: clip %s gait: ground speed %.0f cm/s (feet %.0f, %.0f sideways), %d strides per loop, left plant at %.2f, root motion %.0f cm/s, pelvis %.0f cm/s"),
		*Clip.GetName(), Gait.groundSpeed, Gait.footSpeed, Gait.footSide, Gait.cycles, Gait.leftPlant, Travel(0),
		Pelvis != INDEX_NONE ? Travel(Pelvis) : 0.0);
}

// Logs how far a clip turns, on the root bone and on the pelvis (component space, first to last
// frame), and the root's travel. A turn or pivot the game plays as root motion needs the yaw on the
// root; skipped for clips that turn less than 5 degrees.
void LogTurn(const UAnimSequence& Clip, const FReferenceSkeleton& Skeleton)
{
	const IAnimationDataModel* Model = Clip.GetDataModel();
	const int32 Frames = Model ? Model->GetNumberOfKeys() : 0;
	const int32 Pelvis = Skeleton.FindBoneIndex(TEXT("pelvis"));
	if (Frames < 2 || Pelvis == INDEX_NONE)
	{
		return;
	}
	// Summed frame to frame, so a half turn keeps its sign.
	TArray<double> RootYaw;
	RootYaw.SetNumZeroed(Frames);
	double PelvisYaw = 0.0;
	for (int32 F = 1; F < Frames; ++F)
	{
		auto Step = [&](int32 Bone)
		{
			const FQuat A = ComponentTransform(*Model, Skeleton, Bone, F - 1).GetRotation();
			const FQuat B = ComponentTransform(*Model, Skeleton, Bone, F).GetRotation();
			return FMath::RadiansToDegrees((B * A.Inverse()).GetTwistAngle(FVector::UpVector));
		};
		RootYaw[F] = RootYaw[F - 1] + Step(0);
		PelvisYaw += Step(Pelvis);
	}
	const double Turn = RootYaw.Last();
	if (FMath::Abs(Turn) < 5.0 && FMath::Abs(PelvisYaw) < 5.0)
	{
		return;
	}
	// When the root has turned 10%, half and 90% of the way, and its speed over the first and last tenth.
	const double Length = Model->GetPlayLength();
	auto TimeAt = [&](double Share)
	{
		for (int32 F = 0; F < Frames; ++F)
		{
			if (FMath::Abs(RootYaw[F]) >= FMath::Abs(Turn) * Share)
			{
				return Length * F / (Frames - 1);
			}
		}
		return Length;
	};
	const int32 Tenth = FMath::Max(1, (Frames - 1) / 10);
	auto Speed = [&](int32 From)
	{
		return (ComponentTransform(*Model, Skeleton, 0, From + Tenth).GetTranslation() - ComponentTransform(*Model, Skeleton, 0, From).GetTranslation()).Size2D()
			/ (Length * Tenth / (Frames - 1));
	};
	const FVector Travel = ComponentTransform(*Model, Skeleton, 0, Frames - 1).GetTranslation() - ComponentTransform(*Model, Skeleton, 0, 0).GetTranslation();
	UE_LOG(LogForgottenThird, Display,
		TEXT("FTBuildRig: clip %s turn: root %.0f deg (10%% at %.2f s, half at %.2f, 90%% at %.2f of %.2f), pelvis %.0f deg, root travels %.0f cm (%.0f, %.0f), %.0f cm/s at first, %.0f at last"),
		*Clip.GetName(), Turn, TimeAt(0.1), TimeAt(0.5), TimeAt(0.9), Length, PelvisYaw, Travel.Size2D(), Travel.X, Travel.Y, Speed(0),
		Speed(Frames - 1 - Tenth));
}

// The root bone's turn away from its ref pose. Some rigs (the user's Tripo ones) carry a rest rotation on the root, so
// measuring in the root's own frame would turn every vector by it; unrotating by this turn keeps a turning clip's lean
// forward and leaves the ref pose's axes as the component's. On a root that rests unrotated (the UE mannequins) the two
// are the same.
FQuat RootTurn(const FQuat& RootNow, const FReferenceSkeleton& Skeleton)
{
	return RootNow * Skeleton.GetRefBonePose()[0].GetRotation().Inverse();
}

// Joint angles of a clip at a share of its length, from component-space bone positions (not local
// rotations, which depend on each rig's bone roll): elbow and knee bend (0 = straight), upper arm
// raised from hanging down (90 = level), and the pelvis-to-head line's lean forward (+X) and sideways.
// Also the neck_01-to-head line's lean forward, and how far the head is turned chin down from its own
// rest (its rotation against the ref pose's, applied to the way the body faces).
// Facing: Lean, Side, Neck, ChinDown and Hand are read as if the body's ref pose faces +Y once the root's turn is taken
// out (RootTurn). Unlike LimbDirections they don't correct for FacingYaw, so on a body that rests facing elsewhere they
// come out turned by that angle (a forward lean leaks into Side). Elbow, Knee and Arm don't depend on facing.
struct FPoseAngles
{
	double Elbow[2] = {}, Arm[2] = {}, Knee[2] = {}, Lean = 0.0, Side = 0.0, Neck = 0.0, ChinDown = 0.0;
	// Each hand from its shoulder in the root's frame (RootTurn, cm): forward, out to its own side, and up.
	FVector Hand[2];
	bool bValid = false;
};

FPoseAngles MeasurePose(const UAnimSequence& Clip, double Share)
{
	FPoseAngles Pose;
	const IAnimationDataModel* Model = Clip.GetDataModel();
	const USkeleton* Skel = Clip.GetSkeleton();
	if (!Model || !Skel || Model->GetNumberOfKeys() < 1)
	{
		return Pose;
	}
	const FReferenceSkeleton& Skeleton = Skel->GetReferenceSkeleton();
	const FString Prefix = MixamoPrefixOf(Skeleton);
	const int32 Key = FMath::RoundToInt(Share * (Model->GetNumberOfKeys() - 1));
	auto At = [&](const TCHAR* Name, FVector& Out)
	{
		const int32 Bone = FindBone(Skeleton, Prefix, Name);
		if (Bone != INDEX_NONE)
		{
			Out = ComponentTransform(*Model, Skeleton, Bone, Key).GetTranslation();
		}
		return Bone != INDEX_NONE;
	};
	auto Bend = [](const FVector& A, const FVector& B, const FVector& C)
	{
		return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(((B - A).GetSafeNormal() | (C - B).GetSafeNormal()), -1.0, 1.0)));
	};
	const TCHAR* Sides[2] = {TEXT("_l"), TEXT("_r")};
	FVector Pelvis, Head;
	bool bOk = At(TEXT("pelvis"), Pelvis) && At(TEXT("head"), Head);
	const FQuat Root = RootTurn(ComponentTransform(*Model, Skeleton, 0, Key).GetRotation(), Skeleton);
	for (int32 S = 0; S < 2 && bOk; ++S)
	{
		FVector Upper, Lower, Hand, Thigh, Calf, Foot;
		bOk = At(*(FString(TEXT("upperarm")) + Sides[S]), Upper) && At(*(FString(TEXT("lowerarm")) + Sides[S]), Lower)
			&& At(*(FString(TEXT("hand")) + Sides[S]), Hand) && At(*(FString(TEXT("thigh")) + Sides[S]), Thigh)
			&& At(*(FString(TEXT("calf")) + Sides[S]), Calf) && At(*(FString(TEXT("foot")) + Sides[S]), Foot);
		if (bOk)
		{
			Pose.Elbow[S] = Bend(Upper, Lower, Hand);
			Pose.Knee[S] = Bend(Thigh, Calf, Foot);
			Pose.Arm[S] = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(((Lower - Upper).GetSafeNormal() | FVector::DownVector), -1.0, 1.0)));
			// UE mannequins face +Y with their left side at +X.
			const FVector H = Root.UnrotateVector(Hand - Upper);
			Pose.Hand[S] = FVector(H.Y, S == 0 ? H.X : -H.X, H.Z);
		}
	}
	if (bOk)
	{
		// Measured in the root's frame at that key (RootTurn), so a turning clip's lean stays forward.
		const FVector Up = Root.UnrotateVector(Head - Pelvis).GetSafeNormal();
		Pose.Lean = FMath::RadiansToDegrees(FMath::Atan2(Up.Y, Up.Z)); // UE mannequins face +Y
		Pose.Side = FMath::RadiansToDegrees(FMath::Atan2(Up.X, Up.Z));
		Pose.bValid = true;
		FVector Neck;
		const int32 HeadBone = FindBone(Skeleton, Prefix, TEXT("head"));
		if (At(TEXT("neck_01"), Neck))
		{
			const FVector N = Root.UnrotateVector(Head - Neck).GetSafeNormal();
			Pose.Neck = FMath::RadiansToDegrees(FMath::Atan2(N.Y, N.Z));
		}
		FQuat RefHead = FQuat::Identity;
		for (int32 Bone = HeadBone; Bone != INDEX_NONE; Bone = Skeleton.GetParentIndex(Bone))
		{
			RefHead = Skeleton.GetRefBonePose()[Bone].GetRotation() * RefHead;
		}
		const FQuat Turned = ComponentTransform(*Model, Skeleton, HeadBone, Key).GetRotation() * RefHead.Inverse();
		const FVector Face = Root.UnrotateVector(Turned.RotateVector(FVector::YAxisVector));
		Pose.ChinDown = FMath::RadiansToDegrees(FMath::Atan2(-Face.Z, Face.Y));
	}
	return Pose;
}

// The limbs whose directions -ComparePose compares, by UE mannequin bone names (a Mixamo skeleton's stand in for them).
struct FLimb
{
	const TCHAR* Name;
	const TCHAR* From;
	const TCHAR* To;
};

const FLimb kLimbs[] = {
	{TEXT("clavicle_l"), TEXT("clavicle_l"), TEXT("upperarm_l")},
	{TEXT("clavicle_r"), TEXT("clavicle_r"), TEXT("upperarm_r")},
	{TEXT("upperarm_l"), TEXT("upperarm_l"), TEXT("lowerarm_l")},
	{TEXT("upperarm_r"), TEXT("upperarm_r"), TEXT("lowerarm_r")},
	{TEXT("forearm_l"), TEXT("lowerarm_l"), TEXT("hand_l")},
	{TEXT("forearm_r"), TEXT("lowerarm_r"), TEXT("hand_r")},
	{TEXT("thigh_l"), TEXT("thigh_l"), TEXT("calf_l")},
	{TEXT("thigh_r"), TEXT("thigh_r"), TEXT("calf_r")},
	{TEXT("shin_l"), TEXT("calf_l"), TEXT("foot_l")},
	{TEXT("shin_r"), TEXT("calf_r"), TEXT("foot_r")},
	{TEXT("foot_l"), TEXT("foot_l"), TEXT("ball_l")},
	{TEXT("foot_r"), TEXT("foot_r"), TEXT("ball_r")},
	{TEXT("spine"), TEXT("pelvis"), TEXT("neck_01")},
	{TEXT("neck"), TEXT("neck_01"), TEXT("head")},
};

// Each limb's direction at a share of the clip: a unit vector in the root's frame, turned so the body's ref pose faces
// +Y (FacingYaw); zero where the skeleton lacks a bone.
void LimbDirections(const UAnimSequence& Clip, double Share, TArray<FVector>& Out)
{
	Out.Init(FVector::ZeroVector, UE_ARRAY_COUNT(kLimbs));
	const IAnimationDataModel* Model = Clip.GetDataModel();
	const USkeleton* Skel = Clip.GetSkeleton();
	if (!Model || !Skel || Model->GetNumberOfKeys() < 1)
	{
		return;
	}
	const FReferenceSkeleton& Skeleton = Skel->GetReferenceSkeleton();
	const FString Prefix = MixamoPrefixOf(Skeleton);
	const FQuat Facing(FVector::UpVector, FMath::DegreesToRadians(FacingYaw(Skeleton, Prefix)));
	const int32 Key = FMath::RoundToInt(Share * (Model->GetNumberOfKeys() - 1));
	const FQuat Root = RootTurn(ComponentTransform(*Model, Skeleton, 0, Key).GetRotation(), Skeleton);
	for (int32 L = 0; L < UE_ARRAY_COUNT(kLimbs); ++L)
	{
		const int32 A = FindBone(Skeleton, Prefix, kLimbs[L].From), B = FindBone(Skeleton, Prefix, kLimbs[L].To);
		if (A != INDEX_NONE && B != INDEX_NONE)
		{
			const FVector D = ComponentTransform(*Model, Skeleton, B, Key).GetTranslation() - ComponentTransform(*Model, Skeleton, A, Key).GetTranslation();
			Out[L] = Facing.RotateVector(Root.UnrotateVector(D)).GetSafeNormal();
		}
	}
}

// -ComparePose=<source clip>,<retargeted clip>[,<retargeted clip>...]: logs both clips' joint angles
// at ten points through each (-PoseSteps=<n> for more), so a retarget that straightens the arms or legs
// shows as numbers; then each retargeted clip's limb directions against the source's, the worst per point
// and over the clip. The lean, side, neck, chin and hand columns assume a body that rests facing +Y (FPoseAngles);
// the limb directions correct for facing.
int32 ComparePoses(const FString& List, int32 Steps)
{
	TArray<FString> Paths;
	List.ParseIntoArray(Paths, TEXT(","));
	TArray<UAnimSequence*> Clips;
	for (const FString& Path : Paths)
	{
		UAnimSequence* Clip = LoadObject<UAnimSequence>(nullptr, *Path);
		if (!Clip)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: couldn't load %s."), *Path);
			return 1;
		}
		Clips.Add(Clip);
	}
	Steps = FMath::Max(Steps, 1);
	for (int32 I = 0; I <= Steps; ++I)
	{
		for (const UAnimSequence* Clip : Clips)
		{
			const double Share = static_cast<double>(I) / Steps;
			const FPoseAngles P = MeasurePose(*Clip, Share);
			UE_LOG(LogForgottenThird, Display,
				TEXT("FTBuildRig: pose %.3f %-48s elbow %5.0f %5.0f  arm %5.0f %5.0f  knee %5.0f %5.0f  lean %5.0f side %5.0f  neck %5.1f chin %5.1f  hand L %4.0f %4.0f %4.0f  R %4.0f %4.0f %4.0f%s"),
				Share, *Clip->GetName(), P.Elbow[0], P.Elbow[1], P.Arm[0], P.Arm[1], P.Knee[0], P.Knee[1], P.Lean, P.Side, P.Neck, P.ChinDown,
				P.Hand[0].X, P.Hand[0].Y, P.Hand[0].Z, P.Hand[1].X, P.Hand[1].Y, P.Hand[1].Z, P.bValid ? TEXT("") : TEXT(" (missing bones)"));
		}
	}
	// Limb directions: each later clip against the first (the source), in the root's frame with each body turned to face
	// +Y. Directions, not positions, so the bodies' sizes don't count; what is left is the retarget's doing, including its
	// IK reaching for goals that were placed for the other body's proportions.
	for (int32 C = 1; C < Clips.Num(); ++C)
	{
		double Worst = 0.0, WorstShare = 0.0;
		const TCHAR* WorstLimb = TEXT("none");
		TArray<double> LimbMax;
		LimbMax.Init(0.0, UE_ARRAY_COUNT(kLimbs));
		TArray<FVector> From, To;
		for (int32 I = 0; I <= Steps; ++I)
		{
			const double Share = static_cast<double>(I) / Steps;
			LimbDirections(*Clips[0], Share, From);
			LimbDirections(*Clips[C], Share, To);
			double StepWorst = 0.0;
			const TCHAR* StepLimb = TEXT("none");
			int32 Compared = 0;
			for (int32 L = 0; L < UE_ARRAY_COUNT(kLimbs); ++L)
			{
				if (From[L].IsZero() || To[L].IsZero())
				{
					continue;
				}
				++Compared;
				const double Angle = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(From[L] | To[L], -1.0, 1.0)));
				LimbMax[L] = FMath::Max(LimbMax[L], Angle);
				if (Angle > StepWorst)
				{
					StepWorst = Angle;
					StepLimb = kLimbs[L].Name;
				}
			}
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig: limbs %.3f %-48s worst %-10s %5.1f deg (%d limbs compared)"), Share,
				*Clips[C]->GetName(), StepLimb, StepWorst, Compared);
			if (StepWorst > Worst)
			{
				Worst = StepWorst;
				WorstLimb = StepLimb;
				WorstShare = Share;
			}
		}
		FString PerLimb;
		for (int32 L = 0; L < UE_ARRAY_COUNT(kLimbs); ++L)
		{
			PerLimb += FString::Printf(TEXT(" %s %.1f"), kLimbs[L].Name, LimbMax[L]);
		}
		UE_LOG(LogForgottenThird, Display,
			TEXT("FTBuildRig: limb directions %s against %s: worst %.1f deg (%s at %.3f) over %d points; faces %.1f and %.1f deg from +Y; max per limb:%s"),
			*Clips[C]->GetName(), *Clips[0]->GetName(), Worst, WorstLimb, WorstShare, Steps + 1,
			FacingYaw(Clips[0]->GetSkeleton()->GetReferenceSkeleton(), MixamoPrefixOf(Clips[0]->GetSkeleton()->GetReferenceSkeleton())),
			FacingYaw(Clips[C]->GetSkeleton()->GetReferenceSkeleton(), MixamoPrefixOf(Clips[C]->GetSkeleton()->GetReferenceSkeleton())), *PerLimb);
	}
	return 0;
}

// -GapCheck=<clip>[,<clip>...]: the clip checks of the animation gap list (ANIMATION_GAPS_1115 section 6), one line per
// clip, all in component space:
//  - loop seam (item 3): each bone's first against last key, the largest position (cm) and rotation (degrees) gap and
//    the bone; and the velocity there, the first step against the last (cm and degrees per frame);
//  - turn (item 4): the root bone's yaw and the hip line's (thigh_l to thigh_r) yaw, last key against first;
//  - travel: the root's and the pelvis's, first to last;
//  - feet (item 5): the feet's and balls' lowest point against their own ref-pose height (below 0 = lower than standing
//    on the floor), the bone and when, and the lowest height above the root.
int32 GapCheck(const FString& List)
{
	TArray<FString> Paths;
	List.ParseIntoArray(Paths, TEXT(","));
	int32 Failed = 0;
	for (const FString& Path : Paths)
	{
		const UAnimSequence* Clip = LoadObject<UAnimSequence>(nullptr, *Path);
		const IAnimationDataModel* Model = Clip ? Clip->GetDataModel() : nullptr;
		const USkeleton* Skel = Clip ? Clip->GetSkeleton() : nullptr;
		const int32 Keys = Model ? Model->GetNumberOfKeys() : 0;
		if (!Model || !Skel || Keys < 3)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: couldn't load %s with 3 keys or more and a skeleton."), *Path);
			++Failed;
			continue;
		}
		const FReferenceSkeleton& Skeleton = Skel->GetReferenceSkeleton();
		const FString Prefix = MixamoPrefixOf(Skeleton);
		const TArray<FTransform> Pose = AllComponentPoses(*Model, Skeleton, Keys);
		const TArray<FTransform> Ref = RefComponentPose(Skeleton);
		auto At = [&](int32 Bone, int32 Key) -> const FTransform& { return Pose[Bone * Keys + Key]; };
		auto Degrees = [](const FQuat& A, const FQuat& B) { return FMath::RadiansToDegrees(A.AngularDistance(B)); };

		double SeamPos = 0.0, SeamRot = 0.0, VelPos = 0.0, VelRot = 0.0;
		int32 SeamPosBone = 0, SeamRotBone = 0, VelPosBone = 0, VelRotBone = 0;
		const int32 Last = Keys - 1;
		for (int32 Bone = 0; Bone < Skeleton.GetNum(); ++Bone)
		{
			const double P = FVector::Dist(At(Bone, 0).GetTranslation(), At(Bone, Last).GetTranslation());
			const double R = Degrees(At(Bone, 0).GetRotation(), At(Bone, Last).GetRotation());
			const FVector V0 = At(Bone, 1).GetTranslation() - At(Bone, 0).GetTranslation();
			const FVector V1 = At(Bone, Last).GetTranslation() - At(Bone, Last - 1).GetTranslation();
			const FQuat W0 = At(Bone, 1).GetRotation() * At(Bone, 0).GetRotation().Inverse();
			const FQuat W1 = At(Bone, Last).GetRotation() * At(Bone, Last - 1).GetRotation().Inverse();
			const double VP = FVector::Dist(V0, V1), VR = Degrees(W0, W1);
			auto Keep = [Bone](double Value, double& Max, int32& MaxBone)
			{
				if (Value > Max)
				{
					Max = Value;
					MaxBone = Bone;
				}
			};
			Keep(P, SeamPos, SeamPosBone);
			Keep(R, SeamRot, SeamRotBone);
			Keep(VP, VelPos, VelPosBone);
			Keep(VR, VelRot, VelRotBone);
		}

		const double RootYaw = FMath::RadiansToDegrees((At(0, Last).GetRotation() * At(0, 0).GetRotation().Inverse()).GetTwistAngle(FVector::UpVector));
		double HipYaw = 0.0;
		const int32 ThighL = FindBone(Skeleton, Prefix, TEXT("thigh_l")), ThighR = FindBone(Skeleton, Prefix, TEXT("thigh_r"));
		if (ThighL != INDEX_NONE && ThighR != INDEX_NONE)
		{
			const FVector A = At(ThighR, 0).GetTranslation() - At(ThighL, 0).GetTranslation();
			const FVector B = At(ThighR, Last).GetTranslation() - At(ThighL, Last).GetTranslation();
			HipYaw = FMath::RadiansToDegrees(FMath::Atan2(A.X * B.Y - A.Y * B.X, A.X * B.X + A.Y * B.Y));
		}
		const FVector RootTravel = At(0, Last).GetTranslation() - At(0, 0).GetTranslation();
		const int32 Pelvis = FindBone(Skeleton, Prefix, TEXT("pelvis"));
		const double PelvisTravel = Pelvis != INDEX_NONE ? (At(Pelvis, Last).GetTranslation() - At(Pelvis, 0).GetTranslation()).Size2D() : -1.0;

		double Below = TNumericLimits<double>::Max(), Lowest = TNumericLimits<double>::Max();
		int32 BelowBone = INDEX_NONE, BelowKey = 0;
		for (const TCHAR* Name : {TEXT("foot_l"), TEXT("foot_r"), TEXT("ball_l"), TEXT("ball_r")})
		{
			const int32 Bone = FindBone(Skeleton, Prefix, Name);
			if (Bone == INDEX_NONE)
			{
				continue;
			}
			const double RefAbove = Ref[Bone].GetTranslation().Z - Ref[0].GetTranslation().Z;
			for (int32 Key = 0; Key < Keys; ++Key)
			{
				// From the root, unturned by the root's turn from its ref pose (RootTurn), against the ref pose's height above the root.
				const FVector P = RootTurn(At(0, Key).GetRotation(), Skeleton).UnrotateVector(At(Bone, Key).GetTranslation() - At(0, Key).GetTranslation());
				Lowest = FMath::Min(Lowest, P.Z);
				if (P.Z - RefAbove < Below)
				{
					Below = P.Z - RefAbove;
					BelowBone = Bone;
					BelowKey = Key;
				}
			}
		}
		const double Length = Model->GetPlayLength();
		auto Name = [&](int32 Bone) { return Bone != INDEX_NONE ? Skeleton.GetBoneName(Bone).ToString() : FString(TEXT("none")); };
		UE_LOG(LogForgottenThird, Display,
			TEXT("FTBuildRig: gap %s: %d keys, %.2f s; seam first/last %.3f cm (%s), %.2f deg (%s); seam velocity %.3f cm/frame (%s), %.2f deg/frame (%s); yaw drift root %.2f deg, hip line %.2f deg; travel root %.1f cm (%.1f, %.1f), pelvis %.1f cm; feet lowest %.2f cm against their ref height (%s at %.2f s), lowest %.2f cm above the root"),
			*Clip->GetName(), Keys, Length, SeamPos, *Name(SeamPosBone), SeamRot, *Name(SeamRotBone), VelPos, *Name(VelPosBone), VelRot,
			*Name(VelRotBone), RootYaw, HipYaw, RootTravel.Size2D(), RootTravel.X, RootTravel.Y, PelvisTravel,
			BelowBone != INDEX_NONE ? Below : 0.0, *Name(BelowBone), Length * BelowKey / Last, BelowBone != INDEX_NONE ? Lowest : 0.0);
	}
	return Failed == 0 ? 0 : 1;
}

// -DumpClips=<clip>[,<clip>...] -DumpDir=<folder>: writes each clip's frames as <folder>/<clip>.csv: the time,
// the root's yaw, the component-space positions (cm; UE mannequins face +Y) of the root, pelvis, head, hands,
// feet and balls, and every float curve's value. For measuring where a traversal clip's hands meet the
// ledge and its feet land, outside the engine.
int32 DumpClips(const FString& List, const FString& Dir)
{
	static const TCHAR* const Bones[] = {TEXT("root"), TEXT("pelvis"), TEXT("head"), TEXT("hand_l"), TEXT("hand_r"),
		TEXT("foot_l"), TEXT("foot_r"), TEXT("ball_l"), TEXT("ball_r")};
	TArray<FString> Paths;
	List.ParseIntoArray(Paths, TEXT(","));
	int32 Failed = 0;
	for (const FString& Path : Paths)
	{
		const UAnimSequence* Clip = LoadObject<UAnimSequence>(nullptr, *Path);
		const IAnimationDataModel* Model = Clip ? Clip->GetDataModel() : nullptr;
		const USkeleton* Skel = Clip ? Clip->GetSkeleton() : nullptr;
		if (!Model || !Skel || Model->GetNumberOfKeys() < 2)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: couldn't load %s with keys and a skeleton."), *Path);
			++Failed;
			continue;
		}
		const FReferenceSkeleton& Skeleton = Skel->GetReferenceSkeleton();
		const TArray<FFloatCurve>& Curves = Model->GetFloatCurves();
		FString Csv = TEXT("t,root_yaw");
		for (const TCHAR* Bone : Bones)
		{
			Csv += FString::Printf(TEXT(",%s_x,%s_y,%s_z"), Bone, Bone, Bone);
		}
		for (const FFloatCurve& Curve : Curves)
		{
			Csv += TEXT(",") + Curve.GetName().ToString();
		}
		Csv += TEXT("\n");
		const int32 Keys = Model->GetNumberOfKeys();
		const double Length = Model->GetPlayLength();
		for (int32 Key = 0; Key < Keys; ++Key)
		{
			const double T = Length * Key / (Keys - 1);
			Csv += FString::Printf(TEXT("%.4f,%.2f"), T, ComponentTransform(*Model, Skeleton, 0, Key).GetRotation().Rotator().Yaw);
			for (const TCHAR* Name : Bones)
			{
				const int32 Bone = Skeleton.FindBoneIndex(Name);
				const FVector P = Bone != INDEX_NONE ? ComponentTransform(*Model, Skeleton, Bone, Key).GetTranslation() : FVector::ZeroVector;
				Csv += FString::Printf(TEXT(",%.2f,%.2f,%.2f"), P.X, P.Y, P.Z);
			}
			for (const FFloatCurve& Curve : Curves)
			{
				Csv += FString::Printf(TEXT(",%.3f"), Curve.FloatCurve.Eval(static_cast<float>(T)));
			}
			Csv += TEXT("\n");
		}
		const FString File = Dir / Clip->GetName() + TEXT(".csv");
		if (!FFileHelper::SaveStringToFile(Csv, *File))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: couldn't write %s."), *File);
			++Failed;
			continue;
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig: dumped %s: %d keys, %.2f s, %d curves -> %s"), *Clip->GetName(), Keys, Length,
			Curves.Num(), *File);
	}
	return Failed == 0 ? 0 : 1;
}

// Logs one line for a clip: frames, bone tracks that move over time or differ from the bind pose,
// and float curves whose value changes. Returns false when the clip is empty (nothing moves and
// nothing is off the bind pose).
bool LogClip(const UAnimSequence& Clip, const FReferenceSkeleton& Skeleton)
{
	const IAnimationDataModel* Model = Clip.GetDataModel();
	if (!Model)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildRig: clip %s has no data model."), *Clip.GetPathName());
		return false;
	}
	int32 Moving = 0, OffBind = 0, Twists = 0, TwistsOff = 0;
	TArray<FName> Tracks;
	Model->GetBoneTrackNames(Tracks);
	TArray<FTransform> Keys;
	for (const FName Track : Tracks)
	{
		Keys.Reset();
		Model->GetBoneTrackTransforms(Track, Keys);
		if (Keys.IsEmpty())
		{
			continue;
		}
		for (const FTransform& Key : Keys)
		{
			if (Differs(Key, Keys[0]))
			{
				++Moving;
				break;
			}
		}
		const int32 Bone = Skeleton.FindBoneIndex(Track);
		if (Bone != INDEX_NONE && Differs(Keys[0], Skeleton.GetRefBonePose()[Bone]))
		{
			++OffBind;
		}
		// Twist bones carry no motion of their own: a clip with its twist baked holds them off the bind pose, an
		// export or import that dropped the bake leaves them on it. Each gets its own line.
		if (Bone != INDEX_NONE && Track.ToString().Contains(TEXT("twist")))
		{
			const FQuat Bind = Skeleton.GetRefBonePose()[Bone].GetRotation();
			double OffLeast = TNumericLimits<double>::Max(), OffMost = 0.0, Turn = 0.0;
			for (const FTransform& TwistKey : Keys)
			{
				const double Off = FMath::RadiansToDegrees(TwistKey.GetRotation().AngularDistance(Bind));
				OffLeast = FMath::Min(OffLeast, Off);
				OffMost = FMath::Max(OffMost, Off);
				Turn = FMath::Max(Turn, FMath::RadiansToDegrees(TwistKey.GetRotation().AngularDistance(Keys[0].GetRotation())));
			}
			++Twists;
			TwistsOff += OffMost > kMoveDegrees ? 1 : 0;
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig:   %s twist track %-22s %d keys, %.2f to %.2f degrees off the bind pose, turns %.2f%s"),
				*Clip.GetName(), *Track.ToString(), Keys.Num(), OffLeast, OffMost, Turn, OffMost > kMoveDegrees ? TEXT("") : TEXT(" - AT BIND"));
		}
	}
	if (Twists > 0)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig: twist tracks in %s: %d, %d off the bind pose."), *Clip.GetName(), Twists, TwistsOff);
	}

	int32 CurvesChanging = 0;
	for (const FFloatCurve& Curve : Model->GetFloatCurves())
	{
		const TArray<FRichCurveKey>& CurveKeys = Curve.FloatCurve.GetConstRefOfKeys();
		for (const FRichCurveKey& Key : CurveKeys)
		{
			if (!FMath::IsNearlyEqual(Key.Value, CurveKeys[0].Value, 1e-4f))
			{
				++CurvesChanging;
				break;
			}
		}
	}

	const bool bEmpty = Moving == 0 && OffBind == 0 && CurvesChanging == 0;
	UE_LOG(LogForgottenThird, Display,
		TEXT("FTBuildRig: clip %s: %d frames, %.2f s, %d bone tracks (%d move, %d off the bind pose), %d float curves (%d change)%s"),
		*Clip.GetName(), Model->GetNumberOfFrames(), Model->GetPlayLength(), Model->GetNumBoneTracks(), Moving, OffBind,
		Model->GetNumberOfFloatCurves(), CurvesChanging, bEmpty ? TEXT(" - EMPTY") : TEXT(""));
	LogFootSpeed(Clip, Skeleton);
	LogTurn(Clip, Skeleton);
	return !bEmpty;
}

// Bakes the twist bones of a retargeted clip (ftcore/TwistBake.h): for each limb segment and side, every
// bone parented to the segment and named <segment>_twist_*_<side> (not the twistCor correctives) gets, at each
// key, its own bind translation and scale and its bind rotation turned about the segment's axis by
// f * the child's twist - (1 - f) * the segment's own twist, each twist faded out between 100 and 160 degrees of swing (twistFade).
// The child term is the forearm's and the shin's only (the upper arm and thigh take the segment's own twist alone).
// The axis and f come from the bind pose (the child's and the twist bone's offsets), so a rerun writes the same
// keys; a twist track the retarget already wrote is replaced (logged). Logs each segment's peak twists and its
// bones' peak rolls, and warns when a clip that ends where it starts ends its twist a turn away, when a key's
// rotation is not finite (skipped: the twist holds its last good value) and when the skeleton has no twist bones.
// Returns the number of twist tracks written.
int32 BakeTwist(UAnimSequence& Clip, const FReferenceSkeleton& Skeleton)
{
	const IAnimationDataModel* Model = Clip.GetDataModel();
	const int32 Keys = Model ? Model->GetNumberOfKeys() : 0;
	if (Keys < 1)
	{
		return 0;
	}
	struct FSegment
	{
		const TCHAR* Name;
		const TCHAR* Child;
		bool bChildTerm;
	};
	static const FSegment Segments[] = {{TEXT("upperarm"), TEXT("lowerarm"), false}, {TEXT("lowerarm"), TEXT("hand"), true},
		{TEXT("thigh"), TEXT("calf"), false}, {TEXT("calf"), TEXT("foot"), true}};
	const TArray<FTransform>& Ref = Skeleton.GetRefBonePose();
	auto Rotations = [&](int32 Bone, TArray<FQuat>& Out)
	{
		TArray<FTransform> Track;
		const FName BoneName = Skeleton.GetBoneName(Bone);
		if (Model->IsValidBoneTrackName(BoneName))
		{
			Model->GetBoneTrackTransforms(BoneName, Track);
		}
		Out.SetNum(Keys);
		for (int32 K = 0; K < Keys; ++K)
		{
			Out[K] = (Track.IsValidIndex(K) ? Track[K] : Ref[Bone]).GetRotation();
		}
	};
	auto ToCore = [](const FVector& V) { return ftcore::TwistVec{V.X, V.Y, V.Z}; };
	auto ToCoreQ = [](const FQuat& Q) { return ftcore::TwistQuat{Q.X, Q.Y, Q.Z, Q.W}; };
	TArray<ftcore::TwistQuat> OwnDelta, ChildDelta;

	IAnimationDataController& Controller = Clip.GetController();
	IAnimationDataController::FScopedBracket Bracket(Controller, FText::FromString(TEXT("Bake twist bones")), false);
	int32 Written = 0, Replaced = 0, SegmentsBaked = 0;
	TArray<FQuat> SegmentRot, ChildRot;
	TArray<double> ChildTwist, OwnTwist;
	for (const FSegment& Pair : Segments)
	{
		for (const TCHAR* Side : {TEXT("_l"), TEXT("_r")})
		{
			const FString SegmentName = FString(Pair.Name) + Side;
			const int32 Segment = Skeleton.FindBoneIndex(*SegmentName);
			const int32 Child = Skeleton.FindBoneIndex(*(FString(Pair.Child) + Side));
			if (Segment == INDEX_NONE || Child == INDEX_NONE || Skeleton.GetParentIndex(Child) != Segment)
			{
				continue;
			}
			TArray<int32> Twists;
			for (int32 Bone = 0; Bone < Skeleton.GetNum(); ++Bone)
			{
				const FString Name = Skeleton.GetBoneName(Bone).ToString();
				if (Skeleton.GetParentIndex(Bone) == Segment && Name.StartsWith(FString(Pair.Name) + TEXT("_twist_")) && Name.EndsWith(Side))
				{
					Twists.Add(Bone);
				}
			}
			if (Twists.IsEmpty())
			{
				continue;
			}
			++SegmentsBaked;
			// The axis in the segment's frame; the child's twist from its rotation away from bind in that frame, the
			// segment's own from its rotation away from bind in its own bind frame (the same frame).
			const FVector Axis = Ref[Child].GetTranslation();
			const ftcore::TwistVec CoreAxis = ToCore(Axis);
			Rotations(Segment, SegmentRot);
			Rotations(Child, ChildRot);
			OwnDelta.SetNum(Keys);
			ChildDelta.SetNum(Keys);
			ChildTwist.SetNum(Keys);
			OwnTwist.SetNum(Keys);
			for (int32 K = 0; K < Keys; ++K)
			{
				OwnDelta[K] = ToCoreQ(Ref[Segment].GetRotation().Inverse() * SegmentRot[K]);
				ChildDelta[K] = ToCoreQ(ChildRot[K] * Ref[Child].GetRotation().Inverse());
			}
			const ftcore::TwistSegmentSummary Summary = ftcore::bakeSegmentTwist(OwnDelta.GetData(),
				Pair.bChildTerm ? ChildDelta.GetData() : nullptr, Keys, CoreAxis, OwnTwist.GetData(), ChildTwist.GetData());
			if (Summary.loopPops)
			{
				UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildRig: %s ends where it starts but its %s twist ends a turn away; the twist bones pop at the loop."),
					*Clip.GetName(), *SegmentName);
			}
			if (Summary.ownBadKeys > 0 || Summary.childBadKeys > 0)
			{
				UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildRig: %s %s: %d own and %d child keys are not finite rotations; their twist holds the last good key."),
					*Clip.GetName(), *SegmentName, Summary.ownBadKeys, Summary.childBadKeys);
			}
			const double ChildPeak = Summary.childPeak, OwnPeak = Summary.ownPeak;
			FString Rolls;
			for (const int32 Twist : Twists)
			{
				const double Fraction = ftcore::segmentFraction(ToCore(Ref[Twist].GetTranslation()), CoreAxis);
				TArray<FVector> Positions;
				TArray<FQuat> Rotation;
				TArray<FVector> Scales;
				Positions.Init(Ref[Twist].GetTranslation(), Keys);
				Scales.Init(Ref[Twist].GetScale3D(), Keys);
				Rotation.SetNum(Keys);
				double Peak = 0.0;
				for (int32 K = 0; K < Keys; ++K)
				{
					const double Roll = ftcore::twistBoneRoll(Fraction, ChildTwist[K], OwnTwist[K]);
					const ftcore::TwistQuat Q = ftcore::axisAngle(CoreAxis, Roll);
					Rotation[K] = FQuat(Q.x, Q.y, Q.z, Q.w) * Ref[Twist].GetRotation();
					Peak = FMath::Max(Peak, FMath::Abs(Roll));
				}
				const FName Name = Skeleton.GetBoneName(Twist);
				if (!Model->IsValidBoneTrackName(Name))
				{
					if (!Controller.AddBoneCurve(Name, false))
					{
						UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildRig: couldn't add the twist track %s in %s."), *Name.ToString(), *Clip.GetName());
						continue;
					}
				}
				else
				{
					++Replaced;
				}
				if (Controller.SetBoneTrackKeys(Name, Positions, Rotation, Scales, false))
				{
					++Written;
				}
				else
				{
					UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildRig: couldn't write the twist track %s in %s."), *Name.ToString(), *Clip.GetName());
				}
				Rolls += FString::Printf(TEXT(" %s at %.2f rolls up to %.1f;"), *Name.ToString(), Fraction, FMath::RadiansToDegrees(Peak));
			}
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig: %s twist bake %s: child twist up to %.1f deg, own twist up to %.1f deg;%s"),
				*Clip.GetName(), *SegmentName, FMath::RadiansToDegrees(ChildPeak), FMath::RadiansToDegrees(OwnPeak), *Rolls);
		}
	}
	if (SegmentsBaked == 0)
	{
		UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildRig: %s: the skeleton has no <upperarm|lowerarm|thigh|calf>_twist_* bones under their segment; nothing to bake."),
			*Clip.GetName());
	}
	if (Replaced > 0)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig: %s: the bake replaced %d twist tracks the retarget had written."), *Clip.GetName(), Replaced);
	}
	return Written;
}

// Logs every clip in the mesh's folder. Only reports; an empty clip is not an error, since the rig
// is built from the mesh's reference pose, not from a clip.
void CheckClips(const USkeletalMesh& Mesh)
{
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
	TArray<FAssetData> Assets;
	Registry.GetAssetsByPath(FName(FPackageName::GetLongPackagePath(Mesh.GetOutermost()->GetName())), Assets);
	for (const FAssetData& Asset : Assets)
	{
		if (Asset.AssetClassPath != UAnimSequence::StaticClass()->GetClassPathName())
		{
			continue;
		}
		if (const UAnimSequence* Clip = Cast<UAnimSequence>(Asset.GetAsset()))
		{
			LogClip(*Clip, Mesh.GetRefSkeleton());
		}
		else
		{
			UE_LOG(LogForgottenThird, Warning, TEXT("FTBuildRig: couldn't load clip %s."), *Asset.GetObjectPathString());
		}
	}
}

// A chain the rig must have. KeyBone has to lie inside some chain; when none covers it after
// auto-characterizing, the chain is added by hand from Start to End (skipped if those bones are
// absent, e.g. a skeleton without fingers).
struct FRequiredChain
{
	const TCHAR* Name;
	const TCHAR* Start;
	const TCHAR* End;
	const TCHAR* KeyBone;
};

const FRequiredChain kChains[] = {
	{ TEXT("Spine"), TEXT("spine_01"), TEXT("spine_03"), TEXT("spine_01") },
	{ TEXT("Neck"), TEXT("neck_01"), TEXT("neck_02"), TEXT("neck_01") },
	{ TEXT("Head"), TEXT("head"), TEXT("head"), TEXT("head") },
	{ TEXT("LeftClavicle"), TEXT("clavicle_l"), TEXT("clavicle_l"), TEXT("clavicle_l") },
	{ TEXT("RightClavicle"), TEXT("clavicle_r"), TEXT("clavicle_r"), TEXT("clavicle_r") },
	{ TEXT("LeftArm"), TEXT("upperarm_l"), TEXT("hand_l"), TEXT("lowerarm_l") },
	{ TEXT("RightArm"), TEXT("upperarm_r"), TEXT("hand_r"), TEXT("lowerarm_r") },
	{ TEXT("LeftLeg"), TEXT("thigh_l"), TEXT("ball_l"), TEXT("calf_l") },
	{ TEXT("RightLeg"), TEXT("thigh_r"), TEXT("ball_r"), TEXT("calf_r") },
	{ TEXT("LeftThumb"), TEXT("thumb_01_l"), TEXT("thumb_03_l"), TEXT("thumb_01_l") },
	{ TEXT("LeftIndex"), TEXT("index_01_l"), TEXT("index_03_l"), TEXT("index_01_l") },
	{ TEXT("LeftMiddle"), TEXT("middle_01_l"), TEXT("middle_03_l"), TEXT("middle_01_l") },
	{ TEXT("LeftRing"), TEXT("ring_01_l"), TEXT("ring_03_l"), TEXT("ring_01_l") },
	{ TEXT("LeftPinky"), TEXT("pinky_01_l"), TEXT("pinky_03_l"), TEXT("pinky_01_l") },
	{ TEXT("RightThumb"), TEXT("thumb_01_r"), TEXT("thumb_03_r"), TEXT("thumb_01_r") },
	{ TEXT("RightIndex"), TEXT("index_01_r"), TEXT("index_03_r"), TEXT("index_01_r") },
	{ TEXT("RightMiddle"), TEXT("middle_01_r"), TEXT("middle_03_r"), TEXT("middle_01_r") },
	{ TEXT("RightRing"), TEXT("ring_01_r"), TEXT("ring_03_r"), TEXT("ring_01_r") },
	{ TEXT("RightPinky"), TEXT("pinky_01_r"), TEXT("pinky_03_r"), TEXT("pinky_01_r") },
};

// Bone names covered by any retarget chain.
TSet<FName> CoveredBones(const UIKRigController& Rig, const UIKRigDefinition& Asset, bool& bAllValid)
{
	const TArray<FName>& BoneNames = Asset.GetSkeleton().BoneNames;
	TSet<FName> Covered;
	bAllValid = true;
	for (const FBoneChain& Chain : Rig.GetRetargetChains())
	{
		TSet<int32> Indices;
		if (!Rig.ValidateChain(Chain.ChainName, nullptr, Indices))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: chain %s (%s -> %s) is invalid."), *Chain.ChainName.ToString(),
				*Chain.StartBone.BoneName.ToString(), *Chain.EndBone.BoneName.ToString());
			bAllValid = false;
			continue;
		}
		for (const int32 Index : Indices)
		{
			Covered.Add(BoneNames[Index]);
		}
	}
	return Covered;
}

template <typename T>
T* NewAsset(const FString& PackagePath)
{
	UPackage* Package = CreatePackage(*PackagePath);
	Package->FullyLoad();
	const FName Name(FPackageName::GetShortName(PackagePath));
	if (UObject* Old = FindObject<UObject>(Package, *Name.ToString()))
	{
		// Rebuild from scratch: move the old asset out of the way so the new one takes its name.
		Old->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
		Old->ClearFlags(RF_Public | RF_Standalone);
	}
	T* Asset = NewObject<T>(Package, Name, RF_Public | RF_Standalone);
	FAssetRegistryModule::AssetCreated(Asset);
	return Asset;
}

bool SaveAsset(UObject* Asset)
{
	UPackage* Package = Asset->GetOutermost();
	Package->MarkPackageDirty();
	const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
	FSavePackageArgs Save;
	Save.TopLevelFlags = RF_Public | RF_Standalone;
	Save.SaveFlags = SAVE_NoError;
	if (!UPackage::SavePackage(Package, Asset, *File, Save))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: couldn't save %s."), *File);
		return false;
	}
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig: saved %s"), *File);
	return true;
}

// -TwistProbe: two held poses on the mesh's own skeleton, each saved twice in Dest/TwistProbe (twist_<pose>_raw with
// the twist bones at bind, twist_<pose>_baked after BakeTwist), for before and after stills of the same pose:
//  - forearm: the right hand rolled 90 degrees about the forearm (a forearm roll);
//  - armraise: the right upper arm swung 110 degrees up toward the head and rolled 60 degrees about itself (an arm
//    raised overhead, turning out as it goes up).
// False when the mesh has no right arm chain or a save fails.
bool TwistProbe(USkeletalMesh& Mesh, const FString& Dest)
{
	const FReferenceSkeleton& Skeleton = Mesh.GetRefSkeleton();
	const TArray<FTransform>& Ref = Skeleton.GetRefBonePose();
	const int32 Upper = Skeleton.FindBoneIndex(TEXT("upperarm_r"));
	const int32 Lower = Skeleton.FindBoneIndex(TEXT("lowerarm_r"));
	const int32 Hand = Skeleton.FindBoneIndex(TEXT("hand_r"));
	if (Upper == INDEX_NONE || Lower == INDEX_NONE || Hand == INDEX_NONE || Skeleton.GetParentIndex(Lower) != Upper ||
		Skeleton.GetParentIndex(Hand) != Lower || Skeleton.GetParentIndex(Upper) == INDEX_NONE)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: -TwistProbe needs upperarm_r > lowerarm_r > hand_r."));
		return false;
	}
	// The bind rotation of a bone in component space.
	auto ComponentRotation = [&](int32 Bone)
	{
		FQuat Q = FQuat::Identity;
		for (int32 B = Bone; B != INDEX_NONE; B = Skeleton.GetParentIndex(B))
		{
			Q = Ref[B].GetRotation() * Q;
		}
		return Q;
	};
	// Forearm roll: the hand turned about its bind offset in the forearm's frame.
	const FVector ForeAxis = Ref[Hand].GetTranslation().GetSafeNormal();
	const FQuat HandPose = FQuat(ForeAxis, FMath::DegreesToRadians(90.0)) * Ref[Hand].GetRotation();
	// Arm raise: the upper arm's direction in component space swung 110 degrees toward up (about its cross with up),
	// after a 60 degree roll about its own axis; expressed back in its parent's frame.
	const FQuat Parent = ComponentRotation(Skeleton.GetParentIndex(Upper));
	const FQuat UpperCS = Parent * Ref[Upper].GetRotation();
	const FVector ArmDir = UpperCS.RotateVector(Ref[Lower].GetTranslation()).GetSafeNormal();
	FVector SwingAxis = FVector::CrossProduct(ArmDir, FVector::UpVector).GetSafeNormal();
	if (SwingAxis.IsNearlyZero())
	{
		SwingAxis = FVector::ForwardVector;
	}
	const FQuat Swing(SwingAxis, FMath::DegreesToRadians(110.0));
	const FQuat Roll(Ref[Lower].GetTranslation().GetSafeNormal(), FMath::DegreesToRadians(60.0));
	const FQuat UpperPose = Parent.Inverse() * Swing * UpperCS * Roll;

	struct FPose
	{
		const TCHAR* Name;
		int32 Bone;
		FQuat Rotation;
	};
	const FPose Poses[] = {{TEXT("forearm"), Hand, HandPose}, {TEXT("armraise"), Upper, UpperPose}};
	bool bOk = true;
	for (const FPose& Pose : Poses)
	{
		for (const bool bBake : {false, true})
		{
			const FString Path = Dest / TEXT("TwistProbe") / FString::Printf(TEXT("twist_%s_%s"), Pose.Name, bBake ? TEXT("baked") : TEXT("raw"));
			UAnimSequence* Clip = NewAsset<UAnimSequence>(Path);
			Clip->SetSkeleton(Mesh.GetSkeleton());
			Clip->SetPreviewMesh(&Mesh);
			IAnimationDataController& Controller = Clip->GetController();
			Controller.InitializeModel();
			{
				IAnimationDataController::FScopedBracket Bracket(Controller, FText::FromString(TEXT("Twist probe")), false);
				Controller.SetFrameRate(FFrameRate(30, 1), false);
				Controller.SetNumberOfFrames(FFrameNumber(30), false);
				const FName Name = Skeleton.GetBoneName(Pose.Bone);
				const int32 Keys = 31;
				TArray<FVector> Positions;
				TArray<FQuat> Rotations;
				TArray<FVector> Scales;
				Positions.Init(Ref[Pose.Bone].GetTranslation(), Keys);
				Rotations.Init(Pose.Rotation, Keys);
				Scales.Init(Ref[Pose.Bone].GetScale3D(), Keys);
				if (!Controller.AddBoneCurve(Name, false) || !Controller.SetBoneTrackKeys(Name, Positions, Rotations, Scales, false))
				{
					UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: couldn't key %s in %s."), *Name.ToString(), *Path);
					bOk = false;
				}
				Controller.NotifyPopulated();
			}
			const int32 Baked = bBake ? BakeTwist(*Clip, Skeleton) : 0;
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig: twist probe %s: %d twist tracks baked."), *Clip->GetName(), Baked);
			bOk = SaveAsset(Clip) && bOk;
		}
	}
	return bOk;
}

// Moves a retargeted clip, not yet saved, to its own package PackagePath under the name PackagePath ends in, and
// removes the file the batch retarget may have written for the old one. Returns the clip, or null when it can't move.
UAnimSequence* MoveClip(UAnimSequence& Clip, const FString& PackagePath)
{
	UPackage* Old = Clip.GetOutermost();
	// The old package's file, made full and judged by ftcore::deletePathAllowed against the full Content folder before
	// anything moves: an empty or relative path (the process's working folder) or a file outside Content is never deleted.
	const FString OldFile = FPaths::ConvertRelativePathToFull(
		FPackageName::LongPackageNameToFilename(Old->GetName(), FPackageName::GetAssetPackageExtension()));
	const FString ContentRoot = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir());
	const bool bOldAllowed = ftcore::deletePathAllowed(std::string_view(TCHAR_TO_UTF8(*OldFile)), std::string_view(TCHAR_TO_UTF8(*ContentRoot)));
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig: delete '%s' (root %s) after the move: guard %s."), *OldFile, *ContentRoot,
		bOldAllowed ? TEXT("allowed") : TEXT("refused"));
	if (!bOldAllowed)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: %s is not a full path under %s; %s not moved, nothing deleted."), *OldFile,
			*ContentRoot, *Clip.GetPathName());
		return nullptr;
	}
	UPackage* Package = CreatePackage(*PackagePath);
	Package->FullyLoad();
	const FName Name(FPackageName::GetShortName(PackagePath));
	if (UObject* Existing = FindObject<UObject>(Package, *Name.ToString()))
	{
		Existing->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
		Existing->ClearFlags(RF_Public | RF_Standalone);
	}
	if (!Clip.Rename(*Name.ToString(), Package, REN_DontCreateRedirectors | REN_NonTransactional))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: couldn't move %s to %s."), *Clip.GetPathName(), *PackagePath);
		return nullptr;
	}
	Clip.SetFlags(RF_Public | RF_Standalone);
	// The retarget copies the source clip's import data, which names the local file it came from (and the pipeline's
	// import folder); a clip that ships in the repository carries neither.
	Clip.AssetImportData = nullptr;
	FAssetRegistryModule::AssetCreated(&Clip);
	if (Old != Package && FPaths::FileExists(OldFile))
	{
		IFileManager::Get().Delete(*OldFile, false, true, true);
	}
	return &Clip;
}

// Writes RTG_<source mesh>_to_<target mesh> in Dest (source = SourceRig, target = TargetRig, the
// default op stack, chains mapped by exact name), then retargets each clip in Clips into
// Dest/Retargeted and checks that every result has frames and moving tracks. With bAlignPose the
// target gets a new retarget pose with its chains turned to the source's directions (for a T-pose
// source onto an A-pose target). bNoAlign keeps the target's own rest pose as its retarget pose (no
// chain turned), for comparing against the aligned result; chains named in KeepChains (Pelvis: the rig's pelvis bone)
// are left at rest and the others aligned under them. With Names (one per clip, "Lead/lead_jab") each result is moved to
// OutFolder/<name> under that name, instead of staying in Dest/Retargeted as <clip>_to_<mesh>. False when a chain is
// unmapped, a clip can't be loaded, a result is empty or a save fails. With bBakeTwist each result's twist bones are baked
// (BakeTwist) before it is saved.
bool RetargetClips(UIKRigDefinition& SourceRig, UIKRigDefinition& TargetRig, USkeletalMesh& TargetMesh, const FString& Dest,
	const TArray<FString>& Clips, bool bAlignPose, bool bNoAlign, const TArray<FString>& KeepChains, const TArray<FString>& Names,
	const FString& OutFolder, bool bBakeTwist)
{
	USkeletalMesh* SourceMesh = SourceRig.GetPreviewMesh();
	if (!SourceMesh || SourceMesh == &TargetMesh)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: the source rig %s needs a preview mesh other than the target."),
			*SourceRig.GetPathName());
		return false;
	}

	UIKRetargeter* Asset = NewAsset<UIKRetargeter>(Dest / FString::Printf(TEXT("RTG_%s_to_%s"), *SourceMesh->GetName(), *TargetMesh.GetName()));
	const UIKRetargeterController* Retargeter = UIKRetargeterController::GetController(Asset);
	Retargeter->SetIKRig(ERetargetSourceOrTarget::Source, &SourceRig);
	Retargeter->SetIKRig(ERetargetSourceOrTarget::Target, &TargetRig);
	Retargeter->SetPreviewMesh(ERetargetSourceOrTarget::Source, SourceMesh);
	Retargeter->SetPreviewMesh(ERetargetSourceOrTarget::Target, &TargetMesh);
	Retargeter->AddDefaultOps();
	Retargeter->AssignIKRigToAllOps(ERetargetSourceOrTarget::Source, &SourceRig);
	Retargeter->AssignIKRigToAllOps(ERetargetSourceOrTarget::Target, &TargetRig);
	Retargeter->AutoMapChains(EAutoMapChainType::Exact, true);
	if (bAlignPose && !bNoAlign)
	{
		const FName Pose = Retargeter->CreateRetargetPose(TEXT("AlignedToSource"), ERetargetSourceOrTarget::Target);
		Retargeter->AutoAlignAllBones(ERetargetSourceOrTarget::Target, ERetargetAutoAlignMethod::ChainToChain);
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig: target retarget pose %s aligned to the source chains."), *Pose.ToString());
	}

	// Other rigs' names for the same chain (the UEFN mannequin's foot chain is its toe).
	static const TCHAR* const Aliases[][2] = {{TEXT("LeftFoot"), TEXT("LeftToe")}, {TEXT("RightFoot"), TEXT("RightToe")}};
	auto HasSourceChain = [&SourceRig](FName Name)
	{
		return SourceRig.GetRetargetChains().ContainsByPredicate([Name](const FBoneChain& C) { return C.ChainName == Name; });
	};
	bool bOk = true;
	int32 Mapped = 0;
	for (const FBoneChain& Chain : TargetRig.GetRetargetChains())
	{
		FName Source = Retargeter->GetSourceChain(Chain.ChainName);
		for (const auto& Alias : Aliases)
		{
			if (Source == NAME_None && Chain.ChainName == FName(Alias[0]) && HasSourceChain(Alias[1]))
			{
				Retargeter->SetSourceChain(Alias[1], Chain.ChainName);
				Source = Retargeter->GetSourceChain(Chain.ChainName);
			}
		}
		for (const FBoneChain& C : SourceRig.GetRetargetChains())
		{
			if (C.ChainName == Source)
			{
				UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig:   %-14s %s -> %s  <-  source %s %s -> %s"), *Chain.ChainName.ToString(),
					*Chain.StartBone.BoneName.ToString(), *Chain.EndBone.BoneName.ToString(), *C.ChainName.ToString(),
					*C.StartBone.BoneName.ToString(), *C.EndBone.BoneName.ToString());
			}
		}
		if (Source == NAME_None && ftcore::animimport::OptionalTargetChain(TCHAR_TO_UTF8(*Chain.ChainName.ToString())))
		{
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig:   %-14s %s -> %s  <-  no source chain: left at its retarget pose"),
				*Chain.ChainName.ToString(), *Chain.StartBone.BoneName.ToString(), *Chain.EndBone.BoneName.ToString());
		}
		else if (Source == NAME_None)
		{
			FString SourceNames;
			for (const FBoneChain& C : SourceRig.GetRetargetChains())
			{
				SourceNames += TEXT(" ") + C.ChainName.ToString();
			}
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: target chain %s has no source chain (source chains:%s)."),
				*Chain.ChainName.ToString(), *SourceNames);
			bOk = false;
		}
		else
		{
			++Mapped;
		}
	}
	// Turn the target's chains to point the way the source's do in its retarget pose. Rigs whose ref poses differ (the UEFN
	// mannequin's against a Tripo body) otherwise swing each leg in a turned plane, and the planted feet sweep sideways.
	if (!bNoAlign)
	{
		Retargeter->AutoAlignAllBones(ERetargetSourceOrTarget::Target, ERetargetAutoAlignMethod::ChainToChain);
		if (!KeepChains.IsEmpty())
		{
			const FReferenceSkeleton& Skeleton = TargetMesh.GetRefSkeleton();
			TArray<FName> Kept;
			TArray<FName> Aligned;
			if (KeepChains.Contains(TEXT("Pelvis")))
			{
				Kept.Add(TargetRig.GetPelvis());
			}
			for (const FBoneChain& Chain : TargetRig.GetRetargetChains())
			{
				TArray<FName>& Bones = KeepChains.Contains(Chain.ChainName.ToString()) ? Kept : Aligned;
				const int32 Start = Skeleton.FindBoneIndex(Chain.StartBone.BoneName);
				for (int32 Bone = Skeleton.FindBoneIndex(Chain.EndBone.BoneName); Bone != INDEX_NONE; Bone = Skeleton.GetParentIndex(Bone))
				{
					Bones.Add(Skeleton.GetBoneName(Bone));
					if (Bone == Start)
					{
						break;
					}
				}
			}
			// The kept bones go back to rest, which turns the chains under them; those are aligned again.
			Retargeter->ResetRetargetPose(Retargeter->GetCurrentRetargetPoseName(ERetargetSourceOrTarget::Target), Kept,
				ERetargetSourceOrTarget::Target);
			Retargeter->AutoAlignBones(Aligned, ERetargetAutoAlignMethod::ChainToChain, ERetargetSourceOrTarget::Target);
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig: %d bones of %s kept at rest, %d aligned."), Kept.Num(),
				*FString::Join(KeepChains, TEXT(",")), Aligned.Num());
		}
	}

	// The root motion op takes its roots from the rigs, and the source rig's root is the mannequin's pelvis: the target
	// root would copy the pelvis (hip height, bob and sway) and the game, which holds the root still, would lose them.
	// Copy the skeletons' own roots, which carry only the ground motion.
	if (FIKRetargetRootMotionOp* RootOp = Retargeter->GetFirstRetargetOpOfType<FIKRetargetRootMotionOp>())
	{
		RootOp->Settings.SourceRoot.BoneName = SourceMesh->GetRefSkeleton().GetBoneName(0);
		RootOp->Settings.TargetRoot.BoneName = TargetMesh.GetRefSkeleton().GetBoneName(0);
	}
	// The arms take whichever FK mode keeps the mocap's elbow bend on this body. Interpolated samples the source chain at
	// the same share of its length, so where the arms' proportions differ the elbow takes a blend of the source's upper
	// arm and forearm (the Third's run: 16 degrees straighter); matching the chain's shape fixes that body but straightened
	// Duy's by 16, whose interpolated arms were within 3. Both are tried on a probe clip below. Matched arms are FK only:
	// the hand goals would pull the elbow straight again. The legs keep their IK (planting).
	auto IsArm = [](FName Chain) { return Chain == TEXT("LeftArm") || Chain == TEXT("RightArm"); };
	auto SetArms = [&](EFKChainRotationMode Mode)
	{
		if (FIKRetargetFKChainsOp* FkOp = Retargeter->GetFirstRetargetOpOfType<FIKRetargetFKChainsOp>())
		{
			for (FRetargetFKChainSettings& Chain : FkOp->Settings.ChainsToRetarget)
			{
				if (IsArm(Chain.TargetChainName))
				{
					Chain.RotationMode = Mode;
				}
			}
		}
		if (FIKRetargetRunIKRigOp* IkOp = Retargeter->GetFirstRetargetOpOfType<FIKRetargetRunIKRigOp>())
		{
			for (FIKRetargetRunIKRigChainSettings& Chain : IkOp->Settings.Chains)
			{
				if (IsArm(Chain.TargetChainName))
				{
					Chain.bEnableIK = Mode != EFKChainRotationMode::MatchChain;
				}
			}
		}
	};

	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig: retargeter %s: %d ops, %d/%d target chains mapped (%s -> %s)."),
		*Asset->GetName(), Retargeter->GetNumRetargetOps(), Mapped, TargetRig.GetRetargetChains().Num(), *SourceMesh->GetName(),
		*TargetMesh.GetName());

	TArray<UAnimSequence*> Sources;
	for (const FString& Path : Clips)
	{
		UAnimSequence* Clip = LoadObject<UAnimSequence>(nullptr, *Path);
		if (!Clip)
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: couldn't load clip %s."), *Path);
			return false;
		}
		Sources.Add(Clip);
	}
	if (Sources.IsEmpty())
	{
		SetArms(EFKChainRotationMode::Interpolated);
		return SaveAsset(Asset) && bOk;
	}
	auto Run = [&](TArrayView<UAnimSequence* const> These)
	{
		FIKRetargetBatchOperationInputs Inputs;
		for (UAnimSequence* Clip : These)
		{
			Inputs.AssetsToRetarget.Add(FAssetData(Clip));
		}
		Inputs.SourceMesh = SourceMesh;
		Inputs.TargetMesh = &TargetMesh;
		Inputs.IKRetargetAsset = Asset;
		Inputs.Suffix = TEXT("_to_") + TargetMesh.GetName();
		Inputs.TargetPath = Dest / TEXT("Retargeted") / TEXT("");
		Inputs.bIncludeReferencedAssets = false;
		Inputs.bOverwriteExistingFiles = true;
		return UIKRetargetBatchOperation::RunBatchRetarget(Inputs);
	};

	// The probe: the run loop if there is one (its elbows bend the most and swing through the whole range), else the clip
	// whose elbows bend the most at any of eleven points. An idle bends them only 13-25 degrees, where both modes agree to
	// a tenth (TestHuman's arms went FK on one and under-bent by 24-41 degrees on a hit reaction).
	// Before the scan below the probe was the run loop, else the first clip. A probe that differs from that one is logged
	// with both names, as it can pick a different arm mode for the same clips.
	UAnimSequence* const* Probe = Sources.FindByPredicate([](const UAnimSequence* Clip) { return Clip->GetName().Contains(TEXT("Run_Loop_F")); });
	UAnimSequence* const* const OldProbe = Probe ? Probe : &Sources[0];
	FString Why = TEXT("the run loop");
	if (!Probe)
	{
		double Most = -1.0;
		for (UAnimSequence* const& Clip : Sources)
		{
			for (int32 I = 0; I <= 10; ++I)
			{
				const FPoseAngles Pose = MeasurePose(*Clip, I / 10.0);
				if (Pose.bValid && FMath::Max(Pose.Elbow[0], Pose.Elbow[1]) > Most)
				{
					Most = FMath::Max(Pose.Elbow[0], Pose.Elbow[1]);
					Probe = &Clip;
				}
			}
		}
		Why = Probe ? FString::Printf(TEXT("its elbows bend the most, %.1f degrees"), Most) : FString(TEXT("no clip has an elbow to measure; the first clip"));
		Probe = Probe ? Probe : &Sources[0];
	}
	if (Probe == OldProbe)
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig: arm probe %s (%s), as before the scan."), *(*Probe)->GetName(), *Why);
	}
	else
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig: arm probe %s (%s), was %s before the scan (the first clip)."),
			*(*Probe)->GetName(), *Why, *(*OldProbe)->GetName());
	}
	// A mode's mean elbow error on the probe, in degrees; kNoScore when its retarget makes no clip or a point can't be
	// measured (an elbow bone missing on either side).
	constexpr double kNoScore = 1e6;
	auto ElbowError = [&](EFKChainRotationMode Mode)
	{
		SetArms(Mode);
		const TArray<FAssetData> Out = Run(TArrayView<UAnimSequence* const>(Probe, 1));
		const UAnimSequence* Result = Out.Num() == 1 ? Cast<UAnimSequence>(Out[0].GetAsset()) : nullptr;
		if (!Result)
		{
			return kNoScore;
		}
		double Error = 0.0;
		for (int32 I = 0; I <= 10; ++I)
		{
			const FPoseAngles From = MeasurePose(**Probe, I / 10.0), To = MeasurePose(*Result, I / 10.0);
			if (!From.bValid || !To.bValid)
			{
				return kNoScore;
			}
			Error += FMath::Abs(From.Elbow[0] - To.Elbow[0]) + FMath::Abs(From.Elbow[1] - To.Elbow[1]);
		}
		return Error / 22.0;
	};
	const double Matched = ElbowError(EFKChainRotationMode::MatchChain);
	const double Interpolated = ElbowError(EFKChainRotationMode::Interpolated);
	if (Matched >= kNoScore && Interpolated >= kNoScore)
	{
		// Neither mode can be judged: keep the default (as with no clips) and fail the run rather than pick one blind.
		SetArms(EFKChainRotationMode::Interpolated);
		UE_LOG(LogForgottenThird, Error,
			TEXT("FTBuildRig: arms: neither mode retargets %s to a pose with both elbows to measure; the arms keep the default, interpolated, with IK."),
			*(*Probe)->GetName());
		bOk = false;
	}
	else
	{
		const EFKChainRotationMode Arms = Matched < Interpolated ? EFKChainRotationMode::MatchChain : EFKChainRotationMode::Interpolated;
		SetArms(Arms);
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig: arms %s (%s elbows off the mocap by %.1f degrees on average, matched %.1f, interpolated %.1f)."),
			Arms == EFKChainRotationMode::MatchChain ? TEXT("match the source chain, FK only") : TEXT("interpolated, with IK"), *(*Probe)->GetName(),
			FMath::Min(Matched, Interpolated), Matched, Interpolated);
	}
	if (!SaveAsset(Asset))
	{
		return false;
	}

	const TArray<FAssetData> Results = Run(Sources);
	if (Results.Num() != Sources.Num())
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: retargeting %d clips gave %d results."), Sources.Num(), Results.Num());
		bOk = false;
	}
	const FString Suffix = TEXT("_to_") + TargetMesh.GetName();
	for (const FAssetData& Result : Results)
	{
		UAnimSequence* Clip = Cast<UAnimSequence>(Result.GetAsset());
		if (Clip && !Names.IsEmpty())
		{
			const int32 From = Sources.IndexOfByPredicate([&](const UAnimSequence* S) { return S->GetName() + Suffix == Clip->GetName(); });
			Clip = Names.IsValidIndex(From) ? MoveClip(*Clip, OutFolder / Names[From]) : nullptr;
			if (!Clip)
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: no name for the result %s."), *Result.AssetName.ToString());
			}
		}
		if (Clip && bBakeTwist)
		{
			const int32 Baked = BakeTwist(*Clip, TargetMesh.GetRefSkeleton());
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig: %s: %d twist tracks baked."), *Clip->GetName(), Baked);
		}
		if (!Clip || !SaveAsset(Clip))
		{
			bOk = false;
			continue;
		}
		if (!LogClip(*Clip, TargetMesh.GetRefSkeleton()))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: retargeted clip %s is empty."), *Clip->GetName());
			bOk = false;
		}
	}
	return bOk;
}
} // namespace
#endif

UFTBuildRigCommandlet::UFTBuildRigCommandlet()
{
	IsClient = false;
	IsEditor = true;
	IsServer = false;
	LogToConsole = true;
}

int32 UFTBuildRigCommandlet::Main(const FString& Params)
{
#if WITH_EDITOR
	UE_LOG(LogForgottenThird, Display, TEXT("%s: process working folder %s; an empty path resolves to %s."), TEXT("FTBuildRig"),
		*FPlatformProcess::GetCurrentWorkingDirectory(), *FPaths::ConvertRelativePathToFull(FString()));
	FString CompareList;
	if (FParse::Value(*Params, TEXT("ComparePose="), CompareList, false))
	{
		int32 Steps = 10;
		FParse::Value(*Params, TEXT("PoseSteps="), Steps);
		return ComparePoses(CompareList, Steps);
	}
	FString DumpList;
	if (FParse::Value(*Params, TEXT("DumpClips="), DumpList, false))
	{
		FString DumpDir = FPaths::ProjectSavedDir() / TEXT("ClipDump");
		FParse::Value(*Params, TEXT("DumpDir="), DumpDir);
		return DumpClips(DumpList, DumpDir);
	}
	FString GapList;
	if (FParse::Value(*Params, TEXT("GapCheck="), GapList, false))
	{
		return GapCheck(GapList);
	}
	FString MeshPath =TEXT("/Game/Characters/ProofHead/proof_head/SkeletalMeshes/proof_head.proof_head");
	FString Dest = TEXT("/Game/Characters/ProofHead/Rig");
	FParse::Value(*Params, TEXT("Mesh="), MeshPath);
	FParse::Value(*Params, TEXT("Dest="), Dest);

	USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, *MeshPath);
	if (!Mesh)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: couldn't load %s."), *MeshPath);
		return 1;
	}
	const FReferenceSkeleton& Skeleton = Mesh->GetRefSkeleton();
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig: mesh %s, %d bones."), *Mesh->GetPathName(), Skeleton.GetNum());
	LogProportions(*Mesh);

	CheckClips(*Mesh);
	if (FParse::Param(*Params, TEXT("TwistProbe")))
	{
		return TwistProbe(*Mesh, Dest) ? 0 : 1;
	}

	// IK Rig.
	UIKRigDefinition* RigAsset = NewAsset<UIKRigDefinition>(Dest / (TEXT("IK_") + Mesh->GetName()));
	UIKRigController* Rig = UIKRigController::GetController(RigAsset);
	if (!Rig->SetSkeletalMesh(Mesh))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: the IK Rig rejected the mesh."));
		return 1;
	}

	// A Mixamo skeleton (renamed mixamorig_ bones, which the auto-characterizer's templates don't know) takes its chains
	// from Core's table, named as the mannequin template names them so an exact map pairs them with a mannequin or
	// MetaHuman target; its retarget root is the hips. Any other skeleton is auto-characterized.
	const FString MixamoPrefix = MixamoPrefixOf(Skeleton);
	bool bMixamoOk = true;
	if (!MixamoPrefix.IsEmpty())
	{
		Rig->SetRetargetRoot(*(MixamoPrefix + TEXT("Hips")));
		for (const ftcore::animimport::ChainSpec& Chain : ftcore::animimport::MixamoChains())
		{
			const FString Start = MixamoPrefix + UTF8_TO_TCHAR(Chain.start), End = MixamoPrefix + UTF8_TO_TCHAR(Chain.end);
			if (Skeleton.FindBoneIndex(*Start) == INDEX_NONE || Skeleton.FindBoneIndex(*End) == INDEX_NONE)
			{
				UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: Mixamo skeleton without %s or %s (chain %s)."), *Start, *End,
					UTF8_TO_TCHAR(Chain.name));
				bMixamoOk = false;
				continue;
			}
			Rig->AddRetargetChain(FName(UTF8_TO_TCHAR(Chain.name)), FName(*Start), FName(*End), NAME_None);
		}
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig: Mixamo skeleton (prefix %s): %d chains from the table, no auto-characterize."),
			*MixamoPrefix, Rig->GetRetargetChains().Num());
	}
	else
	{
		FAutoCharacterizeResults Auto;
		Rig->AutoGenerateRetargetDefinition(Auto);
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig: auto-characterize: template %s (%s), %d bones matched, score %.2f, %d missing."),
			*Auto.BestTemplateName.ToString(), Auto.bUsedTemplate ? TEXT("used") : TEXT("not used"), Auto.BestNumMatchingBones,
			Auto.BestPercentageOfTemplateScore, Auto.MissingBones.Num());
		Rig->ApplyAutoGeneratedRetargetDefinition();
		if (Skeleton.FindBoneIndex(TEXT("pelvis")) != INDEX_NONE)
		{
			Rig->SetRetargetRoot(TEXT("pelvis"));
		}
	}
	if (Skeleton.FindBoneIndex(TEXT("root")) != INDEX_NONE)
	{
		Rig->SetRootMotionBone(TEXT("root"));
	}

	bool bAllValid = true;
	TSet<FName> Covered = CoveredBones(*Rig, *RigAsset, bAllValid);
	for (const FRequiredChain& Chain : kChains)
	{
		if (!MixamoPrefix.IsEmpty())
		{
			break;
		}
		if (Covered.Contains(Chain.KeyBone))
		{
			continue;
		}
		if (Skeleton.FindBoneIndex(Chain.Start) == INDEX_NONE || Skeleton.FindBoneIndex(Chain.End) == INDEX_NONE)
		{
			UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig: no %s chain (the skeleton has no %s/%s)."), Chain.Name, Chain.Start, Chain.End);
			continue;
		}
		const FName Added = Rig->AddRetargetChain(Chain.Name, Chain.Start, Chain.End, NAME_None);
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig: added %s by hand (the template missed it)."), *Added.ToString());
	}
	Rig->SortRetargetChains();
	Covered = CoveredBones(*Rig, *RigAsset, bAllValid);

	bool bOk = bAllValid && bMixamoOk;
	const FName Root = Rig->GetRetargetRoot();
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig: retarget root %s, root motion bone %s, %d chains:"), *Root.ToString(),
		*Rig->GetRootMotionBone().ToString(), Rig->GetRetargetChains().Num());
	for (const FBoneChain& Chain : Rig->GetRetargetChains())
	{
		UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig:   %-14s %s -> %s, goal %s"), *Chain.ChainName.ToString(),
			*Chain.StartBone.BoneName.ToString(), *Chain.EndBone.BoneName.ToString(), *Chain.IKGoalName.ToString());
	}
	if (Skeleton.FindBoneIndex(TEXT("pelvis")) != INDEX_NONE && Root != TEXT("pelvis"))
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: the retarget root is %s, not pelvis."), *Root.ToString());
		bOk = false;
	}
	for (const FRequiredChain& Chain : kChains)
	{
		if (Skeleton.FindBoneIndex(Chain.KeyBone) != INDEX_NONE && !Covered.Contains(Chain.KeyBone))
		{
			UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: no chain covers %s."), Chain.KeyBone);
			bOk = false;
		}
	}
	if (!bOk || !SaveAsset(RigAsset))
	{
		return 1;
	}

	// Retargeter, source side only.
	UIKRetargeter* RetargeterAsset = NewAsset<UIKRetargeter>(Dest / (TEXT("RTG_") + Mesh->GetName()));
	UIKRetargeterController* Retargeter = UIKRetargeterController::GetController(RetargeterAsset);
	Retargeter->SetIKRig(ERetargetSourceOrTarget::Source, RigAsset);
	Retargeter->SetPreviewMesh(ERetargetSourceOrTarget::Source, Mesh);
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig: retargeter source is %s; no target (no stock mannequin in Engine/Content)."),
		*RigAsset->GetPathName());
	if (!SaveAsset(RetargeterAsset))
	{
		return 1;
	}

	// Optional: retarget clips from another rig onto this mesh.
	FString FromRigPath;
	if (!FParse::Value(*Params, TEXT("RetargetFrom="), FromRigPath))
	{
		return 0;
	}
	UIKRigDefinition* FromRig = LoadObject<UIKRigDefinition>(nullptr, *FromRigPath);
	if (!FromRig)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: couldn't load the IK Rig %s."), *FromRigPath);
		return 1;
	}
	FString ClipList;
	FParse::Value(*Params, TEXT("Clips="), ClipList, false);
	TArray<FString> Clips;
	ClipList.ParseIntoArray(Clips, TEXT(","));
	FString KeepList;
	// A MetaHuman body (the only skeleton with the pectoral corrective) keeps its spine by default; an explicit
	// -KeepChains wins (-KeepChains=None aligns every chain: an empty value would read the next switch).
	if (!FParse::Value(*Params, TEXT("KeepChains="), KeepList, false)
		&& Mesh->GetRefSkeleton().FindBoneIndex(TEXT("clavicle_pec_l")) != INDEX_NONE)
	{
		KeepList = TEXT("Pelvis,Spine,Neck,Head");
	}
	TArray<FString> KeepChains;
	KeepList.ParseIntoArray(KeepChains, TEXT(","));
	// -Names=<id>,... (one per clip, "Lead/lead_jab") with -Out=<folder>: the results are named and put there.
	FString NameList, OutFolder = TEXT("/Game/Combat/BeatAnims");
	FParse::Value(*Params, TEXT("Names="), NameList, false);
	FParse::Value(*Params, TEXT("Out="), OutFolder);
	TArray<FString> Names;
	NameList.ParseIntoArray(Names, TEXT(","));
	if (!Names.IsEmpty() && Names.Num() != Clips.Num())
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: %d -Names for %d -Clips."), Names.Num(), Clips.Num());
		return 1;
	}
	// The twist bake: on by default, off for a MetaHuman body (clavicle_pec_l: it has its own twist and corrective
	// setup driven at runtime, which a baked track would replace or fight). -BakeTwist turns it on, -NoBakeTwist off.
	const bool bForceBake = FParse::Param(*Params, TEXT("BakeTwist")), bNoBake = FParse::Param(*Params, TEXT("NoBakeTwist"));
	if (bForceBake && bNoBake)
	{
		UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig: -BakeTwist and -NoBakeTwist together."));
		return 1;
	}
	const bool bMetaHumanBody = Mesh->GetRefSkeleton().FindBoneIndex(TEXT("clavicle_pec_l")) != INDEX_NONE;
	const bool bBakeTwist = bForceBake || (!bNoBake && !bMetaHumanBody);
	UE_LOG(LogForgottenThird, Display, TEXT("FTBuildRig: twist bake %s for %s (%s)."), bBakeTwist ? TEXT("on") : TEXT("SKIPPED"),
		*Mesh->GetName(), bForceBake ? TEXT("-BakeTwist") : bNoBake ? TEXT("-NoBakeTwist") : bMetaHumanBody
			? TEXT("MetaHuman body: its own twist setup; -BakeTwist to opt in") : TEXT("default"));
	return RetargetClips(*FromRig, *RigAsset, *Mesh, Dest, Clips, FParse::Param(*Params, TEXT("AlignPose")),
		FParse::Param(*Params, TEXT("NoAlign")), KeepChains, Names, OutFolder, bBakeTwist) ? 0 : 1;
#else
	UE_LOG(LogForgottenThird, Error, TEXT("FTBuildRig needs an editor build."));
	return 1;
#endif
}
