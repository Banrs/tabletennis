#include "PaddleContact.h"

namespace Rally
{
	using namespace Court;

	namespace
	{
		/** Distances to the slab and cylinder give the exact distance to their rounded Minkowski sum. */
		double DiscDistance(const FVector& Local, FVector* OutNormal = nullptr)
		{
			const double Radial = FMath::Sqrt(Local.Y * Local.Y + Local.Z * Local.Z);
			const double Side = Radial - BladeRadius;
			const double Face = FMath::Abs(Local.X) - BladeHalfThickness;
			const double Outside = FMath::Sqrt(FMath::Square(FMath::Max(Side, 0.)) + FMath::Square(FMath::Max(Face, 0.)));
			if (OutNormal)
			{
				const FVector Axial(Local.X < 0. ? -1. : 1., 0., 0.);
				const FVector Rim = Radial > UE_DOUBLE_SMALL_NUMBER ? FVector(0., Local.Y / Radial, Local.Z / Radial) : FVector::YAxisVector;
				*OutNormal = Face > 0. && Side > 0. ? (Face * Axial + Side * Rim) / Outside : (Face >= Side ? Axial : Rim);
			}
			return Outside + FMath::Min(0., FMath::Max(Face, Side)) - BallRadius;
		}
	}

	double BladeGap(const FBladePose& Blade, const FVector& BallCentre)
	{
		return DiscDistance(Blade.Rotation.UnrotateVector(BallCentre - Blade.Centre));
	}

	bool SweepBlade(const FBladePose& From, const FBladePose& To, const FVector& BallFrom,
		const FVector& BallTo, double Seconds, FBladeHit& Hit)
	{
		if (Seconds <= 0.) return false;
		const FVector Travel = To.Centre - From.Centre;
		const FVector Relative = BallTo - BallFrom - Travel;
		FQuat Delta = To.Rotation * From.Rotation.Inverse();
		if (Delta.W < 0.) Delta = Delta * -1.;
		const FVector RotationVector = Delta.ToRotationVector();
		const double Angle = RotationVector.Size();
		const double AngularBound = Angle * (BladeRadius + BladeHalfThickness);
		const FVector Start = BallFrom - From.Centre;
		// Conservative advancement. A support plane bounds translation. Rotation can move
		// any point in the disc by at most arc length, including a fast edge-on brush.
		double T = 0.;
		for (int32 Iteration = 0; Iteration < 32; ++Iteration)
		{
			const FQuat Q = Angle > 1.e-8 ? FQuat::Slerp(From.Rotation, To.Rotation, T) : From.Rotation;
			const FVector Offset = Start + Relative * T;
			FVector LocalNormal;
			const double Gap = DiscDistance(Q.UnrotateVector(Offset), &LocalNormal);
			const FVector Normal = Q.RotateVector(LocalNormal);
			if (Gap <= 1.e-7)
			{
				// A late, newly planned swing can begin with the ball already
				// inside the bat. There was no entry on this sweep. Only allow
				// numerical roundoff at a shared endpoint of adjacent ticks.
				if (T == 0. && Gap < -1.e-6) return false;
				const FVector Arm = Offset - Normal * (BallRadius + Gap);
				const FVector Turn = RotationVector ^ Arm;
				if (((Relative - Turn) | Normal) >= -1.e-9) return false;
				Hit = { T, From.Centre + Travel * T + Arm, Normal, (Travel + Turn) / Seconds };
				return true;
			}
			const double Closing = AngularBound - (Relative | Normal);
			if (Closing <= 0. || Gap > Closing * (1. - T) + 1.e-7) return false;
			T = FMath::Min(1., T + Gap / Closing);
		}
		return false;
	}
}
