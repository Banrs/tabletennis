#pragma once

#include "CoreMinimal.h"

namespace Rally
{
	/**
	 * The upper arm in its sleeve, for the shirt to give way to. The sleeve presses flat on the arm where it meets the body and
	 * the shirt beside it moves in, straight from the arm towards the spine. World centimetres.
	 */
	struct FSleeve
	{
		/** The shoulder, the way from there to the elbow, and the way from the arm to the spine, both in full length. All zero without a sleeve. */
		FVector Shoulder = FVector::ZeroVector, Along = FVector::ZeroVector, In = FVector::ZeroVector;

		static FSleeve Fit(const FVector& Shoulder, const FVector& Elbow, const FVector& Back, const FVector& Neck)
		{
			const FVector Along = Elbow - Shoulder, Arm = Shoulder + .6 * Along;
			const FVector Spine = FMath::ClosestPointOnSegment(Arm, Back, Neck);
			return { Shoulder, Along, FVector::VectorPlaneProject(Spine - Arm, Along.GetSafeNormal()) };
		}
	};

	/** The loose hem of a skirt or shorts, on one light spring. It trails a step, swings past the stop once and rests. */
	struct FClothEdge
	{
		/** How far the hem is from where the skin puts it. Never further than Limit, in centimetres. */
		FVector Update(const FVector& Anchor, double Delta, double Limit)
		{
			if (bLive && Delta <= 0.) return Offset;
			// A cut or a new stance is not a movement.
			if (!bLive || Delta > .1 || FVector::DistSquared(Anchor, Last) > FMath::Square(60.))
			{
				*this = FClothEdge();
				bLive = true;
				Last = Anchor;
				return Offset;
			}
			constexpr double Rate = 15., Damping = .5;
			const FVector Speed = (Anchor - Last) / Delta;
			Last = Anchor;
			const int32 Steps = FMath::CeilToInt32(Delta * 240.);
			const double Step = Delta / Steps;
			for (int32 I = 0; I < Steps; ++I)
			{
				Move -= (Rate * Rate * Place + 2. * Damping * Rate * (Move - Speed)) * Step;
				Place += (Move - Speed) * Step;
			}
			Offset = Place * (Limit / FMath::Sqrt(Limit * Limit + Place.SizeSquared()));
			return Offset;
		}

	private:
		bool bLive = false;
		FVector Last = FVector::ZeroVector, Place = FVector::ZeroVector, Move = FVector::ZeroVector, Offset = FVector::ZeroVector;
	};
}
