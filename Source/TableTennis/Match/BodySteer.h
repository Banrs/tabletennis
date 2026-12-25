#pragma once

#include "Math/Vector2D.h"

namespace Rally
{
	/** A player's own steps as the camera sees them, in their own axes. All zero without a camera. */
	struct FBodyInput
	{
		/** Share of a full step from their resting place, -1 to 1. Positive is to their own right. */
		double Side = 0.;
		/** Positive gives the ball room, like FPlayerInput::Depth. */
		double Back = 0.;
		/** 0 leaves the feet to the game. Rises and falls smoothly as the player is found and lost. */
		double Weight = 0.;
	};

	/**
	 * How a player's own steps move their character. The automatic footwork always runs underneath.
	 *
	 * - While the ball is going away, the character stands where the player stands. A small step in the
	 *   room covers a large one on the court.
	 * - While the ball comes, the feet still go to it. A step the right way lets them push off at once
	 *   and run a little faster. A missing or wrong one leaves the stance a hand's breadth off, which the arm covers.
	 * - Stepping back or in moves the contact with it, as W and S do on the keyboard.
	 * - Before their own serve, the player chooses where along the end line to stand. The tap fixes the place.
	 *
	 * It never touches the ball, the racket or the help with a shot. With no weight it changes nothing.
	 */
	class FBodySteer
	{
	public:
		/** Court metres for a full step while waiting, to a side, back and in. */
		static constexpr double Span = .60, Room = .34, Close = .16;
		/** The most a stance may be off because the player stands somewhere else, metres. */
		static constexpr double Slack = .11;
		/**
		 * Where a server holds the ball, metres to their own right of the middle. Someone who stands still serves from
		 * the usual corner. A full step to either side reaches the end of the range, with the ball always behind the table.
		 */
		static constexpr double ServeUsual = -.525, ServeLeft = -.68, ServeRight = .56;

		/** Once a step, before the feet move. Fair is the share of the quicker feet this player may have. */
		void Read(const FBodyInput& Input, double Fair, double InDirection, bool bInComing, double Seconds);
		/** Where to wait for the opponent's shot. */
		FVector2D Guard(const FVector2D& Goal) const;
		/** Where to stand for the coming ball. Ball is its side of the court, Left the real seconds until the hit. Court metres. */
		FVector2D Stance(const FVector2D& Goal, double Ball, const FVector2D& Feet, double Left, bool bSwinging);
		/**
		 * Added to the depth of the keyboard. The camera judges distance less well than sides, so small steps
		 * do nothing here, and stepping in counts for less because it costs time against a deep ball.
		 */
		double Depth() const
		{
			const double Far = FMath::SmoothStep(.15, .85, FMath::Abs(Back));
			return Weight * (Back > 0. ? Far : -.6 * Far);
		}
		/** Moves the place of a serve toward where the player stands. Small movements leave it alone, so the feet can settle. */
		double ServeSpot(double Now, double Seconds) const;
		/** Share of the push off that is done. A step the right way does not wait for the split step. */
		double PushOff(double Share) const { return Share + (1. - Share) * Quick; }
		/** Speed and acceleration of the feet. Back to normal before the hit, so they arrive and stand. */
		double Pace() const { return 1. + .28 * Quick * Early; }
		/** How well the last step matched the ball, 0 to 1. */
		double Agreement() const { return Quick; }

	private:
		double Side = 0., Back = 0., Weight = 0., Fairness = 0., Direction = 1.;
		/** Where the player stood before the ball was hit, and how far the feet had to go when it was. */
		double Rested = 0., Need = 0., Step = 0.;
		/** The stance as it leans toward the player's own place. Still during the swing. */
		FVector2D Lean = FVector2D::ZeroVector;
		double Quick = 0.;
		/** 1 while there is time to move, 0 from the moment the feet should be still. */
		double Early = 1.;
		bool bComing = false;
	};
}
