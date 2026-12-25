#include "World/RallyCamera.h"

#include "Match/Match.h"
#include "World/Glide.h"

namespace Rally
{
	namespace
	{
		// Metres relative to the middle of the surface. Everything before projection
		// lives in one player's court axes, including the predictive pan.
		FVector Local(const FVector& CourtPosition, double Sign)
		{
			return {CourtPosition.X * Sign, CourtPosition.Y * Sign, CourtPosition.Z};
		}

		struct FSightline
		{
			FVector Eye;
			FVector Look;
			double Fov;
			/** Seconds the eye and the target take to get most of the way. */
			double Dolly = 0., Pan = 0.;
		};

		/**
		 * The view during play. It sits high enough to see the whole table and drifts after its own player, who
		 * moves slowly. It never swings after the ball, so the ball's own movement is all there is to read.
		 */
		void FollowPlayer(FSightline& Goal, const FVector2D& Own, const FVector& Ball, const FVector& Velocity, bool bHalf)
		{
			const double Side = FMath::Clamp(Own.Y, -1.5, 1.5);
			// Half a screen is narrow, so stay closer to the player there.
			const double Share = bHalf ? .72 : .46;
			Goal.Eye.Y += Share * Side;
			Goal.Look.Y += .55 * Share * Side + .05 * FMath::Clamp(Ball.Y, -1., 1.);
			// Give ground with a player who defends from far back.
			const double Back = FMath::Clamp(-2.12 - Own.X, 0., 1.6);
			Goal.Eye.X -= .85 * Back;
			Goal.Eye.Z += .12 * Back;
			// A high ball needs room at the top. Go by the height it will reach, not each bounce.
			const double Ahead = FMath::Max(0., Velocity.Z / Court::Gravity);
			const double High = Ball.Z + Ahead * (Velocity.Z - .5 * Court::Gravity * Ahead);
			const double Lob = FMath::SmoothStep(.85, 2.4, High);
			Goal.Look.Z += .55 * Lob;
			Goal.Fov += 13. * Lob;
			Goal.Dolly = .62;
			// Look up in good time for one.
			Goal.Pan = FMath::Lerp(.55, .40, Lob);
		}

		FSightline Preview(double Clock)
		{
			// Leave the left side of the frame clear for the title and phone controls.
			const double Sweep = -.768 + .168 * FMath::Sin(Clock * .118);
			const double Distance = 7.14 + .16 * FMath::Cos(Clock * .095);
			const FVector Eye(-FMath::Cos(Sweep) * Distance, FMath::Sin(Sweep) * Distance, 1.12 + .19 * FMath::Sin(.095 * Clock));
			const FVector Look = FVector(0., 0., -.052) - FVector(FMath::Sin(Sweep), FMath::Cos(Sweep), 0.) * 1.08;
			return {Eye, Look, 47., 1.36, 1.19};
		}

		FSightline Winner(const FVector& Chest, double Facing, double Seconds)
		{
			// Start on the salute, then ease the winner across as the score
			// card arrives. Keep the lens mostly in front of the face.
			const double Reveal = FMath::SmoothStep(0.56, 2.43, Seconds);
			const double Angle = Facing + .36 - .31 * Reveal + .104 * FMath::Sin(Seconds * .34);
			const double Range = 2.88 - .32 * Reveal;
			const FVector Forward(FMath::Cos(Angle), FMath::Sin(Angle), 0.);
			const FVector Left(-Forward.Y, Forward.X, 0.);
			const FVector Eye = Chest + Forward * Range + FVector(0., 0., .226);
			const FVector Look = Chest + Left * (.033 + .346 * Reveal) + FVector(0., 0., .091);
			return {Eye, Look, 42. - 2.5 * Reveal, .78, .68};
		}
	}

	void FRallyCamera::Update(const FMatch& Match, double Delta, bool bWaiting)
	{
		Clock += Delta;
		const double Sign = FMatch::Direction(Player);
		const bool bWinner = !bWaiting && Match.Phase == EPhase::GameOver;
		bCut |= bWinner != bWinnerShot || bWaiting != bPreview;
		bWinnerShot = bWinner;
		bPreview = bWaiting;
		const FVector Ball = Local(Match.Ball.Position, Sign);
		const FVector2D At = Sign * Match.Bodies[Match.PointWinner].Position;
		const FVector Chest(At.X, At.Y, 0.46);
		const bool bOwnPoint = Match.PointWinner == Player;
		double Punch = 0.;
		FSightline Goal{HomeEye, HomeLook, HomeFieldOfView};
		const bool bHalf = Zoom < 1.;
		if (bHalf)
		{
			// Half a screen is tall enough to show the sea from higher up. Look down more, so the table fills it.
			Goal.Eye += FVector(-.60, 0., .15);
			Goal.Look -= FVector(.38, 0., .10);
			Goal.Fov *= .828;
		}
		if (bWaiting)
		{
			Goal = Preview(Clock);
		}
		else if (bWinner)
		{
			Goal = Winner(Chest, bOwnPoint ? 0. : UE_DOUBLE_PI, Match.PhaseTime);
		}
		else
		{
			FollowPlayer(Goal, Sign * Match.Bodies[Player].Position, Ball, Local(Match.Ball.Velocity, Sign), bHalf);
			// A hard hit squeezes the picture for a moment. It never turns, so the ball is as easy to read.
			const double Since = Match.Bodies[Match.Hitter].SinceStrike;
			if (Match.Phase == EPhase::Rally || Match.Phase == EPhase::PointOver)
				Punch = 1.5 * FMath::SmoothStep(14., 25., Match.LaunchSpeed) * FMath::SmoothStep(0., .05, Since) * (1. - FMath::SmoothStep(.07, .34, Since));
			if (Match.Phase == EPhase::PointOver && !Match.Practising())
			{
				// Lean toward whoever won the point, and be back before the next toss. From behind the winner, look up and out over the water instead.
				const double Share = .34 * (1. - FMath::SmoothStep(.55, 1.35, Match.PhaseTime));
				Goal.Eye = FMath::Lerp(Goal.Eye, FVector(-3.6, .5 * Chest.Y, 1.7), Share * (bOwnPoint ? .45 : 1.));
				Goal.Look = FMath::Lerp(Goal.Look, bOwnPoint ? FVector(2.6, .3 * Chest.Y, .55) : Chest, Share);
			}
		}

		bJumped = bCut;
		Goal.Fov *= Zoom;
		if (bCut)
		{
			bCut = false;
			Eye = Goal.Eye;
			Look = Goal.Look;
			FieldOfView = Goal.Fov;
			EyeSpeed = LookSpeed = FVector::ZeroVector;
			ViewSpeed = 0.;
			Squeeze = 0.;
		}
		else if (Delta > 0.)
		{
			Glide(Eye, EyeSpeed, Goal.Eye, Goal.Dolly, Delta);
			Glide(Look, LookSpeed, Goal.Look, Goal.Pan, Delta);
			// Glide the view without the squeeze, then put it back on top.
			FieldOfView += Squeeze;
			Glide(FieldOfView, ViewSpeed, Goal.Fov, FMath::Min(Goal.Pan, .53), Delta);
			Squeeze = Punch * Zoom;
			FieldOfView -= Squeeze;
		}
	}
}
