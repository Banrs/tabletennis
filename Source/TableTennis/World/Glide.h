#pragma once

#include "CoreMinimal.h"

namespace Rally
{
	/** Follows a goal like something with weight: it starts gently, never overshoots and takes about `Time` seconds to get most of the way. */
	template <typename T>
	void Glide(T& Value, T& Speed, const T& Goal, double Time, double Delta)
	{
		const double Rate = 2. / Time, X = Rate * Delta, Fade = 1. / (1. + X + 0.48 * X * X + 0.235 * X * X * X);
		const T Gap = Value - Goal, Step = (Speed + Gap * Rate) * Delta;
		Speed = (Speed - Step * Rate) * Fade;
		Value = Goal + (Gap + Step) * Fade;
	}
}
