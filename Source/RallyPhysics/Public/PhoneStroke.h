#pragma once

#include "StrokePath.h"
#include "ShotAssist.h"

namespace Rally
{
	/**
	 * How a swing becomes a table tennis shot, for phones, the keyboard and the computer alike. Three steps, each with one job:
	 *
	 * 1. The hand sets the racket. Speed goes through one curve that never flattens on a real arm. Direction is kept.
	 * 2. The rubber sets the ball. A coach's racket face would send this swing over the net. The
	 *    player's own face pulls it away from that, so tilt changes the height and the spin.
	 * 3. The assist forgives a small miss. It dips a fast ball before it slows one down.
	 *
	 * No step looks at the name of the stroke.
	 */
	namespace Phone
	{
		/** Racket speed at the ball for a measured speed, both in m/s. */
		RALLYPHYSICS_API double RacketSpeed(double Hand);
		/** The racket's velocity through the ball in the player's axes, m/s. */
		RALLYPHYSICS_API FVector Racket(const FSwing& Swing);

		/** Where the player is sending the ball, as metres to their right at the far end. */
		RALLYPHYSICS_API double AimAcross(const FSwing& Swing, double From, double Timing);

		/** The swing direction that sends it there, in radians to the right. The reverse of AimAcross. */
		RALLYPHYSICS_API double YawFor(double Across, double From);

		/** How much there is to read in an incoming ball, 0 to 1. Pace and heavy spin ask more of the player's own face. */
		RALLYPHYSICS_API double Demand(const FBallState& Incoming);

		/** Plans the racket through the ball for one return. Incoming is the ball at contact. */
		RALLYPHYSICS_API FStrokePath Plan(const FBallState& Incoming, const FSwing& Swing, double Direction, double Timing);
	}
}
