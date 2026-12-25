#include "World/RallyAnim.h"

#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Court.h"
#include "World/RallyMoves.h"
#include "World/RallyPlayer.h"

void URallyAnim::NativeInitializeAnimation()
{
	Super::NativeInitializeAnimation();
	Player = Cast<ARallyPlayer>(TryGetPawnOwner());
	bMeasured = bStanding = false;
	Measure();
}

void URallyAnim::Measure()
{
	const USkeletalMeshComponent* Mesh = GetSkelMeshComponent();
	if (!Player || !Player->Moves || !Mesh || !Mesh->GetSkeletalMeshAsset()) return;
	const FReferenceSkeleton& Skeleton = Mesh->GetSkeletalMeshAsset()->GetRefSkeleton();
	const auto At = [&Skeleton](const TCHAR* Name)
	{
		FTransform T = FTransform::Identity;
		for (int32 B = Skeleton.FindBoneIndex(Name); B != INDEX_NONE; B = Skeleton.GetParentIndex(B)) T *= Skeleton.GetRefBonePose()[B];
		return T;
	};
	const auto Position = [&At](const TCHAR* Name) { return At(Name).GetLocation(); };
	if (Skeleton.FindBoneIndex(TEXT("hand_r")) == INDEX_NONE) return;
	Leg = FVector::Dist(Position(TEXT("thigh_l")), Position(TEXT("calf_l"))) + FVector::Dist(Position(TEXT("calf_l")), Position(TEXT("foot_l")));
	for (int32 F = 0; F < 2; ++F)
	{
		const FTransform Ankle = At(F ? TEXT("foot_r") : TEXT("foot_l"));
		const FVector Ball = Position(F ? TEXT("ball_r") : TEXT("ball_l"));
		AnkleToBall[F] = Ankle.InverseTransformPositionNoScale(Ball);
		SoleHeight[F] = Ball.Z;
	}
	const double Hand = FVector::Dist(Position(TEXT("hand_r")), Position(TEXT("middle_01_r")));
	Player->Size = Position(TEXT("head")).Z / Player->Moves->HeadHeight;
	// The grip was animated on one hand. A bigger or smaller hand holds the same place on its own palm.
	PaddleInHand = Player->Moves->Grip;
	PaddleInHand.ScaleTranslation(Hand / Player->Moves->HandLength);
	Player->Paddle->SetRelativeLocationAndRotation(PaddleInHand.GetLocation(), PaddleInHand.GetRotation());
	const FTransform Wrist = At(TEXT("hand_r"));
	const FVector Elbow = Wrist.InverseTransformPositionNoScale(Position(TEXT("lowerarm_r")));
	ForearmAxis = -Elbow.GetSafeNormal();
	UpperArm = FVector::Dist(Position(TEXT("upperarm_r")), Position(TEXT("lowerarm_r")));
	LowerArm = Elbow.Size();
	const FTransform Palm = At(TEXT("hand_l"));
	FreeForearmAxis = -Palm.InverseTransformPositionNoScale(Position(TEXT("lowerarm_l"))).GetSafeNormal();
	Fingers = Palm.InverseTransformPositionNoScale(0.5 * (Position(TEXT("middle_01_l")) + Position(TEXT("ring_01_l"))));
	const FVector Across = Palm.InverseTransformVectorNoScale(Position(TEXT("index_01_l")) - Position(TEXT("pinky_01_l")));
	PalmUp = (Across ^ Fingers).GetSafeNormal();
	Player->ElbowFromBlade = PaddleInHand.InverseTransformPositionNoScale(Elbow)
		- FVector(0., 0., 100. * Rally::Court::GripToBlade);
	bMeasured = true;
}

double URallyAnim::WristBend(bool bPlaying) const
{
	if (!Player || !bMeasured) return 0.;
	const USkeletalMeshComponent* Mesh = GetSkelMeshComponent();
	const FTransform Wrist = Mesh->GetSocketTransform(bPlaying ? TEXT("hand_r") : TEXT("hand_l"));
	const FVector Elbow = Mesh->GetSocketLocation(bPlaying ? TEXT("lowerarm_r") : TEXT("lowerarm_l"));
	const FVector FromElbow = (Wrist.GetLocation() - Elbow).GetSafeNormal();
	const FVector Neutral = Wrist.TransformVectorNoScale(bPlaying ? ForearmAxis : FreeForearmAxis);
	return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FromElbow | Neutral, -1., 1.)));
}

double URallyAnim::GripGap() const
{
	if (!Player || !bMeasured) return 0.;
	const FVector Blade(0., 0., 100. * Rally::Court::GripToBlade);
	const FVector Actual = Player->Paddle->GetComponentTransform().TransformPositionNoScale(Blade);
	return FVector::Dist(Actual, Player->PaddleTarget.TransformPositionNoScale(Blade));
}

void URallyAnim::NativeUpdateAnimation(float Delta)
{
	Super::NativeUpdateAnimation(Delta);
	if (!bMeasured) Measure();
	Pose.bActive = Player && bMeasured && Player->ReadyClip;
	if (!Pose.bActive) return;

	const auto SequenceOf = [](const FRallyClip* Clip) { return Clip ? Clip->Sequence.Get() : nullptr; };
	const FRallyClip* Ready = Player->ReadyClip;
	ReadyMove = SequenceOf(Ready);
	ReadyTime = Ready->Length > 0.f ? float(FMath::Fmod(Player->Clock, double(Ready->Length))) : 0.f;
	FirstMove = Player->Playing[0].Clip ? SequenceOf(Player->Playing[0].Clip) : ReadyMove.Get();
	SecondMove = Player->Playing[1].Clip ? SequenceOf(Player->Playing[1].Clip) : ReadyMove.Get();
	FirstTime = float(Player->Playing[0].Time);
	SecondTime = float(Player->Playing[1].Time);
	MoveMix = float(Player->Mix);
	MoveWeight = float(Player->Weight);
	Service = 0.;
	ForehandLoad = 0.;
	Counterbalance = 0.;
	FreeArmSpread = HighLoop = 0.;
	Opening = 0.;
	HighBackhand = 0.;
	double Bank = 0., Rise = 0., Extension = 0.;
	for (int32 Index = 0; Index < 2; ++Index)
	{
		const auto& Move = Player->Playing[Index];
		if (!Move.Clip) continue;
		const double Time = Move.Time - Move.Clip->Contact;
		const double Share = Player->Weight * (Index ? Player->Mix : 1. - Player->Mix);
		if (Move.Clip->Toss > 0.)
		{
			Service += Share * (1. - Player->BackhandServe) * FMath::SmoothStep(-.85, -.50, Time)
				* (1. - FMath::SmoothStep(.145, .34, Time));
			// After release sweep the fingertips over the table corner
			// before folding the empty arm back to the hip.
			Counterbalance += .29 * Share * FMath::SmoothStep(-.39, -.22, Time)
				* (1. - FMath::SmoothStep(-.14, .025, Time));
			FreeArmSpread += Share * Player->BackhandServe;
		}
		if (Move.Name == TEXT("bh_drive") || Move.Name == TEXT("bh_block") ||
			Move.Name == TEXT("bh_lob") || Move.Name == TEXT("bh_smash") || Move.Name == TEXT("bh_chop"))
		{
			// Open the elbow before the racket crosses the free side.
			FreeArmSpread += Share * FMath::SmoothStep(.01, .22, Move.Time)
				* (1. - FMath::SmoothStep(.025, .22, Time));
		}
		if (Move.Name == TEXT("fh_loop"))
			HighLoop += Share * FMath::SmoothStep(-.26, -.12, Time) * (1. - FMath::SmoothStep(.04, .22, Time));
		const bool bLow = Move.Name == TEXT("fh_open_loop");
		if (bLow || Move.Name == TEXT("fh_loop") || Move.Name == TEXT("fh_drive") || Move.Name == TEXT("fh_smash"))
		{
			ForehandLoad += Share * FMath::SmoothStep(-.36, -.16, Time) * (1. - FMath::SmoothStep(-.115, .025, Time));
			// Dip the playing shoulder along the turned shoulder line.
			// Start extending the legs while the tip is still underneath.
			const double Load = Share * FMath::SmoothStep(.08, double(Move.Clip->Backswing), Move.Time);
			Counterbalance += Load * (bLow ? .49 : .29) * (1. - FMath::SmoothStep(-.135, .074, Time));
			Bank += Load * (bLow ? 15. : Move.Name == TEXT("fh_loop") ? 10. : 5.)
				* (1. - FMath::SmoothStep(-.12, .086, Time));
			if (bLow)
			{
				Rise += Load * (1. - FMath::SmoothStep(.004, .13, Time));
				// Let the racket clear the hip before completing the
				// transfer onto the front leg. Keep the hand out in front.
				Extension += 6. * Load * FMath::SmoothStep(-.21, -.080, Time) * (1. - FMath::SmoothStep(-.018, .102, Time));
			}
		}
		if (bLow)
			Opening += Share * FMath::SmoothStep(-.32, -.17, Time) * (1. - FMath::SmoothStep(.032, .152, Time));
		if (Move.Name == TEXT("bh_smash"))
			HighBackhand += Share * FMath::SmoothStep(-.29, -.14, Time) * (1. - FMath::SmoothStep(-.064, -.005, Time));
	}

	const FTransform Actor = Player->GetActorTransform(), Component = GetSkelMeshComponent()->GetComponentTransform();
	TableTop = Component.InverseTransformPosition(Player->TableTop);
	ImpactCentre.Reset();
	if (const FVector* Impact = Player->ContactCentre())
		ImpactCentre = Component.InverseTransformPosition(*Impact);
	// Rotations are written in the player's axes (X forward, Y right) and then carried into the mesh's own.
	const FQuat ToPlayer = Component.GetRelativeTransform(Actor).GetRotation();
	const double Size = Player->Size;
	Relaxed = FMath::FInterpTo(Relaxed, Player->bPointOver ? 1.f : 0.f, Delta, 4.f);

	// Feet.
	// Ask a moment ahead, so a step lands when the move needs it.
	const Rally::FFootwork::FStance Stance = Player->StanceIn(0.14), Drawn = Player->StanceIn(0.);
	const bool bReset = !bStanding || FVector::DistSquared(LastPlace, Actor.GetLocation()) > FMath::Square(0.8 * Leg);
	if (bReset)
	{
		Footwork.Reset(Actor, Drawn);
		LastVelocity = Player->LocalVelocity;
		Push = FVector::ZeroVector;
		bStanding = true;
	}
	LastPlace = Actor.GetLocation();
	const auto Previous = [this](const TCHAR* Name) { return GetSkelMeshComponent()->GetSocketTransform(Name, RTS_Component); };
	PreviousPelvis = Previous(TEXT("pelvis")).GetLocation();
	PreviousHead = Previous(TEXT("head")).GetLocation();
	PreviousUpper = (Previous(TEXT("lowerarm_r")).GetLocation() - Previous(TEXT("upperarm_r")).GetLocation()).GetSafeNormal();
	PreviousGrip = (PaddleInHand * Previous(TEXT("hand_r"))).GetRotation();
	Step = Delta;
	bRestart = bReset;
	Cuts = Player->Cuts;
	ContactWeight = Player->ContactWeight;
	ToContact = Player->ToContact;
	FreeArc = Player->FreeArc;
	// A fresh pose owes nothing to the one before.
	const bool bFree = bReset || Delta <= 0.f;
	RollStep = bFree ? UE_PI : (3.3 + 1.6 * ContactWeight) * Delta;
	FreeTurn = bFree ? 2. : 1. - FMath::Cos(FMath::Min(3.14, 16. * Delta));
	HipInertia = bFree ? 0. : FMath::Exp(-Delta / 0.034);
	HipRiseLimit = bFree ? 0. : 3.2 * Leg * Delta;
	Footwork.Update(Actor, Actor.GetRotation().RotateVector(Player->LocalVelocity), Stance, Delta);
	// Blending different heel pitches and headings rolls the outside edge
	// slightly below the bind plane. Allow up to 0.3 mm for that arc. The
	// correction vanishes at either endpoint and on a held service pose.
	const double EdgeClearance = .03 * Size * 4. * MoveMix * (1. - MoveMix) * MoveWeight;
	FRallyFoot* Feet[] = { &Pose.FootLeft, &Pose.FootRight };
	for (int32 F = 0; F < 2; ++F)
	{
		const Rally::FFootwork::FFoot& Foot = Footwork.Feet[F];
		Feet[F]->Ground = Component.InverseTransformPosition(FVector(Foot.Position.X, Foot.Position.Y, Actor.GetLocation().Z));
		Feet[F]->Ground.Z += SoleHeight[F] + EdgeClearance;
		Feet[F]->Raise = float(Foot.Raised);
		Feet[F]->Turn = float(FMath::FindDeltaAngleDegrees(Actor.Rotator().Yaw + Drawn.Yaw[F], Foot.Yaw));
	}

	// Lean into starts and stops, and sink for low balls.
	const FVector Change = Delta > 0.f ? (Player->LocalVelocity - LastVelocity) / Delta : FVector::ZeroVector;
	LastVelocity = Player->LocalVelocity;
	Push = FMath::Lerp(Push, Change.GetClampedToMaxSize(1400.), 1. - FMath::Exp(-9. * Delta));
	const double Guard = (1. - Player->Weight) * (1. - Relaxed);
	const double Track = Player->Tracking * (0.3 + 0.7 * Guard);
	const double Breathe = FMath::Sin(Player->Clock * 2.7 + (Player->GetActorForwardVector().X < 0. ? 1.8 : 0.));
	const double Pitch = FMath::Clamp(-0.004 * Push.X, -6., 6.) - 6. * Player->Crouch + 0.85 * Breathe;
	// For a backhand the playing shoulder leads over the planted feet.
	// Without this turn a cut across the chest forces the wrist to fold.
	const double Yaw = 12. * Track - 38. * Player->BackhandServe + Player->Coil;
	const double Roll = Bank + FMath::Clamp(0.006 * Push.Y + 2.5 * Track, -8., 8.);
	const FQuat Lean = FRotator(Pitch + Player->ClearLane.X, Yaw, Roll + Player->ClearLane.Y).Quaternion();
	Pose.Lean = (ToPlayer.Inverse() * Lean * ToPlayer).GetNormalized();
	// The pelvis keeps to the body's place more than the feet do, so a step starts from the hips.
	const FVector Middle = 0.5 * (Footwork.Feet[0].Position + Footwork.Feet[1].Position);
	const FVector2D Base = (Drawn.Place[0] + Drawn.Place[1]) * 0.5;
	FVector Shift = 0.55 * (Actor.TransformPositionNoScale(FVector(Base, 0.)) - Middle);
	Shift += Actor.GetUnitAxis(EAxis::Y) * (3.8 * Track * Size);
	Shift -= Actor.GetUnitAxis(EAxis::X) * (Extension * Size);
	Shift.Z = 0.;
	Pose.HipShift = Component.InverseTransformVector(Shift + Footwork.Transfer * Size + Player->WeightShift)
		+ FVector(0., 0., Size * (0.65 * Breathe - (10. - 6. * Rise) * Player->Crouch));

	Pose.HandRight = PaddleInHand.Inverse() * Player->PaddleTarget.GetRelativeTransform(Component);
	HighLoop *= FMath::SmoothStep(100. * Size, 128. * Size, Pose.HandRight.GetLocation().Z);
	Pose.HandWeight = 1.f;
	Pose.GripInHand = PaddleInHand;
	Pose.PalmTarget = Component.InverseTransformPosition(Player->PalmTarget);
	Pose.PalmWeight = float(Player->PalmWeight);
	Pose.Look = Component.InverseTransformPosition(Player->LookTarget);
	Pose.LookWeight = FMath::Lerp(0.8f, 0.25f, Relaxed);
}
