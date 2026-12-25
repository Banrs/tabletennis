#include "Match/BodySteer.h"

namespace Rally
{
	void FBodySteer::Read(const FBodyInput& Input, double Fair, double InDirection, bool bInComing, double Seconds)
	{
		Direction = InDirection;
		Weight = FMath::Clamp(Input.Weight, 0., 1.);
		if (Weight <= 0.)
		{
			*this = {};
			return;
		}
		Side = FMath::Clamp(Input.Side, -1., 1.);
		Back = FMath::Clamp(Input.Back, -1., 1.);
		Fairness = FMath::Clamp(Fair, 0., 1.);
		Step = Seconds;
		if (bInComing && !bComing)
		{
			Need = 0.;
			Early = 1.;
			Lean = FVector2D::ZeroVector;
		}
		bComing = bInComing;
		// Remember the resting place slowly, so a step begun just before the hit still counts as one.
		if (!bComing)
		{
			Rested += (Side - Rested) * (1. - FMath::Exp(-Seconds / .45));
			Quick = FMath::Max(0., Quick - 5. * Seconds);
		}
	}

	FVector2D FBodySteer::Guard(const FVector2D& Goal) const
	{
		return Goal + Direction * Weight * FVector2D(-(Back > 0. ? Room : Close) * Back, Span * Side);
	}

	double FBodySteer::ServeSpot(double Now, double Seconds) const
	{
		constexpr double Still = .06, Fastest = 3.;
		if (Weight <= 0. && Now == ServeUsual) return Now;
		const double Want = FMath::Lerp(ServeUsual, Side > 0. ? ServeRight : ServeLeft, Weight * FMath::Abs(Side));
		return Now + FMath::Clamp(FMath::Clamp(Now, Want - Still, Want + Still) - Now, -Fastest * Seconds, Fastest * Seconds);
	}

	FVector2D FBodySteer::Stance(const FVector2D& Goal, double Ball, const FVector2D& Feet, double Left, bool bSwinging)
	{
		if (Weight <= 0.) return Goal;
		// Players step to the ball. That can be the other way from the stance, which leaves room for the arm.
		const double ToStance = (Goal.Y - Feet.Y) * Direction, ToBall = (Ball - Feet.Y) * Direction;
		const double Way = FMath::Abs(ToBall) > .30 ? ToBall : ToStance;
		if (FMath::Abs(Way) > FMath::Abs(Need)) Need = Way;
		const double Stepped = (Side - Rested) * FMath::Sign(Need);
		// Counts from a few centimetres on, well above what a swing or a turn on the spot looks like.
		const double Right = FMath::SmoothStep(.06, .28, Stepped) * FMath::SmoothStep(.10, .30, FMath::Abs(Need));
		const double Want = Fairness * Weight * Right;
		Quick += FMath::Clamp(Want - Quick, -5. * Step, 12. * Step);
		// Lean the stance toward the place the player has chosen. The arm covers this much. Settle in time
		// for the hit, so a late step doesn't pull the ground from under the stroke.
		Early = FMath::SmoothStep(.12, .36, Left);
		const double Own = Direction * Span * Side;
		const double Wanted = FMath::Clamp(.35 * (Own - Goal.Y), -Slack, Slack);
		Lean.Y += FMath::Clamp(Wanted - Lean.Y, -.8 * Step, .8 * Step) * Early;
		// Once the swing is on its way the contact is fixed. A player who stands back meets it with a longer arm.
		const double Longer = bSwinging ? -Direction * .16 * FMath::Max(0., Back) : 0.;
		return Goal + Weight * FVector2D(Longer, Lean.Y);
	}
}
