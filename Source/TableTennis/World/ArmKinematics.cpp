#include "World/ArmKinematics.h"

#include "Court.h"
#include "World/Glide.h"

namespace Rally
{
	namespace
	{
		struct FCandidate
		{
			FReach Reach;
			double Cost;
		};

		// Closest pole on the elbow circle satisfying dot(pole, direction) >= bound.
		// This bounds the turn of the arm and the bend of the wrist without
		// translating the racket or shortening either bone.
		FVector ConstrainPole(const FVector& Axis, const FVector& Pole, const FVector& Direction, double Bound)
		{
			if ((Pole | Direction) >= Bound) return Pole;
			const FVector Last = FVector::VectorPlaneProject(Direction, Axis);
			const double Radius = Last.Size();
			if (Radius < 1.e-5) return Pole;
			const FVector Nearest = Last / Radius;
			const double Cosine = FMath::Clamp(Bound / Radius, -1., 1.);
			const FVector Tangent = Axis ^ Nearest;
			const double Sine = FMath::Sqrt(1. - Cosine * Cosine);
			return Nearest * Cosine + Tangent * ((Tangent | Pole) < 0. ? -Sine : Sine);
		}

		FVector LimitElevation(const FArm& Arm, const FVector& Axis, const FVector& Pole, double Along, double Height)
		{
			const FVector Down = Arm.Out ^ Arm.Forward;
			if (Down.IsNearlyZero() || Height < 1.e-5) return Pole;
			const double Limit = Arm.Upper * FMath::Cos(FMath::DegreesToRadians(FArmLimits::MaxShoulder));
			return ConstrainPole(Axis, Pole, Down, (Limit - Along * (Axis | Down)) / Height);
		}
	}

	double TableLift(const FVector& Point, const FVector& Surface, double Clearance)
	{
		const FVector Delta = Surface - Point;
		if (Delta.Z <= -Clearance) return 0.;
		const double Edge = FMath::Max(FMath::Abs(Delta.Y) - 100. * Court::HalfLength,
			FMath::Abs(Delta.X) - 100. * Court::HalfWidth);
		return (1. - FMath::SmoothStep(0., 12., Edge)) * FMath::Min(Clearance + Delta.Z, 40.);
	}

	FVector FreeHandClearance(const FVector& Wrist, const FVector& Knuckle, const FVector& Normal)
	{
		// On the way back to guard the wrist can cross the rim well
		// before the fingers. Slide the hand in the plane of the rubber
		// so a tilted blade never flips the hand to the other face.
		FVector Slide = FVector::ZeroVector;
		for (const FVector& Point : { Knuckle, Wrist })
		{
			const FVector Offset = Point + Slide;
			const double Axial = Offset | Normal;
			const FVector Radial = Offset - Normal * Axial;
			const double Gap = Radial.Size() - 100. * Court::BladeRadius;
			const double Across = 1. - FMath::SmoothStep(2., 5., FMath::Abs(Axial));
			Slide += Radial.GetSafeNormal() * (FMath::Clamp(3.4 - Gap, 0., 4.) * Across);
		}
		return Slide;
	}

	void LimitArm(const FArm& Arm, FTransform& Goal, const FVector& Pole)
	{
		const FVector Offset = Goal.GetLocation() - Arm.Shoulder;
		const FVector Axis = Offset.GetSafeNormal(1.e-6, FVector::DownVector);
		const double D = FMath::Clamp(Offset.Size(), FArmLimits::Span(Arm.Upper, Arm.Lower, FArmLimits::MaxFlex),
			FArmLimits::Span(Arm.Upper, Arm.Lower, FArmLimits::MinFlex));
		Goal.SetLocation(Arm.Shoulder + Axis * D);
		const double Along = (D * D + Arm.Upper * Arm.Upper - Arm.Lower * Arm.Lower) / (2. * D);
		const double Height = FMath::Sqrt(FMath::Max(0., Arm.Upper * Arm.Upper - Along * Along));
		const FVector Bend = FVector::VectorPlaneProject(Pole, Axis).GetSafeNormal();
		const FVector Forearm = (Axis * (D - Along) - Bend * Height).GetSafeNormal();
		const FVector Neutral = Goal.TransformVectorNoScale(Arm.ForearmInHand);
		const double Max = FMath::DegreesToRadians(FArmLimits::MaxWrist);
		if ((Forearm | Neutral) < FMath::Cos(Max))
		{
			const FQuat Align = FQuat::FindBetweenNormals(Neutral, Forearm);
			const FQuat Turn = FQuat::Slerp(FQuat::Identity, Align, 1. - Max / Align.GetAngle());
			Goal.SetRotation((Turn * Goal.GetRotation()).GetNormalized());
		}
	}

	static FReach FitHandle(const FArm& Arm, const FTransform& Hand, const FTransform& GripInHand, bool bAllowRoll)
	{
		const FTransform Grip = GripInHand * Hand;
		const FVector Normal = Grip.GetUnitAxis(EAxis::X);
		const FVector Shaft = Grip.GetUnitAxis(EAxis::Z);
		const FVector OldShaft = FVector::VectorPlaneProject(Arm.LastShaft, Normal).GetSafeNormal();
		const FVector Centre = Grip.GetLocation() + Shaft * (100. * Court::GripToBlade);
		const double Near = FArmLimits::Span(Arm.Upper, Arm.Lower, FArmLimits::MaxFlex);
		const double Far = FArmLimits::Span(Arm.Upper, Arm.Lower, FArmLimits::MinFlex);
		// Keep the upper arm on the outside of the rib cage. Across the body
		// the elbow comes forward instead, as it does on a backhand.
		const double Cross = FMath::SmoothStep(-.2, .95, -((Hand.GetLocation() - Arm.Shoulder) | Arm.Out) / Arm.Upper);
		const FVector Outside = (Arm.Out + Arm.Forward * (.38 + 1.22 * Cross)).GetSafeNormal();
		// On a faster pendulum the head hangs down. Let the elbow
		// lead above the grip, clear of the ribs. Holding the same
		// low elbow as an underside brush kinks the wrist outward.
		const double Hanging = Arm.Service * FMath::SmoothStep(-.15, .42, -Shaft.Z)
			* (1. - FMath::SmoothStep(.58, .89, Normal.Z));
		// With the rubber open, rolling the grip turns the tip almost
		// entirely in the overhead view. Keep the planned sweep through
		// the underside brush instead of straightening the wrist early.
		const double Cut = Arm.Service * FMath::SmoothStep(.86, .97, Normal.Z);
		const double RollWeight = .17 + .55 * Arm.Service + 1.65 * Cut;
		const double Room = Outside.IsNearlyZero() ? 0. : Arm.Upper * (.39 - .23 * Hanging);
		// On a low forehand brush, carry the tip out beside the hand.
		// Let the handle turn up as the racket passes the shoulder. This
		// is a roll in the rubber plane, leaving centre and face invariant.
		FVector Brush = FVector::ZeroVector, Lead = FVector::ZeroVector;
		double LowBrush = 0.;
		if (Arm.Opening > 0.)
		{
			const FVector Level = (FVector::UpVector ^ Normal).GetSafeNormal();
			const double Lift = (Centre.Z - Arm.Shoulder.Z) / Arm.Upper;
			// Keep the tip below the hand through the draw. As the hand
			// rises, allow the blade to follow it past shoulder height.
			// A turned trunk can make a diagonal hit look square in
			// shoulder space. Only keep the tip level on a low, square ball.
			const FVector Right = Arm.CourtRight.IsNearlyZero() ? Arm.Out : Arm.CourtRight;
			const double Angle = FMath::Max(FMath::Abs(Normal | Arm.Out), FMath::Abs(Normal | Right));
			LowBrush = Arm.Opening * (1. - FMath::SmoothStep(-.73, -.43, Lift)) *
				(1. - FMath::SmoothStep(.04, .32, Angle));
			const double Rise = -.21 + .38 * FMath::SmoothStep(-1.46, -.57, Lift)
				+ .75 * FMath::SmoothStep(-.69, .54, Lift);
			Brush = FQuat(Normal, Rise).RotateVector(Level);
			// Keep the hinge below the shoulder and outside the ribs. Pushing
			// the elbow toward the net as the hand passes the knee turns the
			// forearm outwards and winds the upper arm through the chest.
			const double Extend = FMath::SmoothStep(-1.60, -.32, Lift);
			Lead = FMath::Lerp(-.43, .27, Extend) * Normal.GetSafeNormal2D() +
				FMath::Lerp(.38, .04, Extend) * Arm.Out - FVector::UpVector;
		}
		const double NeutralDot = FMath::Cos(FMath::DegreesToRadians(FArmLimits::MaxWrist - 6. - 14. * LowBrush - 8. * Arm.Service));
		const auto Evaluate = [&](double Roll) -> FCandidate
		{
			const FQuat Turn(Normal, Roll);
			const FTransform Goal((Turn * Hand.GetRotation()).GetNormalized(),
				Centre + Turn.RotateVector(Hand.GetLocation() - Centre));
			const FVector Offset = Goal.GetLocation() - Arm.Shoulder;
			const double Length = Offset.Size();
			const FVector Axis = Offset.GetSafeNormal(1.e-6, FVector::YAxisVector);
			const double D = FMath::Clamp(Length, Near, Far);
			const double Along = (D * D + Arm.Upper * Arm.Upper - Arm.Lower * Arm.Lower) / (2. * D);
			const double Height = FMath::Sqrt(FMath::Max(0., Arm.Upper * Arm.Upper - Along * Along));
			const FVector Neutral = Goal.TransformVectorNoScale(Arm.ForearmInHand);
			const FVector Preferred = FVector::VectorPlaneProject(Arm.ElbowPole, Axis).GetSafeNormal();
			// The elbow lies on a circle. The closest wrist alignment is opposite the
			// neutral forearm projected on that circle. Bias toward the authored elbow.
			const FVector Ideal = FVector::VectorPlaneProject(-Neutral, Axis);
			// During service the forearm folds under a raised elbow. Bias the
			// entire arc, so the solver cannot jump to the low-elbow branch at impact.
			const double Hinge = .36 + 1.65 * Arm.Service - 1.10 * Hanging;
			// Keep the elbow hanging below the shoulder as the legs load.
			// The hand can turn the rubber about its normal instead of
			// lifting the entire elbow and then flipping it at contact.
			const FVector Vertical = FVector::VectorPlaneProject(FVector::UpVector, Axis);
			const FVector GuidePole = Ideal + Hinge * Preferred + (.22 * Hanging - 1.22 * Arm.ForehandLoad) * Vertical;
			FVector Pole = GuidePole.GetSafeNormal(1.e-6, Preferred);
			const double Base = Along * (Axis | Outside);
			const double Margin = Base + Height * (Outside | Pole);
			const double Crowded = 1. - FMath::SmoothStep(Room - 8., Room + 4., Margin);
			if (Crowded > 0. && Room > 0.)
			{
				// Follow the lower part of the elbow arc around the ribs.
				const FVector Up = Arm.Forward ^ Arm.Out;
				const FVector Guide = FVector::VectorPlaneProject(Outside - .54 * Up, Axis);
				Pole = (GuidePole + Crowded * (.9 * Preferred + Guide)).GetSafeNormal(1.e-6, Preferred);
			}
			FVector LowPole = Pole;
			if (Arm.Opening > 0.)
			{
				const double Relax = .54 + .26 * Arm.ForehandLoad;
				LowPole = (FVector::VectorPlaneProject(Lead, Axis) + Relax * Ideal).GetSafeNormal(1.e-6, Pole);
				Pole = FMath::Lerp(Pole, LowPole, Arm.Opening).GetSafeNormal(1.e-6, Pole);
			}
			if (Pole.IsNearlyZero()) Pole = (Axis ^ (FMath::Abs(Axis.Z) < .9 ? FVector::UpVector : FVector::RightVector)).GetSafeNormal();
			const FVector LastBend = Goal.TransformVectorNoScale(Arm.LastWrist);
			if (!LastBend.IsNearlyZero() && Arm.Service < 1. && Arm.FreeTurn < 2.)
			{
				// Share a fast change between hand and elbow. If maintaining the
				// old wrist angle would require flipping the elbow, yield to the
				// incoming swing before enforcing the anatomical bounds below.
				const double Slow = (Arm.Lower * (1. - .53 * Arm.FreeTurn) - (D - Along) * (Axis | LastBend)) / Height;
				const FVector NearLast = ConstrainPole(Axis, Pole, -LastBend, Slow);
				const double Share = .68 * (1. - Arm.Service) * FMath::SmoothStep(.05, .8, Pole | NearLast);
				Pole = FMath::Lerp(Pole, NearLast, Share).GetSafeNormal(1.e-6, Pole);
			}
			const double WristBound = (Arm.Lower * NeutralDot - (D - Along) * (Axis | Neutral)) / Height;
			Pole = ConstrainPole(Axis, Pole, -Neutral, WristBound);
			if (Arm.FreeTurn < 2. && !Arm.LastUpper.IsNearlyZero())
			{
				const double UpperBound = (Arm.Upper * (1. - Arm.FreeTurn) - Along * (Axis | Arm.LastUpper)) / Height;
				Pole = ConstrainPole(Axis, Pole, Arm.LastUpper, UpperBound);
				// The speed preference can push the wrist outside its
				// anatomical cone, especially on a late low-frame-rate
				// turn. Find the closest bend on that cone before comparing
				// the cost of the different rolls below.
				const double MaxBend = FMath::Cos(FMath::DegreesToRadians(FArmLimits::MaxWrist - 1. - 16. * Arm.Service));
				const double Aim = (Arm.Lower * MaxBend - (D - Along) * (Axis | Neutral)) / Height;
				Pole = ConstrainPole(Axis, Pole, -Neutral, FMath::Lerp(Pole | -Neutral, Aim, Arm.ContactWeight));
			}
			// A low, square draw can open the elbow to the side while the
			// tip trails the hand. Close that freedom as the legs unload,
			// even if the rubber still faces straight down the line.
			if (Arm.Opening > 0.)
			{
				const double Loaded = LowBrush * FMath::SmoothStep(.08, .42, Arm.ForehandLoad);
				const double Limit = .46 * FMath::Sqrt(Arm.Opening) * (1. - .76 * Loaded);
				Pole = ConstrainPole(Axis, Pole, FVector::UpVector ^ Axis, Limit - 1.);
			}
			Pole = LimitElevation(Arm, Axis, Pole, Along, Height);
			const FVector Forearm = (Axis * (D - Along) - Pole * Height) / Arm.Lower;
			const FVector Upper = (Axis * Along + Pole * Height) / Arm.Upper;
			// A bent elbow can have two similarly good fits on opposite sides.
			// Do not flip between them in the space of a frame.
			const double Flip = FMath::Max(0., 1. - (Upper | Arm.LastUpper) - Arm.FreeTurn);
			// A modest roll about the rubber normal can move the wrist
			// across the shoulder on a close backhand. Keep that roll
			// continuous even when two elbow solutions exchange cost.
			const FVector Handle = Turn.RotateVector(Shaft);
			// Pole x Axis is the bend plane's normal. Even a moderate
			// flexion can roll the elbow inside the wrist. Prefer a little
			// handle roll to lifting the hinge out from under the forearm.
			const double Outward = FMath::Max(0., (Pole ^ Axis).Z - .24);
			const double Twist = OldShaft.IsNearlyZero() ? 0. :
				FMath::Max(0., 1. - (Handle | OldShaft) - Arm.FreeTurn);
			const double Bend = FMath::Acos(FMath::Clamp(Forearm | Neutral, -1., 1.));
			const double Strain = FMath::Max(0., Bend - FMath::DegreesToRadians(29.));
			const double Draw = Arm.ForehandLoad * Arm.Opening * (1. - LowBrush);
			const double Folded = FMath::Max(0., .962 * (Arm.Upper + Arm.Lower) - D);
			// Compare deflection in the hand's axes. The forearm can turn the
			// whole racket quickly without the wrist itself changing angle.
			const double Snap = LastBend.IsNearlyZero() ? 0. :
				FMath::Max(0., 1. - (LastBend | Forearm) - .28 * Arm.FreeTurn);
			// Price a forced correction of the wrist in the same units
			// as an overextended elbow. Near the sweep even ten degrees
			// can take the visible centre several centimetres off the ball.
			const double ReachError = Arm.Lower * FMath::Max(0., Bend - 1.12);
			const double ShaftTurn = Arm.LastShaft.IsNearlyZero() ? 0. :
				FMath::Max(0., 1. - (Handle | Arm.LastShaft) - 1.7 * Arm.FreeTurn);
			const double RollChange = FMath::Max(0., 1. - FMath::Cos(Roll - Arm.LastRoll) - .85 * Arm.FreeTurn);
			// A low flick can clear the top while putting the wrist
			// through it. Roll the handle under a raised elbow instead.
			const double Raise = Arm.TableTop ? TableLift(Goal.GetLocation(), *Arm.TableTop, 5.) : 0.;
			const double Cost = RollWeight * Roll * Roll + 0.18 * Bend * Bend + 1.85 * Strain * Strain
				+ 1.4 * Raise * Raise
				+ .14 * Draw * FMath::Square(Folded) / (1. + FMath::Square(Folded / 4.))
				+ (1. - Arm.Service) * (4. + 5. * Arm.Opening) * Snap + Arm.Opening * Bend * Bend
				+ 6. * Arm.Opening * Twist
				+ 0.060 * (1. - (Preferred | Pole)) + 0.006 * FMath::Square(FMath::Max(0., Length - Far + 3.))
				+ 1.7 * Arm.ForehandLoad * (1. - Arm.Opening) * FMath::Square(FMath::Max(0., Upper.Z + .62))
				+ Arm.Opening * ((6. + 6. * LowBrush) * (1. - (Handle | Brush)) + (2. - 1.4 * LowBrush) * (1. - (Pole | LowPole))
					+ 14. * (1. - LowBrush) * Outward * Outward)
				+ 0.005 * (1. - .93 * Arm.Opening) * FMath::Square(FMath::Max(0., Room - Base - Height * (Outside | Pole)))
				+ .035 * FMath::Square(FMath::Max(0., Near + 2. - Length))
				+ .65 * FMath::Square(Length - D) + (6. + 18. * Arm.ContactWeight) * FMath::Square(FMath::Max(0., Bend - .96))
				+ .5 * Arm.ContactWeight * FMath::Square(ReachError)
				+ 24. * Arm.Service * FMath::Square(FMath::Max(0., Bend - .69))
				+ 3.4 * Flip + 99. * Flip * Flip + 1.05 * Twist + 30. * ShaftTurn * ShaftTurn + 5. * RollChange * RollChange;
			return { { Goal, Pole, Bend }, Cost };
		};

		// Bounded scalar optimisation, fixed cost and no allocations on the animation worker.
		// Refine the minimum of a quadratic through three neighbouring rolls.
		double Angle = 0.;
		FCandidate Best = Evaluate(Angle);
		if (!bAllowRoll) return Best.Reach;
		if (!OldShaft.IsNearlyZero())
		{
			const double Previous = FMath::Clamp(FMath::Atan2((Shaft ^ OldShaft) | Normal, Shaft | OldShaft), -.87, .87);
			const FCandidate Kept = Evaluate(Previous);
			if (Kept.Cost < Best.Cost)
			{
				Angle = Previous;
				Best = Kept;
			}
		}
		// A hand close to the shoulder can have two separate ranges of
		// usable handle angles. Probe both before refining a cramped one.
		const double Length = FVector::Distance(Arm.Shoulder, Best.Reach.Hand.GetLocation());
		const double RollRange = FMath::Lerp(1., UE_DOUBLE_HALF_PI, Arm.ContactWeight);
		if (Arm.ContactWeight > .01 && (Length < Near || Length > Far || Best.Reach.Bend > .98))
		{
			for (double Scale : { -1., -.89, -.65, -.35, .35, .65, .89, 1. })
			{
				const double Roll = RollRange * Scale;
				const FCandidate Alt = Evaluate(Roll);
				if (Alt.Cost < Best.Cost)
				{
					Best = Alt;
					Angle = Roll;
				}
			}
		}
		for (double Step : { 0.46, 0.24, 0.12, 0.055 })
		{
			const FCandidate A = Evaluate(Angle - Step);
			const FCandidate B = Evaluate(Angle + Step);
			const double Curve = A.Cost + B.Cost - 2. * Best.Cost;
			const double Offset = Curve > 1.e-6 ? FMath::Clamp(0.5 * (A.Cost - B.Cost) / Curve, -1., 1.) : A.Cost < B.Cost ? -1. : 1.;
			const double Rolled = FMath::Clamp(Angle + Step * Offset, -RollRange, RollRange);
			const FCandidate Trial = Evaluate(Rolled);
			if (Trial.Cost < Best.Cost)
			{
				Best = Trial;
				Angle = Rolled;
			}
		}
		// When the elbow comes down, two fits on either side of the
		// forearm can exchange cost. Bound just the IK correction around
		// the normal. The face, centre and player-driven turn stay exact.
		if (Arm.Service > 0. && !Arm.LastShaft.IsNearlyZero())
		{
			const double Rolled = FMath::Clamp(Angle, Arm.LastRoll - Arm.RollStep, Arm.LastRoll + Arm.RollStep);
			if (Angle != Rolled) return Evaluate(FMath::Lerp(Angle, Rolled, Arm.Service)).Reach;
		}
		return Best.Reach;
	}

	FReach FitPlayingArm(const FArm& Arm, const FTransform& Hand, const FTransform& GripInHand)
	{
		return FitHandle(Arm, Hand, GripInHand, true);
	}

	FVector ShoulderGlide(const FArm& Arm, FReach& Reach, double StepIn)
	{
		// Late backhand changes can exhaust both in-plane roll and the
		// elbow's turn budget. Work backwards from the grip, keeping the
		// face still. The shoulder girdle can glide a little over the ribs.
		const double Limit = FMath::DegreesToRadians(FArmLimits::MaxWrist - 1.);
		const FVector Hand = Reach.Hand.GetLocation() - Arm.Shoulder;
		const double D = Hand.Size();
		const double SpanNeeded = FMath::Clamp(D, FArmLimits::Span(Arm.Upper, Arm.Lower, FArmLimits::MaxFlex),
			FArmLimits::Span(Arm.Upper, Arm.Lower, FArmLimits::MinFlex));
		// The collar lifts for an overhead reach as well as for a
		// reach over the net. Keep the same span and wrist limits.
		const double High = FMath::SmoothStep(.36, 1.12, Hand.Z / Arm.Upper) * Arm.ContactWeight;
		const double Travel = (.145 + .028 * Arm.ContactWeight + .139 * FMath::Max(StepIn, High)) * Arm.Upper;
		const FVector Direction = Hand.GetSafeNormal(1.e-6, FVector::YAxisVector);
		if (Reach.Bend <= Limit || FMath::Abs(SpanNeeded - D) > Travel)
		{
			return Direction * FMath::Clamp(D - SpanNeeded, -Travel, Travel);
		}
		// A hand at full extension can run out of wrist angle before
		// running out of arm. Solve the two constraints together, starting
		// with the elbow on the nearest usable bend circle.
		const double Along = (SpanNeeded * SpanNeeded + Arm.Upper * Arm.Upper - Arm.Lower * Arm.Lower) / (2. * SpanNeeded);
		const double Height = FMath::Sqrt(FMath::Max(0., Arm.Upper * Arm.Upper - Along * Along));
		const FVector Forearm = (Direction * (SpanNeeded - Along) - Reach.ElbowPole * Height).GetSafeNormal();
		const FVector Neutral = Reach.Hand.TransformVectorNoScale(Arm.ForearmInHand);
		const FQuat Align = FQuat::FindBetweenNormals(Forearm, Neutral);
		const double Step = FMath::Min(.26, Arm.FreeTurn < 2. ? FMath::Acos(1. - Arm.FreeTurn) : .26);
		const double MaxTurn = FMath::Lerp(Step, .78, Arm.ContactWeight);
		const double Amount = FMath::Min(Reach.Bend - Limit, MaxTurn) / Reach.Bend;
		const FVector Aim = FQuat::Slerp(FQuat::Identity, Align, Amount).RotateVector(Forearm);
		const FVector Target = Hand - Aim * Arm.Lower;
		// The radial error alone needs translation. The remaining correction
		// is a turn at the shoulder, so neither segment is stretched.
		const FVector Primary = Target.GetSafeNormal(1.e-6, Direction);
		const double Cos = Primary | Aim;
		const double Limited = FMath::Clamp(Cos, FMath::Cos(FMath::DegreesToRadians(FArmLimits::MaxFlex)),
			FMath::Cos(FMath::DegreesToRadians(FArmLimits::MinFlex)));
		const FVector Across = FVector::VectorPlaneProject(Primary, Aim).GetSafeNormal(1.e-6, Reach.ElbowPole);
		const FVector Upper = Cos == Limited ? Primary : Aim * Limited + Across * FMath::Sqrt(1. - Limited * Limited);
		const FVector Shift = (Target - Upper * Arm.Upper).GetClampedToMaxSize(Travel);
		const FVector Axis = (Hand - Shift).GetSafeNormal();
		Reach.ElbowPole = FVector::VectorPlaneProject(Target - Shift, Axis).GetSafeNormal(1.e-6, Reach.ElbowPole);
		// Changing the collar changes the bend circle. Recheck elevation
		// in that final circle before the hand's residual wrist correction.
		const double Span = (Hand - Shift).Size();
		if (Span > 1.e-5)
		{
			const double Centre = (Span * Span + Arm.Upper * Arm.Upper - Arm.Lower * Arm.Lower) / (2. * Span);
			const double Radius = FMath::Sqrt(FMath::Max(0., Arm.Upper * Arm.Upper - Centre * Centre));
			Reach.ElbowPole = LimitElevation(Arm, Axis, Reach.ElbowPole, Centre, Radius);
		}
		return Shift;
	}

	static FVector SeatHandle(const FArm& Arm, FReach& Reach, const FTransform& GripInHand, double StepIn)
	{
		// Clamping the elbow and wrist can move the rubber even if
		// the hand reaches its mark. Resolve that residual at the
		// racket, keeping the arm lengths and wrist cone fixed.
		const FVector Offset = GripInHand.TransformPositionNoScale(FVector(0., 0., 100. * Court::GripToBlade));
		const FVector Face = GripInHand.GetUnitAxis(EAxis::X);
		const FQuat Original = Reach.Hand.GetRotation();
		const FVector Centre = Reach.Hand.TransformPositionNoScale(Offset);
		const FVector Normal = Original.RotateVector(Face);
		FReach Trial = Reach;
		FVector BestShift = FVector::ZeroVector;
		double Best = TNumericLimits<double>::Max();
		constexpr int32 Attempts = 5;
		for (int32 I = 0; I <= Attempts; ++I)
		{
			FArm Pose = Arm;
			const FVector Slide = ShoulderGlide(Pose, Trial, StepIn);
			Pose.Shoulder += Slide;
			LimitArm(Pose, Trial.Hand, Trial.ElbowPole);
			const FQuat Current = Trial.Hand.GetRotation();
			const FVector Lever = Current.RotateVector(Offset);
			const FVector Gap = Centre - Trial.Hand.GetLocation() - Lever;
			const double Cost = Gap.SizeSquared() + FVector::DistSquared(Normal, Current.RotateVector(Face));
			if (Cost < Best)
			{
				Best = Cost;
				BestShift = Slide;
				Reach = Trial;
			}
			if (I == Attempts || Best < .1 || Arm.ContactWeight <= 0.) break;
			// Turn the handle partway into the remaining error and
			// re-seat the grip about the intended centre. Retest the
			// joints before accepting a pose. This is presentation only.
			const FVector Arc = (Lever ^ Gap) / FMath::Max(1., Lever.SizeSquared());
			const FQuat Turn = FQuat::MakeFromRotationVector(Arc.GetClampedToMaxSize(.32) * .83);
			const FQuat Aim = (Turn * Current).GetNormalized();
			const double Angle = FMath::Max(.001, Original.AngularDistance(Aim));
			const FQuat Next = FQuat::Slerp(Original, Aim, Arm.ContactWeight * FMath::Min(1., .72 / Angle));
			Trial.Hand.SetRotation(Next);
			Trial.Hand.SetLocation(Centre - Next.RotateVector(Offset));
			// Recompute the bend circle for this grip. Reusing the old
			// elbow pole can put the wrist through the opposite shoulder.
			Trial = FitHandle(Arm, Trial.Hand, GripInHand, false);
		}
		return BestShift;
	}

	FVector SupportRacket(const FArm& Arm, FReach& Reach, const FTransform& GripInHand, double StepIn, const FQuat& Previous)
	{
		const FTransform Grip = GripInHand * Reach.Hand;
		FVector Best = SeatHandle(Arm, Reach, GripInHand, StepIn);
		if (Arm.FreeTurn >= 2. || Arm.LastShaft.IsNearlyZero()) return Best;
		// Two valid wrist poses can put the handle on opposite sides of
		// the ball, especially at full reach. Compare their actual motion
		// after the shoulder and wrist constraints have been applied.
		const double Arc = (30. / 16.) * FMath::Acos(1. - Arm.FreeTurn);
		const FQuat Proposed = (GripInHand * Reach.Hand).GetRotation();
		const double Turn = Previous.AngularDistance(Proposed);
		const auto ElbowChange = [&](const FReach& Pose, const FVector& Glide)
		{
			const FVector Line = Pose.Hand.GetLocation() - Arm.Shoulder - Glide;
			const double D = FMath::Max(1., Line.Size());
			const double Along = (D * D + Arm.Upper * Arm.Upper - Arm.Lower * Arm.Lower) / (2. * D);
			const double Radius = FMath::Sqrt(FMath::Max(0., Arm.Upper * Arm.Upper - Along * Along));
			const FVector Upper = (Line * (Along / D) + Radius * Pose.ElbowPole) / Arm.Upper;
			return FMath::Max(0., 1. - (Upper | Arm.LastUpper) - Arm.FreeTurn);
		};
		const double InitialLift = ElbowChange(Reach, Best);
		if (Turn <= Arc && InitialLift < .052) return Best;

		const FVector Tip(0., 0., 100. * Court::GripToBlade);
		const FVector Centre = Grip.TransformPositionNoScale(Tip);
		const FVector Lever = GripInHand.TransformPositionNoScale(Tip);
		const auto Cost = [&](const FReach& Pose, const FVector& Glide)
		{
			const FTransform View = GripInHand * Pose.Hand;
			const double Face = FVector::DistSquared(Grip.GetUnitAxis(EAxis::X), View.GetUnitAxis(EAxis::X));
			const double Gap = FVector::DistSquared(Centre, View.TransformPositionNoScale(Tip));
			const double Twist = FMath::Max(0., Previous.AngularDistance(View.GetRotation()) - Arc);
			const double Lift = ElbowChange(Pose, Glide);
			const double Raise = Arm.TableTop ? TableLift(Pose.Hand.GetLocation(), *Arm.TableTop, 4.) : 0.;
			// Small changes in the wrist can still follow the phone. A
			// larger turn would require a sudden change of elbow solution.
			// Price it at the length of the arm, with the rubber centred
			// on the ball even when contact came forward by several frames.
			const double Snap = FMath::Max(0., Twist - .22);
			return FMath::Lerp(.09, 1., Arm.ContactWeight) * (225. * Face + 16. * Gap) + 1.4 * Raise * Raise
				+ 50. * Twist * Twist + FMath::Square(Arm.Upper * Lift) + FMath::Square((Arm.Upper + Arm.Lower) * Snap) * FMath::Min(1., 2. * Snap);
		};
		// Move around the intended rubber centre. The bounds apply to
		// the rig alone, never to the phone, the collision or the flight.
		double Score = Cost(Reach, Best);
		const auto Try = [&](const FQuat& Target)
		{
			const FQuat Q = (Target * GripInHand.GetRotation().Inverse()).GetNormalized();
			FVector At = Centre;
			if (Arm.ImpactCentre)
			{
				// On a glancing hit, turning about the blade centre can
				// pull the edge away from the ball. Keep any separation
				// already travelled since the sweep and absorb only the
				// additional offset caused by changing the grip angle.
				const FVector ToBall = *Arm.ImpactCentre - Centre;
				const double Gap = FMath::Max(100. * Court::ContactOffset, FMath::Abs(ToBall | Grip.GetUnitAxis(EAxis::X)));
				const FVector Normal = Target.GetAxisX();
				const double Along = ToBall | Normal;
				const double Slide = Along - FMath::Clamp(Along, -Gap, Gap);
				At += Normal * FMath::Clamp(Slide, -1.5, 1.5);
			}
			const FTransform Wrist(Q, At - Q.RotateVector(Lever));
			FReach Trial = FitHandle(Arm, Wrist, GripInHand, false);
			const FVector Shift = SeatHandle(Arm, Trial, GripInHand, StepIn);
			const double Error = Cost(Trial, Shift);
			if (Error < Score)
			{
				Reach = Trial;
				Best = Shift;
				Score = Error;
			}
		};
		// A folded arm can switch elbow planes even while the centre
		// stays still. Roll about the current face before changing it.
		if (InitialLift > .052)
		{
			const FVector Normal = Proposed.GetAxisX();
			const double Roll = FMath::Min(.48, Arc);
			Try(FQuat(Normal, Roll) * Proposed);
			Try(FQuat(Normal, -Roll) * Proposed);
			Try(FQuat(Normal, .46 * Roll) * Proposed);
			Try(FQuat(Normal, -.46 * Roll) * Proposed);
		}
		if (Turn <= Arc) return Best;
		const double Ratio = Arc / Turn;
		Try(FQuat::Slerp(Previous, Proposed, Ratio));
		if (Turn > Arc + .22) Try(FQuat::Slerp(Previous, Proposed, (Arc + .22) / Turn));
		const FQuat Aim = Grip.GetRotation();
		Try(FQuat::Slerp(Previous, Aim, FMath::Min(1., Arc / FMath::Max(.001, Previous.AngularDistance(Aim)))));
		Try(FQuat::Slerp(Previous, Proposed, .5 + .5 * Ratio));
		Try(FQuat::Slerp(Previous, Proposed, .4 * Ratio));
		return Best;
	}

	void FArmEase::Settle(const FArm& Arm, const FTransform& Asked, const FTransform& GripInHand, FReach& Reach, FVector& Slide, double Delta)
	{
		const FVector Tip(0., 0., 100. * Court::GripToBlade);
		const FTransform Want = GripInHand * Asked, Got = GripInHand * Reach.Hand;
		const FVector Centre = Want.TransformPositionNoScale(Tip);

		// Take the fit apart: how far it moved the rubber, tilted its face, and rolled the handle around that face.
		const FQuat Face = FQuat::FindBetweenNormals(Want.GetUnitAxis(EAxis::X), Got.GetUnitAxis(EAxis::X));
		const FVector GapGoal = Got.TransformPositionNoScale(Tip) - Centre;
		const FVector TiltGoal = Face.ToRotationVector();
		const FQuat Rolled = Got.GetRotation() * (Face * Want.GetRotation()).Inverse();
		double RollGoal = FMath::UnwindRadians(Rolled.GetTwistAngle(Got.GetUnitAxis(EAxis::X)));

		// A hit can be planned with only a few frames to go. Whatever easing is left has to be used up by then, or the joints
		// would still be on their way and pull the racket off the ball. The share grows as the time runs out.
		const double Hold = Arm.ToContact > 0. ? FMath::Min(1., 1.6 * Delta / (Arm.ToContact + Delta)) * (1. - FMath::SmoothStep(.10, .20, Arm.ToContact)) :
			1. - FMath::SmoothStep(.015, .09, -Arm.ToContact);
		const auto Arrive = [Hold](auto& Value, auto& Rate, const auto& Goal)
		{
			Value += (Goal - Value) * Hold;
			Rate *= 1. - Hold;
		};
		if (bLive)
		{
			RollGoal += UE_DOUBLE_TWO_PI * FMath::RoundToDouble((Roll - RollGoal) / UE_DOUBLE_TWO_PI);
			Glide(Gap, GapRate, GapGoal, .035, Delta);
			Glide(Tilt, TiltRate, TiltGoal, .035, Delta);
			Glide(Roll, RollRate, RollGoal, .06, Delta);
			Glide(Shift, ShiftRate, Slide, .06, Delta);
			Arrive(Gap, GapRate, GapGoal);
			Arrive(Tilt, TiltRate, TiltGoal);
			Arrive(Roll, RollRate, RollGoal);
			Arrive(Shift, ShiftRate, Slide);
		}
		else
		{
			Gap = GapGoal;
			Tilt = TiltGoal;
			Roll = RollGoal;
			Shift = Slide;
		}

		// Remember the fit itself for the next frame.
		{
			const FVector Line = Reach.Hand.GetLocation() - Arm.Shoulder - Slide;
			const double D = FMath::Max(1., Line.Size());
			const double Along = (D * D + Arm.Upper * Arm.Upper - Arm.Lower * Arm.Lower) / (2. * D);
			const FVector Elbow = Line * (Along / D) + Reach.ElbowPole * FMath::Sqrt(FMath::Max(0., Arm.Upper * Arm.Upper - Along * Along));
			FitUpper = Elbow.GetSafeNormal();
			FitWrist = Reach.Hand.InverseTransformVectorNoScale((Line - Elbow).GetSafeNormal());
			FitGrip = Got.GetRotation();
			const FVector Shaft = Want.InverseTransformVectorNoScale(Got.GetUnitAxis(EAxis::Z));
			FitRoll = FMath::Atan2(-Shaft.Y, Shaft.Z);
		}

		const FQuat Turned = FQuat::MakeFromRotationVector(Tilt) * Want.GetRotation();
		const FQuat Hand = ((FQuat(Turned.GetAxisX(), Roll) * Turned) * GripInHand.GetRotation().Inverse()).GetNormalized();
		Reach.Hand.SetRotation(Hand);
		Reach.Hand.SetLocation(Centre + Gap - Hand.RotateVector(GripInHand.TransformPositionNoScale(Tip)));
		Slide = Shift;

		// Carry the elbow around with the arm, and turn it toward the new choice from there.
		FArm Pose = Arm;
		Pose.Shoulder += Shift;
		const FVector Offset = Reach.Hand.GetLocation() - Pose.Shoulder;
		const FVector Axis = Offset.GetSafeNormal(1.e-6, FVector::DownVector);
		const FVector Goal = FVector::VectorPlaneProject(Reach.ElbowPole, Axis).GetSafeNormal(1.e-6, Reach.ElbowPole);
		const FVector Carried = bLive ? FVector::VectorPlaneProject(Pole, Axis).GetSafeNormal(1.e-3, Goal) : Goal;
		double Turn = FMath::Atan2((Carried ^ Goal) | Axis, Carried | Goal);
		// Half a turn away, either way round is as short. Finish the one already begun.
		if (FMath::Abs(Turn) > 2.6 && Turn * PoleRate < 0.) Turn -= FMath::Sign(Turn) * UE_DOUBLE_TWO_PI;
		double Moved = bLive ? 0. : Turn;
		if (bLive)
		{
			Glide(Moved, PoleRate, Turn, .065, Delta);
			Arrive(Moved, PoleRate, Turn);
		}
		Pole = FQuat(Axis, Moved).RotateVector(Carried);

		// The joints keep their limits. A phone can point where no wrist bends. In free play the hand gives way, since
		// swinging the elbow around to follow it is what people notice. At the ball the elbow gives way and the racket stays.
		const double D = FMath::Clamp(Offset.Size(), FArmLimits::Span(Arm.Upper, Arm.Lower, FArmLimits::MaxFlex),
			FArmLimits::Span(Arm.Upper, Arm.Lower, FArmLimits::MinFlex));
		const double Along = (D * D + Arm.Upper * Arm.Upper - Arm.Lower * Arm.Lower) / (2. * D);
		const double Height = FMath::Max(1.e-3, FMath::Sqrt(FMath::Max(0., Arm.Upper * Arm.Upper - Along * Along)));
		const FVector Neutral = Reach.Hand.TransformVectorNoScale(Arm.ForearmInHand);
		const double Bound = (Arm.Lower * FMath::Cos(FMath::DegreesToRadians(FArmLimits::MaxWrist)) - (D - Along) * (Axis | Neutral)) / Height;
		const FVector Bent = ConstrainPole(Axis, Pole, -Neutral, Bound);
		double Asks = FMath::Atan2((Pole ^ Bent) | Axis, Pole | Bent) * Arm.ContactWeight;
		// A ball at the chest can ask for a third of a turn at once. The elbow still has to travel there.
		if (FMath::Abs(Asks) > 2.6 && Asks * Yield < 0.) Asks -= FMath::Sign(Asks) * UE_DOUBLE_TWO_PI;
		if (bLive)
		{
			Glide(Yield, YieldRate, Asks, .02, Delta);
			Arrive(Yield, YieldRate, Asks);
		}
		else Yield = Asks;
		Reach.ElbowPole = LimitElevation(Arm, Axis, FQuat(Axis, Yield).RotateVector(Pole), Along, Height);
		LimitArm(Pose, Reach.Hand, Reach.ElbowPole);
		bLive = true;
	}
}
