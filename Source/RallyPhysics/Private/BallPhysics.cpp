#include "BallPhysics.h"

#include "Modules/ModuleManager.h"
#include "Rubber.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, RallyPhysics);

namespace Rally
{
	using namespace Court;

	namespace
	{
		struct FSurface
		{
			EBallSurface Kind;
			double Restitution;
			double Slope;
			double Friction;
		};

		// Conti et al. (2026) §III-C normal response, Inaba et al. (2017)
		// plastic-ball sliding friction. Fabric, cord and floor are game values.
		constexpr FSurface Table{ EBallSurface::Table, 0.98, 0.02, 0.2526 };
		constexpr FSurface Fabric{ EBallSurface::Net, 0.18, 0., 0.32 };
		constexpr FSurface Cord{ EBallSurface::Net, 0.44, 0.01, 0.20 };
		constexpr FSurface Floor{ EBallSurface::Floor, 0.69, 0.01, 0.38 };
		constexpr double Slop = 1.e-7;

		struct FImpact
		{
			const FSurface* Surface = nullptr;
			FVector Normal = FVector::UpVector;
			double Fraction = 1.;
			double Depth = 0.;
		};

		/** Earliest approach to the actual rounded edge of a box expanded by a ball, not its bounding box. */
		void SweepBox(const FVector& Start, const FVector& Travel, const FVector& Centre, const FVector& Extent,
			const FSurface& Surface, FImpact& First)
		{
			const FVector Local = Start - Centre;
			if (FMath::Abs(Local.X) > Extent.X + BallRadius + FMath::Abs(Travel.X) + Slop ||
				FMath::Abs(Local.Y) > Extent.Y + BallRadius + FMath::Abs(Travel.Y) + Slop ||
				FMath::Abs(Local.Z) > Extent.Z + BallRadius + FMath::Abs(Travel.Z) + Slop) return;

			double T = 0.;
			for (int32 Iteration = 0; Iteration < 16; ++Iteration)
			{
				const FVector At = Local + T * Travel;
				const FVector Delta = At - At.BoundToBox(-Extent, Extent);
				double Distance = Delta.Size();
				FVector Normal;
				if (Distance > 1.e-10)
				{
					Normal = Delta / Distance;
				}
				else
				{
					// A depenetration path for a ball initialised inside a solid.
					const FVector Gaps = At.GetAbs() - Extent;
					int32 Axis = Gaps.X > Gaps.Y ? 0 : 1;
					if (Gaps.Z > Gaps[Axis]) Axis = 2;
					Distance = Gaps[Axis];
					Normal = FVector::ZeroVector;
					Normal[Axis] = At[Axis] < 0. ? -1. : 1.;
				}
				const double Into = -(Travel | Normal);
				if (Into <= 1.e-12) return;
				const double Gap = Distance - BallRadius;
				if (Gap <= Slop)
				{
					const bool bTape = Surface.Kind == EBallSurface::Net && Start.Z + T * Travel.Z >= NetHeight - 0.012;
					First = { bTape ? &Cord : &Surface, Normal, T, FMath::Max(0., -Gap) };
					return;
				}
				T += Gap / Into;
				if (T > First.Fraction) return;
			}
		}

		FImpact FirstImpact(const FVector& Start, const FVector& Travel)
		{
			FImpact First;
			const double Above = Start.Z - FloorZ - BallRadius;
			if (Travel.Z < 0. && Above + Travel.Z <= 0.)
			{
				First = { &Floor, FVector::UpVector, FMath::Max(0., -Above / Travel.Z), FMath::Max(-Above, 0.) };
			}
			SweepBox(Start, Travel, FVector(0., 0., -0.5 * TableThickness),
				FVector(HalfLength, HalfWidth, 0.5 * TableThickness), Table, First);
			SweepBox(Start, Travel, FVector(0., 0., 0.5 * NetHeight),
				FVector(NetHalfThickness, NetHalfWidth, 0.5 * NetHeight), Fabric, First);
			return First;
		}

		/** The ball is a thin shell, so I = 2 m r² / 3. */
		void Impulse(FBallState& Ball, const FVector& Arm, const FVector& Tangential, const FVector& NormalChange)
		{
			Ball.Velocity += NormalChange + Tangential;
			Ball.Spin += (Arm ^ Tangential) * (1.5 / FMath::Square(FlightRadius));
		}

		/** True for a ball that has stopped bouncing and rolls along the surface. */
		bool Bounce(FBallState& Ball, const FImpact& Hit, double Approach)
		{
			const FSurface& Surface = *Hit.Surface;
			const bool bRolling = Hit.Normal.Z > 0.99 && Approach < 0.065;
			const double Restitution = bRolling ? 0. : FMath::Clamp(Surface.Restitution - Surface.Slope * Approach, 0.1, 1.);
			const FVector Arm = -FlightRadius * Hit.Normal;
			const FVector Along = FVector::VectorPlaneProject(Ball.Velocity, Hit.Normal);
			const FVector Slip = Along + (Ball.Spin ^ Arm);
			const double NormalChange = (1. + Restitution) * Approach;
			double Friction = Surface.Friction;
			if (Surface.Kind == EBallSurface::Table && Hit.Normal.Z > .9999 && !bRolling)
			{
				// Signed contact speed along the shot, in km/h. A fast loop can
				// slide backwards even while its centre travels forwards. Keep
				// the fit bounded on extreme spins and fade it for vertical drops.
				const double Slide = 3.6 * (Slip | Along) / FMath::Sqrt(Along.SizeSquared() + .25);
				Friction += .0011 * FMath::Clamp(Slide, -40., 90.);
			}
			// For this shell 2/5 removes the slip exactly, without reversing it.
			const double Grip = FMath::Min(0.4, Friction * NormalChange / FMath::Max(Slip.Size(), 1.e-9));
			Impulse(Ball, Arm, -Grip * Slip, Hit.Normal * NormalChange);
			if (bRolling)
			{
				// Rolling resistance on the dead ball. Avoid an endless sequence of tiny bounce events.
				Ball.Velocity *= 0.996;
				Ball.Spin *= 0.996;
			}
			return bRolling;
		}
	}

	void Advance(FBallState& Ball, double Seconds, FBallContacts* Contacts)
	{
		double Elapsed = 0.;
		while (Seconds - Elapsed > 1.e-10)
		{
			const double Step = FMath::Min(Seconds - Elapsed, 1. / 480.);
			double Remaining = Step;
			// Re-sweep after impact. At the foot of the net both surfaces may act within one step.
			for (int32 Count = 0; Count < 6 && Remaining > 1.e-10; ++Count)
			{
				FBallState End = Ball;
				Fly(End, Remaining);
				const FVector Travel = End.Position - Ball.Position;
				const FImpact Hit = FirstImpact(Ball.Position, Travel);
				if (!Hit.Surface)
				{
					Ball = End;
					break;
				}
				const double Used = Remaining * Hit.Fraction;
				Ball.Position += Travel * Hit.Fraction + Hit.Normal * (Hit.Depth + 2. * Slop);
				Ball.Velocity = FMath::Lerp(Ball.Velocity, End.Velocity, Hit.Fraction);
				Ball.Spin = FMath::Lerp(Ball.Spin, End.Spin, Hit.Fraction);
				Remaining -= Used;
				const double Approach = FMath::Max(0., -(Ball.Velocity | Hit.Normal));
				const FVector IncomingVelocity = Ball.Velocity;
				const FVector IncomingSpin = Ball.Spin;
				const bool bRolling = Bounce(Ball, Hit, Approach);
				if (Contacts && Approach > 0.02)
				{
					Contacts->Add({ Hit.Surface->Kind, Ball.Position, Hit.Normal, Elapsed + Step - Remaining, Approach,
						IncomingVelocity, IncomingSpin, Ball.Velocity, Ball.Spin });
				}
				if (bRolling)
				{
					Ball.Position += FVector::VectorPlaneProject(Ball.Velocity, Hit.Normal) * Remaining;
					break;
				}
			}
			Elapsed += Step;
		}
	}

	bool StrikeWithRubber(FBallState& Ball, const FVector& FaceNormal, const FVector& BladeVelocity)
	{
		const FVector Normal = FaceNormal.GetSafeNormal();
		const FVector Relative = Ball.Velocity - BladeVelocity;
		const double Approach = -(Relative | Normal);
		if (Approach <= 0.) return false;
		const FVector Arm = -FlightRadius * Normal;
		const FVector Slip = FVector::VectorPlaneProject(Relative, Normal) + (Ball.Spin ^ Arm);
		const FVector Twist = Normal * (Ball.Spin | Normal);
		Impulse(Ball, Arm, -Slip * Rubber::Grip(Slip.Size()), Normal * (Rubber::Bounce(Approach) * Approach));
		Ball.Spin -= Twist * (1. - Rubber::TwistRetention);
		return true;
	}
}
