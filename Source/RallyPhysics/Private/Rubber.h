#pragma once

#include "CoreMinimal.h"

namespace Rally::Rubber
{
	// Conti et al. (2026) Table IV, inverted rubber. These factors
	// multiply relative normal and tangential velocities to give the
	// respective changes in ball velocity. Both speeds are in m/s.
	inline double Bounce(double Closing)
	{
		return 1. + FMath::Max(.45, .878 - .020 * Closing);
	}

	inline double Grip(double Slip)
	{
		return (1. + FMath::Max(.4, .819 - .010 * Slip)) / 2.5;
	}

	constexpr double TwistRetention = .805;
}
