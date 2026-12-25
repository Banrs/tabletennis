#pragma once

#include "Court.h"

namespace Rally
{
	/** World pose of the centre of the rubber, in court metres. Local +X is red, +Z points up the handle. */
	struct FBladePose
	{
		FVector Centre = FVector::ZeroVector;
		FQuat Rotation = FQuat::Identity;

		FVector Grip() const { return Centre - Rotation.GetAxisZ() * Court::GripToBlade; }
		FVector Face(bool bForehand) const { return Rotation.GetAxisX() * (bForehand ? 1. : -1.); }
	};

	struct FBladeHit
	{
		double Fraction = 0.;
		FVector Point = FVector::ZeroVector;
		FVector Normal = FVector::ForwardVector;
		FVector Velocity = FVector::ZeroVector;
	};

	/** Signed clearance of the ball from a finite rubber disc, including its edge. */
	RALLYPHYSICS_API double BladeGap(const FBladePose& Blade, const FVector& BallCentre);

	/**
	 * Sweep a sphere against the translating and rotating blade over one simulation interval.
	 * Times are in ball seconds. Separating contacts do not count. Hit velocity includes wrist rotation.
	 */
	RALLYPHYSICS_API bool SweepBlade(const FBladePose& From, const FBladePose& To, const FVector& BallFrom,
		const FVector& BallTo, double Seconds, FBladeHit& Hit);
}
