#pragma once

#include "BallPhysics.h"

namespace Rally
{
	/**
	 * Always on, and the same for every player. The limits say how big an error counts as one unit.
	 * The errors are combined into one size before any help is worked out.
	 */
	struct FAssistTuning
	{
		double ElevationLimit = FMath::DegreesToRadians(30.);
		double HeadingLimit = FMath::DegreesToRadians(26.);
		/** Natural log of a speed ratio, for taking pace off. Slowing a ball down costs little of the help, so that
		 * most shots which had to be slowed still land. Much higher, and hitting everything as hard as possible
		 * wins nearly as often as playing well. */
		double SpeedLimit = 1.1;
		/** The same for adding pace to a soft touch. Raising the floor is cheap. */
		double FloorLimit = 2.6;
		/** Most topspin added to bring a fast ball down, rad/s, and as a share of the topspin the racket gave it. */
		double DipLimit = 340.;
		double DipShare = .15;
		/** Topspin beyond this no longer helps a ball down, rad/s. It only bends a low one into the net. */
		double UsefulSpin = 150. * UE_DOUBLE_TWO_PI;
		double NetMargin = 0.035;
		double EndMargin = 0.14;
		double SideMargin = 0.09;
		/** How much of the correction is already used in reaching the contact. */
		double ContactError = 0.;
	};

	/** Where a shot goes if nothing but the table's height stops it. */
	struct FShotProbe
	{
		bool bReachesNet = false;
		/** Height of the ball's lowest point above the tape. Keeps falling smoothly for a ball that drops short. */
		double NetClearance = 0.;
		/** Distance past the net, toward the target end, where it reaches table height. */
		double Depth = 0.;
		double Across = 0.;
	};

	/** The flattest arc a soft touch is lifted to, in radians. Steeper close to the net. Past it a soft ball is given pace, not height. */
	RALLYPHYSICS_API double SoftArc(const FBallState& Ball, double Direction);

	/** Elevations that clear the net and land on the table, in radians. Empty when Low is above High. */
	struct FShotWindow { double Low = 0., High = 0.; };

	/** The playable elevations for this ball at another speed, heading and amount of extra topspin. */
	RALLYPHYSICS_API FShotWindow FindWindow(const FBallState& Ball, double Direction, double Speed, double Heading,
		double Dip = 0., const FAssistTuning& Tuning = {});
	/** Direction is +1 for a shot toward +X and -1 for the other end. */
	RALLYPHYSICS_API FShotProbe ProbeShot(const FBallState& Launch, double Direction);
	/** Moves a struck ball toward the nearest good shot. A shot that is already good is unchanged. */
	RALLYPHYSICS_API FBallState AssistShot(const FBallState& Struck, double Direction, const FAssistTuning& Tuning = {});
}
