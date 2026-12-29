#include "StrokePath.h"

namespace Rally
{
	namespace
	{
		double BladeDepth(double Tilt)
		{
			return Court::BladeRadius * FMath::Sqrt(FMath::Max(0., 1. - Tilt * Tilt)) +
				Court::BladeHalfThickness * FMath::Abs(Tilt) + .002;
		}

		double OverTable(const FVector& Centre)
		{
			const double Edge = FMath::Max(FMath::Abs(Centre.X) - Court::HalfLength, FMath::Abs(Centre.Y) - Court::HalfWidth);
			return 1. - FMath::SmoothStep(0., Court::BladeRadius, Edge);
		}

		/** Racket speed of a service action in the player's own axes, m/s. */
		FVector ServeVelocity(const FSwing& Swing, bool bPhone)
		{
			constexpr double Gain = 3.;
			if (!bPhone) return (Swing.Velocity * Gain).GetClampedToMaxSize(24.);
			// Amplify a compact movement. As the player supplies more of the
			// speed themselves, approach the actual measured tip velocity.
			const double Speed = Swing.Velocity.Size();
			const double Ratio = Speed / 4.95;
			const double Square = FMath::SmoothStep(.67, .96, FMath::Abs(Swing.Face.X)) *
				FMath::SmoothStep(.71, .966, Swing.Velocity.X / FMath::Max(.1, Speed));
			const double Punch = .55 + .42 * FMath::SmoothStep(.45, 2.7, Speed);
			const double Glance = .42 / (1. + FMath::Square(Speed / 5.8));
			const double Extra = FMath::Lerp(Glance, Punch / (1. + Ratio * Ratio * Ratio), Square);
			return (Swing.Velocity * (1. + (Gain - 1.) * Extra)).GetClampedToMaxSize(20.);
		}
	}

	FVector TableClearance(const FVector& Centre, const FVector& Normal, double Margin)
	{
		const double Table = OverTable(Centre);
		if (Table <= 0.) return FVector::ZeroVector;
		// Take a low ball farther down the face. Lifting straight up would
		// move a tilted rubber away from the very ball it should be hitting.
		const double Rise = FMath::Max(0., BladeDepth(Normal.Z) + Margin - Centre.Z) * Table;
		const FVector Tangent = FVector::UpVector - Normal * Normal.Z;
		return Tangent * (Rise / FMath::Max(.08, Tangent.Z));
	}

	void PlaceBlade(FStrokePath& Path, const FBallState& Incoming, const FVector& Normal, double Direction,
		double Timing, double Slope, double Speed)
	{
		const bool bServe = Path.Kind == EStroke::Serve;
		const double Side = Path.bForehand ? 1. : -1.;
		const double Lift = FMath::Clamp(0.24 + 0.36 * Slope, -0.05, 0.57);
		FVector Shaft(0.29 * Direction, Side * Direction, Lift);
		if (bServe)
		{
			// The rubber can open independently of the hand's sweep. Let
			// the tip stay outside the hand on a cut, and drop more deeply
			// below it on a side-on, faster serve. Roll about the face so
			// this never moves the contact or changes the launch normal.
			const FVector Level = (FVector::UpVector ^ Normal).GetSafeNormal();
			const double Roll = FMath::Lerp(-.48, .47, Path.ServeCut);
			Shaft = FQuat(Normal, Side * Roll).RotateVector(Side * Level);
		}
		Path.Contact.Rotation = FRotationMatrix::MakeFromXZ(Side * Normal, Shaft).ToQuat();
		Path.Contact.Centre = Incoming.Position - Court::ContactOffset * Normal;
		if (!bServe)
		{
			// A low flick has to meet the lower part of the rubber. Allow
			// room for the stroke to rise through impact. Clipping the
			// blade to the table throughout the brush erases that velocity.
			// Slide only in the plane of the face, within the real disc.
			FVector Offset = Path.Contact.Rotation.GetAxisZ() * (.043 * Timing);
			const FVector Centre = Path.Contact.Centre + Offset;
			const double Run = .0042 * FMath::Max(0., Path.Velocity.Z);
			Offset += TableClearance(Centre, Normal, Run);
			Path.Contact.Centre += Offset.GetClampedToMaxSize(Court::BladeRadius - .002);
		}
		const double Snap = FMath::Clamp(Speed * 0.63, 0.6, 8.);
		Path.RotationRate = FVector(0., Direction * 0.33 * Snap, -Side * Snap * .88);
		if (bServe) Path.RotationRate.Z = -Side * FMath::Lerp(13., 8., Path.ServeCut);
	}

	FStrokePath PlanServe(const FBallState& Incoming, const FSwing& Swing, double Direction, bool bPhone)
	{
		const FVector LocalVelocity = ServeVelocity(Swing, bPhone);
		FStrokePath Path;
		Path.bForehand = Swing.bForehand;
		Path.Kind = EStroke::Serve;
		const double Side = Path.bForehand ? 1. : -1.;
		const FVector Rubber = Swing.Face * (Swing.Face.X < 0. ? -1. : 1.);
		const double Facing = FMath::SmoothStep(0.10, 0.60, Rubber.X);
		const double Heading = FMath::Atan2(LocalVelocity.Y, FMath::Max(0.35, LocalVelocity.X));
		Path.Aim = Direction * FMath::Clamp(0.52 * Heading + 0.21 * Rubber.Y * Facing, -0.60, 0.60);
		const double Speed = LocalVelocity.Size();
		const double Slope = FMath::Atan2(LocalVelocity.Z, FMath::Max(0.35, LocalVelocity.Size2D()));
		// Read the action once, before fitting a closing sweep to the descending
		// toss. The closer the rubber is to horizontal, the less of a downward
		// hand motion can survive that fit. Both the visible face and the
		// two-bounce solver must use the original intent.
		Path.ServeBrushDown = FMath::Clamp(-.52 * LocalVelocity.Z, 0., 3.);
		const double Open = Side * Swing.Face.Z;
		// A downward motion with the rubber square can be a dead
		// serve. Only an open face gets full purchase under the ball.
		const double Purchase = bPhone ? FMath::SmoothStep(-.16, .55, Open) : 1.;
		Path.ServeCut = FMath::Max(FMath::SmoothStep(.4, .80, Open),
			Purchase * FMath::SmoothStep(.23, 1.49, Path.ServeBrushDown));
		const double Brush = FMath::Tanh(LocalVelocity.Y / 5.);
		const double Pitch = FMath::Lerp(.56, 1.47 - .14 * FMath::Abs(Brush), Path.ServeCut);
		const double Across = Side * FMath::Lerp(.55, .96, Path.ServeCut) - .22 * Brush;
		const FVector Normal = DirectionAt(-Direction * Across, Pitch, Direction);
		// A soft service action is dominated by tangential velocity and wrist rotation.
		// Only the component through the ball adds depth. A rapid
		// sweep under a toss can have very little forward pressure.
		// A straight push should still carry. Reduce its pressure only
		// as the blade starts sweeping across or under the toss.
		const double Tangent = FVector2D(LocalVelocity.Y, LocalVelocity.Z).Size() / FMath::Max(.1, Speed);
		const double SweepGain = .36 + .20 * FMath::SmoothStep(6., 11., LocalVelocity.X);
		const double Drive = FMath::Lerp(.65, SweepGain, FMath::SmoothStep(.06, .46, Tangent));
		const double Forward = LocalVelocity.X * (bPhone ? FMath::Lerp(Drive, .28, Path.ServeCut) : .65);
		// A square, forward serve travels down with the falling ball.
		// Only a fraction of that motion brushes past it. Ease in the
		// lateral brush as the stroke turns across the toss.
		const double Glance = FMath::Abs(LocalVelocity.Y) / FMath::Max(.1, LocalVelocity.Size2D());
		const double AcrossGain = bPhone ? FMath::Lerp(.38, .78, FMath::SmoothStep(.09, .45, Glance)) : .78;
		const double DownGain = LocalVelocity.Z < 0. ? FMath::Lerp(.24, .52, Purchase) : .52;
		Path.Velocity = FVector(Direction * FMath::Clamp(Forward, 2.5, 6.5),
			Direction * FMath::Clamp(LocalVelocity.Y * AcrossGain, -6., 6.), FMath::Clamp(LocalVelocity.Z * DownGain, -3., 2.));
		const double Press = FMath::Lerp(1.8, 1.12, Path.ServeCut);
		Path.Velocity += Normal * FMath::Max(0., Press - ((Path.Velocity - Incoming.Velocity) | Normal));
		// A forehand pendulum carries the elbow inwards even when the
		// player aims straight ahead. Sweep through the contact instead
		// of turning the blade onto the outgoing line for a single tick.
		Path.ServeInput = Path.Velocity;
		const double Sweep = -.54 * Side + .32 * Brush;
		const double SpeedAcross = 3.1 + .72 * Path.ServeInput.Size2D();
		Path.Velocity = DirectionAt(Direction * Sweep, 0., Direction) * SpeedAcross;
		Path.Velocity.Z = FMath::Clamp(.75 * Path.ServeInput.Z, -1.25, .30);
		Path.Velocity += Normal * FMath::Max(0., Press - ((Path.Velocity - Incoming.Velocity) | Normal));
		PlaceBlade(Path, Incoming, Normal, Direction, 0., Slope, Speed);

		// The action has settled which serve this is. Now hold the racket the way that really plays it. The same rubber
		// that returns every other ball would send this one off just so.
		const FBallState Ball = AssistServe(Incoming, Swing, Path, Direction);
		FVector Face, Racket;
		if (RacketFor(Incoming, Ball, Face, Racket))
		{
			Path.Velocity = Racket;
			// Turn the wrist only as far as the new face asks. The handle stays where the action put it.
			const FVector Shaft = Path.Contact.Rotation.GetAxisZ();
			Path.Contact.Rotation = FRotationMatrix::MakeFromXZ(Side * Face, Shaft).ToQuat();
			Path.Contact.Centre = Incoming.Position - Court::ContactOffset * Face;
		}
		return Path;
	}

	void FStrokePath::FitGrip(bool bUseForehand)
	{
		if (bUseForehand == bForehand) return;
		// Only the hand has to come from the other side of the disc.
		// Keep the original plane, centre, travel and angular velocity.
		const FVector Surface = Contact.Face(bForehand);
		const FVector Shaft = Contact.Rotation.GetAxisZ();
		// Reflect across the centreline *in* the plane. Mirroring the
		// world Y component can turn the handle into the face normal
		// on a strong sidespin stroke, losing the roll of the wrist.
		const FVector Across = FVector::VectorPlaneProject(FVector::YAxisVector, Surface)
			.GetSafeNormal(UE_SMALL_NUMBER, FVector::ZAxisVector);
		const FVector Mirror = Shaft - 2. * (Shaft | Across) * Across;
		Contact.Rotation = FRotationMatrix::MakeFromXZ(bUseForehand ? Surface : -Surface, Mirror).ToQuat();
		bForehand = bUseForehand;
	}

	FBladePose FStrokePath::Sample(double Time) const
	{
		// Keep translation linear at impact. The service wrist rolls through
		// the brush, while rally strokes hold their face across this interval.
		Time += ContactPhase;
		const double T = FMath::Abs(Time);
		const double Linear = FMath::Min(T, 0.008);
		const double Run = FMath::Min(0.048, 0.26 / FMath::Max(1., Velocity.Size()));
		const double Tail = FMath::Tanh((T - Linear) / Run) * Run;
		const double Direction = Time < 0. ? -1. : 1.;
		const double RotationTime = Kind == EStroke::Serve ? Linear + Tail : Tail;
		const FQuat Turn = FQuat::MakeFromRotationVector(RotationRate * (RotationTime * Direction));
		const FVector Arc = (FQuat::Slerp(FQuat::Identity, Turn, 0.5).RotateVector(Velocity) * Tail + Velocity * Linear) * Direction;
		FBladePose Pose{ Contact.Centre + Arc, (Turn * Contact.Rotation).GetNormalized() };
		Pose.Centre += TableClearance(Pose.Centre, Pose.Rotation.GetAxisX());
		return Pose;
	}
}
