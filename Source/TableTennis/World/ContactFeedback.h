#pragma once

#include "CoreMinimal.h"

namespace Rally
{
	/** Audio and haptics for one rubber contact. Both speeds are measured in
	 * m/s at the touching surfaces, before the game applies any shot assist. */
	struct FContactFeedback
	{
		float Load;
		float Brush;
		float Intensity;
		float Sharpness;

		static FContactFeedback From(double Closing, double Slip)
		{
			// Incoming topspin alone can make the slip speed as high as the
			// closing speed on an ordinary drive. Keep the blade audible there.
			const double Power = FMath::SmoothStep(2., 16., Closing);
			const double Ratio = Slip / FMath::Max(Closing, 2.5);
			const double Friction = FMath::SmoothStep(.66, 1.70, Ratio) * FMath::SmoothStep(1., 4., Slip);
			const double Force = FMath::Clamp(.16 + .85 * (1. - FMath::Exp(-.093 * Closing)) + .12 * Power, .16, 1.);
			const double Edge = FMath::Lerp(.53 + .45 * Power, .09 + .22 * Power, Friction);
			return { float(Power), float(Friction), float(Force * (1. - .13 * Friction)), float(Edge) };
		}
	};
}
