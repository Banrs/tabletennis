#pragma once

#include "Math/Vector.h"
#include "Math/Vector2D.h"

namespace Rally
{
	enum class EStroke : uint8;
	struct FBallState;
	struct FIntercept;

	/** Follow the incoming spin through the bounce and find a playable return. */
	FIntercept ForecastReturn(const FBallState& Ball, double Dir, bool bServing, bool bBounced,
		double TimingWindow, double Step = 1. / 240.);

	/** Blade sweet spot relative to the feet, in player's axes. The server stands side-on. */
	FVector2D HandPlace(bool bForehand, EStroke Stroke);

	/** Which side of a player standing here the ball will come to. */
	bool OnForehand(const FIntercept& Plan, const FVector2D& Feet, double Dir);

	/** Neutral reach at a particular intercept, in the player's axes. */
	FVector2D ReturnPlace(bool bForehand, const FVector& At);

	/** Limit for the hips at the end or around the corner of the table.
	 * Depth is the predicted contact distance from the net, in metres. */
	double NearestStance(double Side, double Depth = 1.);
}
