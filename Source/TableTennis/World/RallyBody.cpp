#include "World/RallyBody.h"

#include "Components/SkeletalMeshComponent.h"
#include "TwoBoneIK.h"
#include "Units/RigUnitContext.h"
#include "World/RallyAnim.h"
#include "World/ArmKinematics.h"
#include "World/Glide.h"
#include "Court.h"

namespace
{
	FRigElementKey Bone(const TCHAR* Name) { return FRigElementKey(FName(Name), ERigElementType::Bone); }

	/** A move that is cut short by another keeps its last pose and speed, and lets go of them over the next tenth of a second. */
	void CarryPose(URigHierarchy& Rig, Rally::FPoseCarry& Carry, int32 Cuts, bool bRestart, double Delta)
	{
		static const FRigElementKey Keys[Rally::FPoseCarry::Num] = {
			Bone(TEXT("pelvis")), Bone(TEXT("spine_01")), Bone(TEXT("spine_02")), Bone(TEXT("spine_03")), Bone(TEXT("spine_04")), Bone(TEXT("spine_05")),
			Bone(TEXT("neck_01")), Bone(TEXT("neck_02")), Bone(TEXT("head")),
			Bone(TEXT("clavicle_l")), Bone(TEXT("upperarm_l")), Bone(TEXT("lowerarm_l")), Bone(TEXT("hand_l")),
			Bone(TEXT("clavicle_r")), Bone(TEXT("upperarm_r")), Bone(TEXT("lowerarm_r")), Bone(TEXT("hand_r")),
			Bone(TEXT("thigh_l")), Bone(TEXT("calf_l")), Bone(TEXT("foot_l")), Bone(TEXT("thigh_r")), Bone(TEXT("calf_r")), Bone(TEXT("foot_r")) };
		if (bRestart) Carry = {};
		if (Delta <= 0.) return;
		const bool bCut = Carry.bLive && Carry.Seen != Cuts;
		Carry.Seen = Cuts;
		if (bCut) Carry.Left = 5. * Rally::FPoseCarry::Time;
		const auto Between = [](const FQuat& To, const FQuat& From)
		{
			FQuat Turn = To * From.Inverse();
			Turn.EnforceShortestArcWith(FQuat::Identity);
			return Turn.ToRotationVector();
		};
		for (int32 I = 0; I < Rally::FPoseCarry::Num; ++I)
		{
			if (!Rig.Contains(Keys[I])) continue;
			Rally::FPoseCarry::FBone& B = Carry.Bones[I];
			FTransform Local = Rig.GetLocalTransform(Keys[I]);
			const FTransform In = Local;
			if (bCut)
			{
				B.Turn = Between(FQuat::MakeFromRotationVector(B.TurnSpeed * Delta) * B.Out.GetRotation(), In.GetRotation());
				B.Move = B.Out.GetLocation() + B.MoveSpeed * Delta - In.GetLocation();
				B.TurnRate = B.MoveRate = FVector::ZeroVector;
			}
			else if (Carry.Left > 0.)
			{
				if (Carry.bFresh)
				{
					// One frame into the new move its own speed is known. Only the difference has to fade.
					B.TurnRate = (B.TurnSpeed - Between(In.GetRotation(), B.In.GetRotation()) / Delta).GetClampedToMaxSize(12.);
					B.MoveRate = (B.MoveSpeed - (In.GetLocation() - B.In.GetLocation()) / Delta).GetClampedToMaxSize(150.);
				}
				Rally::Glide(B.Turn, B.TurnRate, FVector(FVector::ZeroVector), Rally::FPoseCarry::Time, Delta);
				Rally::Glide(B.Move, B.MoveRate, FVector(FVector::ZeroVector), Rally::FPoseCarry::Time, Delta);
			}
			if (bCut || Carry.Left > 0.)
			{
				Local.SetRotation((FQuat::MakeFromRotationVector(B.Turn) * In.GetRotation()).GetNormalized());
				if (I == 0) Local.SetLocation(In.GetLocation() + B.Move);
				Rig.SetLocalTransform(Keys[I], Local);
			}
			if (Carry.bLive)
			{
				B.TurnSpeed = Between(Local.GetRotation(), B.Out.GetRotation()) / Delta;
				B.MoveSpeed = (Local.GetLocation() - B.Out.GetLocation()) / Delta;
			}
			B.In = In;
			B.Out = Local;
		}
		Carry.bFresh = bCut;
		if (!bCut) Carry.Left = FMath::Max(0., Carry.Left - Delta);
		Carry.bLive = true;
	}

	void Turn(URigHierarchy& Rig, const FRigElementKey& Key, const FQuat& Delta)
	{
		if (!Rig.Contains(Key)) return;
		FTransform T = Rig.GetGlobalTransform(Key);
		T.SetRotation((Delta * T.GetRotation()).GetNormalized());
		Rig.SetGlobalTransform(Key, T);
	}

	void Limb(URigHierarchy& Rig, const TCHAR* Upper, const TCHAR* Lower, const TCHAR* End, const FTransform& Goal,
		const FVector& Pole, double HingeWeight = 0.)
	{
		const FRigElementKey A = Bone(Upper), B = Bone(Lower), C = Bone(End);
		if (!Rig.Contains(A) || !Rig.Contains(B) || !Rig.Contains(C)) return;
		FTransform Ta = Rig.GetGlobalTransform(A), Tb = Rig.GetGlobalTransform(B), Tc = Rig.GetGlobalTransform(C);
		const FVector Joint = (Ta.GetLocation() + Goal.GetLocation()) * 0.5 + Pole.GetSafeNormal() * 60.;
		const auto Hinge = [&]()
		{
			return (Tb.GetLocation() - Ta.GetLocation()).GetSafeNormal() ^ (Tc.GetLocation() - Tb.GetLocation()).GetSafeNormal();
		};
		const FVector Original = HingeWeight > 0. ? Hinge() : FVector::ZeroVector;
		const FQuat UpperBefore = Ta.GetRotation(), LowerBefore = Tb.GetRotation();
		AnimationCore::SolveTwoBoneIK(Ta, Tb, Tc, Joint, Goal.GetLocation(), false, 1., 1.);
		if (HingeWeight > 0.)
		{
			// The two-bone solve aims each segment independently. Turn the
			// elbow crease with the new bending plane as the low loop rises.
			// Rotating around the bones preserves all three joint positions.
			const FVector Solved = Hinge();
			const double Weight = HingeWeight * FMath::SmoothStep(.12, .42, FMath::Min(Original.Size(), Solved.Size()));
			const auto Align = [&](FTransform& BonePose, const FQuat& Before, const FVector& Axis)
			{
				const FVector Carried = (BonePose.GetRotation() * Before.Inverse()).RotateVector(Original.GetSafeNormal());
				const FVector Plane = Solved.GetSafeNormal();
				const double Cosine = Carried | Plane;
				const double Roll = FMath::Atan2((Carried ^ Plane) | Axis, Cosine);
				const double Angle = Roll * Weight * FMath::SmoothStep(-.94, -.35, Cosine);
				BonePose.SetRotation((FQuat(Axis, Angle) * BonePose.GetRotation()).GetNormalized());
			};
			Align(Ta, UpperBefore, (Tb.GetLocation() - Ta.GetLocation()).GetSafeNormal());
			Align(Tb, LowerBefore, (Tc.GetLocation() - Tb.GetLocation()).GetSafeNormal());
		}
		Tc.SetRotation(Goal.GetRotation());
		Rig.SetGlobalTransform(A, Ta);
		Rig.SetGlobalTransform(B, Tb);
		Rig.SetGlobalTransform(C, Tc);
	}

	/** The rotation of Child about the limb's own axis, compared with the rest pose. */
	double TwistOf(const URigHierarchy& Rig, const FRigElementKey& Parent, const FRigElementKey& Child, FVector& Axis)
	{
		const FTransform Rest = Rig.GetGlobalTransform(Child, true).GetRelativeTransform(Rig.GetGlobalTransform(Parent, true));
		const FTransform Now = Rig.GetGlobalTransform(Child).GetRelativeTransform(Rig.GetGlobalTransform(Parent));
		Axis = Rest.GetLocation().GetSafeNormal();
		const FQuat Delta = Now.GetRotation() * Rest.GetRotation().Inverse();
		return FMath::UnwindRadians(Delta.GetTwistAngle(Axis));
	}

	/** Sets a twist bone to its rest place in the limb, turned by a share of the twist. */
	void Share(URigHierarchy& Rig, const FRigElementKey& Parent, const TCHAR* Name, const FVector& Axis, double Angle)
	{
		const FRigElementKey Key = Bone(Name);
		if (!Rig.Contains(Key)) return;
		FTransform Local = Rig.GetGlobalTransform(Key, true).GetRelativeTransform(Rig.GetGlobalTransform(Parent, true));
		Local.SetRotation(FQuat(Axis, Angle) * Local.GetRotation());
		Rig.SetGlobalTransform(Key, Local * Rig.GetGlobalTransform(Parent));
	}
}

FRigUnit_RallyGoals_Execute()
{
	// The driver writes its goals on the game thread before this runs, and not again until it has finished.
	const USkeletalMeshComponent* Mesh = Cast<USkeletalMeshComponent>(ExecuteContext.GetOwningComponent());
	const URallyAnim* Driver = Mesh ? Cast<URallyAnim>(Mesh->GetAnimInstance()) : nullptr;
	if (Driver) Pose = Driver->Pose;
}

FRigUnit_RallyStance_Execute()
{
	URigHierarchy* Hierarchy = ExecuteContext.Hierarchy;
	if (!Hierarchy) return;
	URigHierarchy& Rig = *Hierarchy;
	const FRigElementKey Pelvis = Bone(TEXT("pelvis")), Head = Bone(TEXT("head")), Hand = Bone(TEXT("hand_r"));
	const FRigElementKey Thighs[] = { Bone(TEXT("thigh_l")), Bone(TEXT("thigh_r")) };
	const FRigElementKey Calves[] = { Bone(TEXT("calf_l")), Bone(TEXT("calf_r")) };
	const FRigElementKey Feet[] = { Bone(TEXT("foot_l")), Bone(TEXT("foot_r")) };
	const USkeletalMeshComponent* Mesh = Cast<USkeletalMeshComponent>(ExecuteContext.GetOwningComponent());
	const URallyAnim* Driver = Mesh ? Cast<URallyAnim>(Mesh->GetAnimInstance()) : nullptr;
	if (!Rig.Contains(Pelvis) || !Rig.Contains(Hand) || !Rig.Contains(Feet[0]) || !Rig.Contains(Feet[1])) return;
	if (Pose.bActive && Driver) CarryPose(Rig, Driver->PoseCarry, Driver->Cuts, Driver->bRestart, Driver->Step);
	HandRight = Rig.GetGlobalTransform(Hand);
	FTransform Clip[2] = { Rig.GetGlobalTransform(Feet[0]), Rig.GetGlobalTransform(Feet[1]) };
	FootLeft = Clip[0];
	FootRight = Clip[1];
	if (!Pose.bActive || !Driver) return;

	// Which way the joints bend in the clip.
	const auto BendOf = [&Rig](const FRigElementKey& A, const FRigElementKey& B, const FRigElementKey& C)
	{
		const FVector Top = Rig.GetGlobalTransform(A).GetLocation(), Mid = Rig.GetGlobalTransform(B).GetLocation(), End = Rig.GetGlobalTransform(C).GetLocation();
		return (Mid - FMath::ClosestPointOnSegment(Mid, Top, End)).GetSafeNormal(UE_SMALL_NUMBER, FVector::YAxisVector);
	};
	FVector Knees[2] = { BendOf(Thighs[0], Calves[0], Feet[0]), BendOf(Thighs[1], Calves[1], Feet[1]) };

	// Feet: on the ground where the footwork planted them, keeping the clip's heel lift.
	const FRallyFoot* Stand[] = { &Pose.FootLeft, &Pose.FootRight };
	FTransform Goals[2];
	for (int32 F = 0; F < 2; ++F)
	{
		const FQuat Turned(FVector::UpVector, FMath::DegreesToRadians(double(Stand[F]->Turn)));
		const FVector Ahead = (Clip[F].GetRotation() * Rig.GetGlobalTransform(Feet[F], true).GetRotation().Inverse()).RotateVector(FVector::YAxisVector);
		const FVector Side = (FVector::UpVector ^ Turned.RotateVector(Ahead)).GetSafeNormal();
		// The toes drop a little as the foot lifts.
		const FQuat Point(Side, FMath::DegreesToRadians(2.4 * Stand[F]->Raise));
		const FQuat Rotation = (Point * Turned * Clip[F].GetRotation()).GetNormalized();
		FVector Ankle = Stand[F]->Ground;
		// A loaded foot stays fixed under the metatarsals. Its ankle travels
		// in an arc as the heel lifts and the hips turn through the shot.
		Ankle -= Rotation.RotateVector(Driver->AnkleToBall[F]);
		Ankle.Z += Stand[F]->Raise;
		Goals[F] = FTransform(Rotation, Ankle);
		Knees[F] = Turned.RotateVector(Knees[F]);
	}

	// Hips: over the feet as the clip has them, and never higher than the legs can reach.
	FTransform Hips = Rig.GetGlobalTransform(Pelvis);
	const FVector ClipMiddle = 0.5 * (Clip[0].GetLocation() + Clip[1].GetLocation()), Middle = 0.5 * (Goals[0].GetLocation() + Goals[1].GetLocation());
	FVector Place = Hips.GetLocation() + Pose.HipShift;
	Place.X += Middle.X - ClipMiddle.X;
	Place.Y += Middle.Y - ClipMiddle.Y;
	Hips.SetLocation(Place);
	Hips.SetRotation((FQuat::Slerp(FQuat::Identity, Pose.Lean, 0.4) * Hips.GetRotation()).GetNormalized());
	Rig.SetGlobalTransform(Pelvis, Hips);
	const FRigElementKey Shoulder = Bone(TEXT("upperarm_r")), Elbow = Bone(TEXT("lowerarm_r"));
	if (Pose.HandWeight > 0.f && Rig.Contains(Shoulder) && Rig.Contains(Elbow))
	{
		// A hand that is asked too far takes the hips with it.
		const double Arm = Driver->UpperArm + Driver->LowerArm;
		const FVector Far = Pose.HandRight.GetLocation() - Rig.GetGlobalTransform(Shoulder).GetLocation();
		const double Over = FMath::Max(0., Far.Size() - 0.94 * Arm);
		// An extended arm may reach the grip yet leave no room to turn the wrist.
		// Predict the elbow of a relaxed hand and shift weight before straightening.
		const FVector Natural = Driver->ForearmAxis * Driver->LowerArm;
		const FVector ElbowGoal = Far - Pose.HandRight.TransformVectorNoScale(Natural);
		const double Short = FMath::Max(0., ElbowGoal.Size() - Driver->UpperArm - 0.24 * Driver->LowerArm);
		const FVector ForGrip = Far.GetSafeNormal() * Over;
		const FVector ForWrist = ElbowGoal.GetSafeNormal() * Short;
		// Let the arm and shoulder turn the face. An abrupt brush should not
		// carry the entire pelvis sideways in a single frame.
		const double WristShare = .91 * FMath::SmoothStep(0., 5., Short - Over)
			* (1. - .90 * Driver->Opening) * (1. - Driver->HighLoop);
		FVector Help = ForGrip + (ForWrist - ForGrip).GetClampedToMaxSize(15.) * WristShare;
		Help = Help.GetClampedToMaxSize(0.40 * Arm) * (0.9 * Pose.HandWeight);
		Help.Z = FMath::Min(Help.Z, 0.) * 0.78;
		// The hand may change direction much faster than the pelvis. Ease
		// the excursion relative to the running root, keeping the old pose
		// as the origin even if the grip goal moved a long way this frame.
		const FVector Wanted = Hips.GetLocation() + Help;
		FVector Move = (Wanted - Driver->PreviousPelvis) *
			(FVector::OneVector - FVector(1., 1., .54) * Driver->HipInertia);
		if (Driver->HipRiseLimit > 0.)
		{
			const double Fraction = Move.SizeSquared2D() / FMath::Square(1.28 * Driver->HipRiseLimit);
			const double Share = 1. / FMath::Sqrt(FMath::Sqrt(1. + Fraction * Fraction));
			Move.X *= Share;
			Move.Y *= Share;
			Move.Z = FMath::Max(Move.Z, -1.16 * Driver->HipRiseLimit);
		}
		Hips.SetLocation(Driver->PreviousPelvis + Move);
		Rig.SetGlobalTransform(Pelvis, Hips);
	}
	// The feet can step underneath the table, but the pelvis cannot.
	// The mesh faces +Y. Transfer the weight up and hinge at the hip
	// when the hand needs to travel beyond the end of the table.
	const double EndLine = Driver->TableTop.Y - 100. * Rally::Court::HalfLength;
	const double TableSide = FMath::Abs(Driver->TableTop.X - Hips.GetLocation().X) - 100. * Rally::Court::HalfWidth;
	const double Inside = 1. - FMath::SmoothStep(14., 38., TableSide);
	const double StepIn = Inside * (1. - FMath::SmoothStep(7., 28., EndLine));
	const double AtTable = Inside * FMath::SmoothStep(EndLine - 41., EndLine - 15., Hips.GetLocation().Y);
	if (AtTable > 0.)
	{
		FVector Seat = Hips.GetLocation();
		Seat.Y -= Inside * FMath::Max(0., Seat.Y - EndLine + 15. - 8. * StepIn);
		Seat.Z += AtTable * FMath::Max(0., Driver->TableTop.Z + 6. + StepIn * 9. - Seat.Z);
		Hips.SetLocation(Seat);
		if (Rig.Contains(Shoulder))
		{
			const FVector Trunk = Rig.GetGlobalTransform(Shoulder).GetLocation() - Rig.GetGlobalTransform(Pelvis).GetLocation();
			const double Reach = Pose.HandRight.GetLocation().Y - Seat.Y;
			const double LeanIn = FMath::Lerp(FMath::SmoothStep(52., 99., Reach), .89 + .11 * FMath::SmoothStep(37., 92., Reach), StepIn);
			const double Front = FMath::Atan2(Trunk.Y, Trunk.Z);
			const double Tilt = FMath::Max(0., 1.01 + .13 * StepIn - Front) * AtTable * LeanIn;
			Hips.SetRotation((FQuat(FVector::XAxisVector, -Tilt) * Hips.GetRotation()).GetNormalized());
		}
		Rig.SetGlobalTransform(Pelvis, Hips);
	}
	// A wide plant can leave one ankle almost a leg length away in the
	// horizontal plane. Dropping vertically to reach it would put the hips
	// at ankle height. After allowing a little knee flexion, transfer weight
	// back toward that shoe along the leg. Neither shoe needs to slide.
	const double Leg = .985 * Driver->Leg;
	FVector Stance[2];
	for (int32 F = 0; F < 2; ++F)
	{
		Stance[F] = Rig.GetGlobalTransform(Thighs[F]).GetLocation() - Goals[F].GetLocation();
	}
	FVector Shift = FVector::ZeroVector;
	const int32 Farther = Stance[0].SizeSquared() > Stance[1].SizeSquared() ? 0 : 1;
	for (int32 F : { Farther, 1 - Farther })
	{
		const FVector Loaded = Stance[F] + Shift - FVector::UpVector * (.065 * Leg);
		Shift += Loaded.GetClampedToMaxSize(Leg) - Loaded;
	}
	// Resolve the remaining bend for both legs together.
	double Drop = 0.;
	for (const FVector& Span : Stance)
	{
		const FVector Offset = Span + Shift;
		const double Height = FMath::Sqrt(FMath::Max(0., Leg * Leg - Offset.SizeSquared2D()));
		Drop = FMath::Max(Drop, Offset.Z - Height);
	}
	Shift.Z -= Drop;
	// When the trailing shoe catches up, extend the legs over the
	// recovery instead of releasing all the stored flexion in one frame.
	if (Driver->HipRiseLimit > 0.)
	{
		Shift.Z = FMath::Min(Shift.Z, Driver->PreviousPelvis.Z + Driver->HipRiseLimit - Hips.GetLocation().Z);
	}
	if (!Shift.IsNearlyZero())
	{
		Hips.AddToTranslation(Shift);
		Rig.SetGlobalTransform(Pelvis, Hips);
	}

	for (const TCHAR* Spine : { TEXT("spine_02"), TEXT("spine_03"), TEXT("spine_04") }) Turn(Rig, Bone(Spine), FQuat::Slerp(FQuat::Identity, Pose.Lean, 0.2));
	// Lift the free arm as a unit to balance the backswing. The mesh
	// faces +Y. Rotating the upper arm keeps the authored wrist and elbow.
	if (Driver->Counterbalance > 0.)
		Turn(Rig, Bone(TEXT("upperarm_l")), FQuat(FVector::XAxisVector, Driver->Counterbalance));
	if (Driver->FreeArmSpread > 0.)
	{
		// Keep the elbow behind the path of a late cross-body return.
		// Turn from the shoulder so the wrist doesn't have to fold back.
		const FQuat Spread(FVector(.42, -.91, 0.).GetSafeNormal(), .32 * Driver->FreeArmSpread);
		const FQuat Tuck(FVector::UpVector, -.61 * Driver->FreeArmSpread);
		Turn(Rig, Bone(TEXT("upperarm_l")), Tuck * Spread);
	}

	// Keep a bend in the playing elbow when the planted feet limit the hip shift.
	// Share the last few centimetres over the trunk without scaling any limb.
	if (Pose.HandWeight > 0.f && Rig.Contains(Shoulder) && Rig.Contains(Elbow))
	{
		const double LongArm = Driver->ForehandLoad * Driver->Opening;
		const double Reach = (.90 + .08 * LongArm) * (Driver->UpperArm + Driver->LowerArm);
		for (const TCHAR* Name : { TEXT("spine_02"), TEXT("spine_03"), TEXT("spine_04") })
		{
			const FRigElementKey Pivot = Bone(Name);
			if (!Rig.Contains(Pivot)) continue;
			const FVector Joint = Rig.GetGlobalTransform(Shoulder).GetLocation();
			const FVector Offset = Joint - Rig.GetGlobalTransform(Pivot).GetLocation();
			const FVector Toward = Pose.HandRight.GetLocation() - Joint;
			const double Excess = Toward.Size() - Reach;
			if (Excess <= 0.) break;
			const FVector Axis = Offset ^ Toward.GetSafeNormal();
			const double Lever = Axis.Size();
			if (Lever < 1.) continue;
			// Near vertical reach the tilt axis can reverse as the hand
			// passes the shoulder. Keep the trunk out of that wrist turn.
			const double Limit = (3. + 1.5 * FMath::SmoothStep(1., 8., Excess)) * (1. - .8 * Driver->HighLoop);
			const double Angle = FMath::Min(Excess * Lever / (Lever * Lever + 16.), FMath::DegreesToRadians(Limit)) * Pose.HandWeight;
			const FQuat Tilt(Axis / Lever, Angle);
			if ((Toward + Offset - Tilt.RotateVector(Offset)).SizeSquared() < Toward.SizeSquared())
			{
				Turn(Rig, Pivot, Tilt);
			}
		}
		// When the hand changes sides at the last instant, let the
		// arm lead. Bound the change of trunk angle after adding the
		// reach, leaving the feet planted and the gaze free to follow.
		const FRigElementKey Back = Bone(TEXT("spine_02"));
		if (Driver->FreeTurn < 2. && Rig.Contains(Back) && Rig.Contains(Head))
		{
			const FVector Base = Rig.GetGlobalTransform(Back).GetLocation();
			const FVector Line = Rig.GetGlobalTransform(Head).GetLocation() - Base;
			const FQuat Return = FQuat::FindBetweenVectors(Line, Driver->PreviousHead - Base);
			const double Arc = Return.GetAngle();
			const double Travel = .57 * FMath::Acos(1. - Driver->FreeTurn);
			if (Arc > Travel && Arc > .001)
				Turn(Rig, Back, FQuat::Slerp(FQuat::Identity, Return, 1. - Travel / Arc));
		}
		// On a short ball over the table the last few centimetres come
		// from protracting the shoulder, with the feet still supporting it.
		const FRigElementKey Collar = Bone(TEXT("clavicle_r"));
		if (Rig.Contains(Collar))
		{
			const FVector Base = Rig.GetGlobalTransform(Collar).GetLocation();
			const FVector Joint = Rig.GetGlobalTransform(Shoulder).GetLocation();
			const FVector Toward = Pose.HandRight.GetLocation() - Joint;
			const double Extend = FMath::SmoothStep(.84 * Reach, 1.15 * Reach, Toward.Size());
			if (Extend > 0.)
			{
				const FQuat TurnTo = FQuat::FindBetweenVectors(Joint - Base, Pose.HandRight.GetLocation() - Base);
				// The collar can elevate on an overhead return just as
				// it comes forward on a reach over the table.
				const double High = FMath::SmoothStep(.26, .79, Toward.Z / Reach);
				const double Limit = 15. + 19. * FMath::Max(StepIn, High) + 2. * FMath::SmoothStep(1.04 * Reach, 1.16 * Reach, Toward.Size());
				const double Angle = FMath::Min(TurnTo.GetAngle() * (.58 + .26 * High), FMath::DegreesToRadians(Limit));
				Turn(Rig, Collar, FQuat(TurnTo.GetRotationAxis(), Angle * Extend * Pose.HandWeight * (1. - .76 * LongArm)));
			}
		}
	}

	if (Pose.LookWeight > 0.f && Rig.Contains(Head))
	{
		// The mesh faces +Y at rest.
		const FTransform Now = Rig.GetGlobalTransform(Head);
		const FVector Forward = (Now.GetRotation() * Rig.GetGlobalTransform(Head, true).GetRotation().Inverse()).RotateVector(FVector::YAxisVector);
		FVector To = (Pose.Look - Now.GetLocation()).GetSafeNormal();
		// Looking down is done mostly with the eyes. The chin stays off the chest.
		To.Z = FMath::Max(To.Z, -0.42);
		FVector Axis;
		double Angle;
		FQuat::FindBetweenVectors(Forward, To).ToAxisAndAngle(Axis, Angle);
		Angle = FMath::Clamp(FMath::UnwindRadians(Angle), -0.9, 0.9) * Pose.LookWeight;
		Turn(Rig, Bone(TEXT("neck_01")), FQuat(Axis, 0.2 * Angle));
		Turn(Rig, Bone(TEXT("neck_02")), FQuat(Axis, 0.25 * Angle));
		Turn(Rig, Head, FQuat(Axis, 0.55 * Angle));
	}

	Limb(Rig, TEXT("thigh_l"), TEXT("calf_l"), TEXT("foot_l"), Goals[0], Knees[0]);
	Limb(Rig, TEXT("thigh_r"), TEXT("calf_r"), TEXT("foot_r"), Goals[1], Knees[1]);
	FootLeft = Goals[0];
	FootRight = Goals[1];

	const FRigElementKey Palm = Bone(TEXT("hand_l")), Upper = Bone(TEXT("upperarm_l")), Lower = Bone(TEXT("lowerarm_l"));
	if (Pose.PalmWeight > 0.f && Rig.Contains(Palm))
	{
		const FVector Bend = BendOf(Upper, Lower, Palm);
		// Level the actual throwing hand using its knuckles.
		const FTransform Held = Rig.GetGlobalTransform(Palm);
		FVector HandUp = Held.TransformVectorNoScale(Driver->PalmUp);
		if (HandUp.Z < 0.) HandUp *= -1.;
		const FQuat Level = FQuat::FindBetweenNormals(HandUp, FVector::UpVector) * Held.GetRotation();
		const FVector Platform = Level.RotateVector(Driver->Fingers * 0.86) + FVector::UpVector * (1.45 + 100. * Rally::Court::BallRadius);
		FTransform Goal;
		Goal.Blend(Held, FTransform(Level.GetNormalized(), Pose.PalmTarget - Platform), Pose.PalmWeight);
		Limb(Rig, TEXT("upperarm_l"), TEXT("lowerarm_l"), TEXT("hand_l"), Goal, Bend);
	}
	const FTransform Held = Rig.GetGlobalTransform(Hand);
	HandRight.Blend(Held, Pose.HandRight, FMath::Clamp(Pose.HandWeight, 0.f, 1.f));
	if (Pose.HandWeight > 0.f && Rig.Contains(Shoulder) && Rig.Contains(Elbow))
	{
		Rally::FArm Arm{ Rig.GetGlobalTransform(Shoulder).GetLocation(), BendOf(Shoulder, Elbow, Hand),
			Driver->ForearmAxis, Driver->UpperArm, Driver->LowerArm };
		Rally::FArmEase& Ease = Driver->ArmEase;
		if (Driver->bRestart) Ease.Reset();
		const bool bKeep = Ease.IsLive() && Driver->FreeTurn < 2.;
		Arm.LastUpper = Ease.IsLive() ? Ease.FitUpper : Driver->PreviousUpper;
		Arm.TableTop = Driver->TableTop;
		Arm.ImpactCentre = Driver->ImpactCentre;
		Arm.LastShaft = bKeep ? Ease.FitGrip.GetAxisZ() : FVector::ZeroVector;
		Arm.LastWrist = bKeep ? Ease.FitWrist : FVector::ZeroVector;
		Arm.FreeTurn = Driver->FreeTurn;
		Arm.Service = Driver->Service;
		Arm.ContactWeight = Driver->ContactWeight;
		Arm.ToContact = Driver->ToContact;
		Arm.LastRoll = Ease.FitRoll;
		Arm.RollStep = Driver->RollStep;
		Arm.ForehandLoad = Driver->ForehandLoad;
		Arm.Opening = Driver->Opening;
		Arm.CourtRight = -FVector::XAxisVector;
		// As the forearm folds across the face the grip can be clear
		// while the far edge of the rubber crosses the cheek. Curve the
		// free arc forward with the actual head after the trunk has turned.
		if (Rig.Contains(Head) && Driver->FreeArc > 0.)
		{
			const FTransform Grip = Pose.GripInHand * HandRight;
			const FVector Tip = Grip.TransformPositionNoScale(FVector(0., 0., 100. * Rally::Court::GripToBlade));
			const FVector Delta = Tip - Rig.GetGlobalTransform(Head).GetLocation();
			const double OffLine = FVector2D(Delta.X, Delta.Z).Size();
			const double Room = 1. - FMath::SmoothStep(9., 26., OffLine);
			const double Extended = FMath::SmoothStep(-26., -4., Delta.Y);
			const double Gap = FMath::Clamp(19. - Delta.Y, 0., 18.);
			HandRight.AddToTranslation(FVector::YAxisVector * (Gap * Extended * Room * Driver->FreeArc));
		}
		if (Driver->HighBackhand > 0.)
		{
			// Carry the wrist in front of the shoulder as the elbow rises.
			// A straight chord through the shoulder flips the elbow pole.
			// The mesh faces +Y and the lift fades before impact.
			const FVector Offset = HandRight.GetLocation() - Arm.Shoulder;
			const double Near = 1. - FMath::SmoothStep(.53 * Arm.Upper, 1.28 * Arm.Upper, Offset.Size());
			HandRight.AddToTranslation(FVector::YAxisVector *
				(Driver->HighBackhand * Near * FMath::Max(0., .82 * Arm.Upper - Offset.Y)));
		}
		const FRigElementKey Opposite = Bone(TEXT("upperarm_l")), Neck = Bone(TEXT("neck_01"));
		if (Rig.Contains(Opposite) && Rig.Contains(Neck))
		{
			const FVector Up = (Rig.GetGlobalTransform(Neck).GetLocation() - Hips.GetLocation()).GetSafeNormal();
			const FVector Across = Arm.Shoulder - Rig.GetGlobalTransform(Opposite).GetLocation();
			Arm.Forward = (Across ^ Up).GetSafeNormal();
			Arm.Out = Up ^ Arm.Forward;
		}
		Rally::FReach Reach = Rally::FitPlayingArm(Arm, HandRight, Pose.GripInHand);
		const FRigElementKey Collar = Bone(TEXT("clavicle_r"));
		if (Rig.Contains(Collar))
		{
			FVector Glide = Rally::SupportRacket(Arm, Reach, Pose.GripInHand, StepIn, bKeep ? Ease.FitGrip : Driver->PreviousGrip);
			Ease.Settle(Arm, HandRight, Pose.GripInHand, Reach, Glide, Driver->Step);
			if (!Glide.IsNearlyZero())
			{
				FTransform Girdle = Rig.GetGlobalTransform(Collar);
				Girdle.AddToTranslation(Glide);
				Rig.SetGlobalTransform(Collar, Girdle);
			}
		}
		else Rally::LimitArm(Arm, Reach.Hand, Reach.ElbowPole);
		HandRight = Reach.Hand;
		Limb(Rig, TEXT("upperarm_r"), TEXT("lowerarm_r"), TEXT("hand_r"), HandRight, Reach.ElbowPole, Arm.Opening);
	}
	// Let the free hand yield to a close backhand. Use the solved rubber,
	// since wrist roll and a lunge can both change its position. Leave the
	// open service palm alone until it has released the ball.
	if (Pose.PalmWeight < 1.f && Rig.Contains(Palm) && Rig.Contains(Upper) && Rig.Contains(Lower))
	{
		const FTransform Grip = Pose.GripInHand * Rig.GetGlobalTransform(Hand);
		const FVector Centre = Grip.TransformPositionNoScale(FVector(0., 0., 100. * Rally::Court::GripToBlade));
		const FRigElementKey HandPoints[] = { Palm, Bone(TEXT("index_03_l")), Bone(TEXT("middle_03_l")), Bone(TEXT("ring_03_l")), Bone(TEXT("pinky_03_l")) };
		// The wrist can already be clear while the racket still crosses
		// the forearm. Sweep the elbow out and behind the stroke as a
		// unit, preserving the bend of the elbow and wrist.
		const FVector Near = FMath::ClosestPointOnSegment(Centre, Rig.GetGlobalTransform(Lower).GetLocation(),
			Rig.GetGlobalTransform(Palm).GetLocation());
		const double Open = (1. - Pose.PalmWeight) * (1. - FMath::SmoothStep(4., 21., FVector::Dist(Near, Centre)));
		if (Open > 0.)
		{
			const FVector Lever = Near - Rig.GetGlobalTransform(Upper).GetLocation();
			const FVector Out = FVector(.36, -.94, -.66) + (Near - Centre).GetClampedToMaxSize(10.) * .055;
			const FVector Axis = Lever ^ Out;
			const double Angle = FMath::Min(.60, 15. * Axis.Size() / (16. + Lever.SizeSquared()));
			Turn(Rig, Upper, FQuat(Axis.GetSafeNormal(UE_SMALL_NUMBER, FVector::ZAxisVector), Angle * Open));
		}
		FTransform Free = Rig.GetGlobalTransform(Palm);
		const FVector Closest = FMath::ClosestPointOnSegment(Centre, Free.GetLocation(),
			Free.TransformPositionNoScale(Driver->Fingers * 1.8));
		const FVector Apart = Closest - Centre;
		const double Side = 1. - FMath::SmoothStep(4., 22., Apart.Size());
		if (Side > 0.)
		{
			const FVector Pole = BendOf(Upper, Lower, Palm);
			const FVector Out = (Apart + FVector(6., -1., 2.)).GetSafeNormal(1.e-6, FVector::XAxisVector);
			Free.AddToTranslation(Out * (8.4 * Side * (1. - Pose.PalmWeight)));
			const FVector Clear = Rally::FreeHandClearance(Free.GetLocation() - Centre,
				Free.TransformPositionNoScale(Driver->Fingers) - Centre, Grip.GetUnitAxis(EAxis::X));
			Free.AddToTranslation(Clear * (1. - Pose.PalmWeight));
			// A partly curled little finger can hook the rim even with
			// both the wrist and the middle knuckle outside it.
			const FVector HandShift = Free.GetLocation() - Rig.GetGlobalTransform(Palm).GetLocation();
			FVector TipSlide = FVector::ZeroVector;
			for (const FRigElementKey& Tip : HandPoints)
			{
				if (!Rig.Contains(Tip)) continue;
				const FVector Point = Rig.GetGlobalTransform(Tip).GetLocation() + HandShift - Centre;
				const FVector Slide = Rally::FreeHandClearance(Point, Point, Grip.GetUnitAxis(EAxis::X));
				if (Slide.SizeSquared() > TipSlide.SizeSquared()) TipSlide = Slide;
			}
			Free.AddToTranslation(TipSlide.GetClampedToMaxSize(5.) * (1. - Pose.PalmWeight));
			Limb(Rig, TEXT("upperarm_l"), TEXT("lowerarm_l"), TEXT("hand_l"), Free, Pole);
		}
		// A reach over the corner lowers both shoulders. Keep the free
		// hand above the edge, lifting from the elbow as the fingers
		// approach it. In mesh space +Y is along the length of the table.
		Free = Rig.GetGlobalTransform(Palm);
		if (Free.GetLocation().Z < Driver->TableTop.Z + 24.)
		{
			double Lift = 0.;
			for (const FRigElementKey& Tip : HandPoints)
			{
				if (!Rig.Contains(Tip)) continue;
				Lift = FMath::Max(Lift, Rally::TableLift(Rig.GetGlobalTransform(Tip).GetLocation(), Driver->TableTop, 6.));
			}
			if (Lift > 0.)
			{
				const FVector Pole = BendOf(Upper, Lower, Palm);
				Free.AddToTranslation(FVector::UpVector * (Lift * (1. - Pose.PalmWeight)));
				Limb(Rig, TEXT("upperarm_l"), TEXT("lowerarm_l"), TEXT("hand_l"), Free, Pole);
			}
		}
		// Yielding to a close backhand can fold the wrist against the
		// shoulder. Open that elbow around its current bending plane.
		const FVector Joint = Rig.GetGlobalTransform(Lower).GetLocation();
		const FVector Arm = (Joint - Rig.GetGlobalTransform(Upper).GetLocation()).GetSafeNormal();
		const FVector Forearm = (Rig.GetGlobalTransform(Palm).GetLocation() - Joint).GetSafeNormal();
		const double Angle = FMath::Acos(Arm | Forearm);
		const double Excess = Angle - FMath::DegreesToRadians(144.);
		if (Excess > 0.)
			Turn(Rig, Lower, FQuat((Forearm ^ Arm).GetSafeNormal(UE_SMALL_NUMBER, FVector::XAxisVector), Excess));
		// A lifted elbow carries the fingers with it. Keep the free
		// wrist inside the same range as the hand holding the racket.
		const FTransform Solved = Rig.GetGlobalTransform(Palm);
		const FVector Axis = (Solved.GetLocation() - Joint).GetSafeNormal();
		const FVector Neutral = Solved.TransformVectorNoScale(Driver->FreeForearmAxis);
		const double Bend = FMath::Acos(FMath::Clamp(Axis | Neutral, -1., 1.));
		const double Low = FMath::SmoothStep(0., 7., Rally::TableLift(Solved.GetLocation(), Driver->TableTop, 18.));
		const double Limit = FMath::DegreesToRadians(FMath::Lerp(Rally::FArmLimits::MaxWrist, 28., Low));
		if (Bend > Limit)
			Turn(Rig, Palm, FQuat::Slerp(FQuat::Identity, FQuat::FindBetweenNormals(Neutral, Axis), 1. - Limit / Bend));
		// The wrist limit can curl a fingertip back through the rim.
		// Check the finished pose and turn the free arm as a unit,
		// preserving the solved wrist and elbow angles.
		const FVector Wrist = Solved.GetLocation() - Centre;
		if (Wrist.SizeSquared() < 32. * 32.)
		{
			const FVector Normal = Grip.GetUnitAxis(EAxis::X);
			const FVector Pivot = Rig.GetGlobalTransform(Upper).GetLocation();
			// When a finger curls around the rim its tip can already
			// be on the opposite side. Yield towards the palm.
			const double SideOfPalm = FMath::Clamp((Wrist | Normal) / 4., -1., 1.);
			FVector Avoid = FVector::ZeroVector;
			for (const FRigElementKey& Tip : HandPoints)
			{
				if (Tip == Palm || !Rig.Contains(Tip)) continue;
				const FVector Point = Rig.GetGlobalTransform(Tip).GetLocation();
				const FVector Relative = Point - Centre;
				const double Depth = Relative | Normal;
				const double Radial = FVector::VectorPlaneProject(Relative, Normal).Size();
				const double Penetration = FMath::Clamp(2.1 - Depth * SideOfPalm, 0., 5.) *
					(1. - FMath::SmoothStep(9., 12., Radial));
				const FVector Lever = (Point - Pivot) ^ Normal;
				const FVector Move = Lever * (SideOfPalm * Penetration / FMath::Max(100., Lever.SizeSquared()));
				if (Move.SizeSquared() > Avoid.SizeSquared()) Avoid = Move;
			}
			if (!Avoid.IsNearlyZero())
				Turn(Rig, Upper, FQuat::MakeFromRotationVector(Avoid.GetClampedToMaxSize(.16) * (1. - Pose.PalmWeight)));
		}
	}
}

FRigUnit_RallyTwist_Execute()
{
	URigHierarchy* Hierarchy = ExecuteContext.Hierarchy;
	if (!Hierarchy) return;
	URigHierarchy& Rig = *Hierarchy;
	for (const TCHAR* Side : { TEXT("l"), TEXT("r") })
	{
		const auto Named = [Side](const TCHAR* Name) { return FString(Name) + TEXT("_") + Side; };
		FVector Axis;
		// Twist bones numbered 01 sit next to the joint that turns.
		const FRigElementKey Forearm = Bone(*Named(TEXT("lowerarm"))), Hand = Bone(*Named(TEXT("hand")));
		const FRigElementKey Calf = Bone(*Named(TEXT("calf"))), Foot = Bone(*Named(TEXT("foot")));
		if (Rig.Contains(Forearm) && Rig.Contains(Hand))
		{
			const double Angle = TwistOf(Rig, Forearm, Hand, Axis);
			Share(Rig, Forearm, *Named(TEXT("lowerarm_twist_01")), Axis, 0.75 * Angle);
			Share(Rig, Forearm, *Named(TEXT("lowerarm_twist_02")), Axis, 0.38 * Angle);
		}
		if (Rig.Contains(Calf) && Rig.Contains(Foot))
		{
			const double Angle = TwistOf(Rig, Calf, Foot, Axis);
			Share(Rig, Calf, *Named(TEXT("calf_twist_01")), Axis, 0.7 * Angle);
			Share(Rig, Calf, *Named(TEXT("calf_twist_02")), Axis, 0.35 * Angle);
		}
		for (const bool bArm : { true, false })
		{
			// The skin at the shoulder and hip stays behind when the limb rolls.
			const FString Name = bArm ? TEXT("upperarm") : TEXT("thigh");
			const FRigElementKey Key = Bone(*Named(*Name));
			const FRigElementKey From = bArm ? Bone(*Named(TEXT("clavicle"))) : Bone(TEXT("pelvis"));
			const FRigElementKey Child = bArm ? Forearm : Calf;
			if (!Rig.Contains(Key) || !Rig.Contains(From) || !Rig.Contains(Child)) continue;
			const FTransform Rest = Rig.GetGlobalTransform(Key, true).GetRelativeTransform(Rig.GetGlobalTransform(From, true));
			const FTransform Now = Rig.GetGlobalTransform(Key).GetRelativeTransform(Rig.GetGlobalTransform(From));
			const FVector Along = Rig.GetGlobalTransform(Child, true).GetRelativeTransform(Rig.GetGlobalTransform(Key, true)).GetLocation().GetSafeNormal();
			const double Angle = FMath::UnwindRadians((Rest.GetRotation().Inverse() * Now.GetRotation()).GetTwistAngle(Along));
			Share(Rig, Key, *Named(*(Name + TEXT("_twist_01"))), Along, -0.7 * Angle);
			Share(Rig, Key, *Named(*(Name + TEXT("_twist_02"))), Along, -0.35 * Angle);
		}
	}
}
