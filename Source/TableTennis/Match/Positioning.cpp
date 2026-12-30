#include "Match/Positioning.h"

#include "Match/Match.h"

namespace Rally
{
	using namespace Court;

	double NearestStance(double Side, double Depth)
	{
		// On a short return the lead foot can step under the end of
		// the table. Keep the hips behind it until both feet clear the
		// long edge. Use the same limit when timing the blade.
		const double End = FMath::Lerp(.07, .25, FMath::SmoothStep(.51, .97, Depth));
		const double Corner = FMath::SmoothStep(HalfWidth + .44, HalfWidth + .69, FMath::Abs(Side));
		return HalfLength + FMath::Lerp(End, -.57, Corner);
	}

	FVector2D HandPlace(bool bForehand, EStroke Stroke)
	{
		switch (Stroke)
		{
		case EStroke::Serve:
			// Stand outside the backhand corner, close enough to brush
			// beside the body without reaching across the end line.
			return { 0.39, 0.505 };
		case EStroke::Push:
		case EStroke::Flick:
			return bForehand ? FVector2D(0.67, 0.44) : FVector2D(0.66, -0.095);
		case EStroke::Chop:
		case EStroke::Lob:
			return bForehand ? FVector2D(.46, .59) : FVector2D(.49, -.18);
		case EStroke::Smash:
			return bForehand ? FVector2D(.565, .48) : FVector2D(.56, -.155);
		case EStroke::Block:
			return bForehand ? FVector2D(0.46, 0.49) : FVector2D(0.435, -0.12);
		default:
			break;
		}
		return bForehand ? FVector2D(0.485, 0.53) : FVector2D(0.435, -0.13);
	}

	bool OnForehand(const FIntercept& Plan, const FVector2D& Feet, double Dir)
	{
		return Plan.bFromSide ? Plan.Position.Y * Dir < 0. : (Plan.Position.Y - Feet.Y) * Dir > .21;
	}

	FVector2D ReturnPlace(bool bForehand, const FVector& At)
	{
		// Move the reach with the ball, so a change of animation label
		// cannot shift the centre of a stretched return by a hand span.
		const double Short = 1. - FMath::SmoothStep(HalfLength - .28, HalfLength + .17, FMath::Abs(At.X));
		const double High = FMath::SmoothStep(.24, .53, At.Z);
		const FVector2D Level = FMath::Lerp(HandPlace(bForehand, EStroke::Drive),
			HandPlace(bForehand, EStroke::Smash), High);
		FVector2D Touch = HandPlace(bForehand, EStroke::Push);
		// At full extension the elbow comes in line with the shoulder.
		// Bring the feet with it, especially on a wide forehand flick.
		const double Step = 1. - FMath::SmoothStep(.50, .95, FMath::Abs(At.X));
		Touch.Y = FMath::Lerp(Touch.Y, bForehand ? .265 : -.035, Step);
		return FMath::Lerp(Level, Touch, Short * (1. - High));
	}

	FIntercept ForecastReturn(const FBallState& Ball, double Dir, bool bServing, bool bBounced, double TimingWindow, double Step)
	{
		FIntercept Plan;
		// Table friction can remove much of a cut. Remember what the
		// hitter sent as well as the surface speed at the actual return.
		Plan.bUnderspin = TopSpin(Ball.Velocity, Ball.Spin) < -55.;
		FBallState Probe = Ball;
		double Best = TNumericLimits<double>::Max();
		double First = -1.;
		double Last = 0.;
		double Height = .245;
		constexpr double Low = .029;
		for (double Time = Step; Time < 3.; Time += Step)
		{
			FBallContacts Contacts;
			Advance(Probe, Step, &Contacts);
			bool bDead = false;
			for (const FBallContact& Hit : Contacts)
			{
				if (Hit.Surface == EBallSurface::Floor) bDead = true;
				if (Hit.Surface != EBallSurface::Table || Hit.Normal.Z < 0.3) continue;
				bDead |= bBounced || (!bServing && Hit.Position.X * Dir >= 0.);
				bBounced |= Hit.Position.X * Dir < 0.;
			}
			if (bDead) break;
			if (!bBounced) continue;
			if (First < 0.)
			{
				First = Time;
				// Read the bounce once. Let a lob come up to the hitting
				// shoulder instead of taking every rebound at belt height.
				const double Rise = FMath::Square(FMath::Max(0., Probe.Velocity.Z)) / (2. * Gravity);
				Height += .445 * FMath::SmoothStep(.26, .78, Rise);
			}
			const double Behind = -Probe.Position.X * Dir - HalfLength;
			// Prefer the rising ball around the end line. Reject contacts behind the body and
			// discount very low balls for which the rubber would have to pass through the table.
			// Behind the end line the distance available to lift the ball
			// back over the edge grows gradually. Use the same reach on
			// either side of the line until the rubber has cleared it.
			const double RiseRoom = FMath::Max(0., Behind - ContactOffset);
			const double Lowest = FMath::Max(-.090, Low - .66 * RiseRoom);
			if (Probe.Position.Z < Lowest && Probe.Velocity.Z < 0.) break;
			// A player who has backed off the table can still cut or
			// counter on the descent. Stay available through the playable
			// back court. The sweep checks the player's actual reach.
			if (Behind > 2.10) break;
			Plan.bLeavesTable |= Behind > .015;
			const double Short = FMath::Max(0., -Behind - 0.12);
			// A turning lob can stall near the net and kick out over a
			// sideline. Only step around for a ball beyond a normal reach.
			// Leave time to get both feet past the corner before moving in.
			const double Depth = HalfLength + Behind;
			const double Side = FMath::Abs(Probe.Position.Y);
			const bool bFromSide = Depth < .84 && Depth > .16 && Side > HalfWidth + .055 && Time > .56;
			const double Stretch = bFromSide ? FMath::Max(0., 1.02 - Side) : FMath::Max(0., .84 - Depth);
			// Waiting for a short serve to get closer can put the cue
			// right on the second bounce. Estimate the room left for a
			// brush under the ball. Fade this preference as it runs long.
			// Only the ready pose and cue use it. The actual flight still
			// sets both ends of the contact interval below.
			const double Drop = FMath::Square(Probe.Velocity.Z) + 2. * Gravity * (Probe.Position.Z - Low);
			const double Remaining = FMath::Max(0., Probe.Velocity.Z + FMath::Sqrt(FMath::Max(0., Drop))) / Gravity;
			const double OnTable = 1. - FMath::SmoothStep(0., .14, Behind - Probe.Velocity.X * Dir * Remaining);
			const double Late = OnTable * FMath::Square(8. * FMath::Max(0., .130 - Remaining));
			const double Cost = 1.35 * FMath::Abs(Probe.Position.Z - Height) + 0.48 * FMath::Abs(Behind - 0.145)
				+ 0.9 * Short + 3.2 * Stretch + Late + 0.035 * FMath::Abs(Probe.Velocity.Z)
				+ 0.30 * (1. - FMath::SmoothStep(0., .40 * TimingWindow, Time - First));
			Last = Time;
			if (Cost < Best)
			{
				Best = Cost;
				Plan.Position = Probe.Position;
				Plan.Velocity = Probe.Velocity;
				Plan.Spin = Probe.Spin;
				Plan.Time = Time;
				Plan.bFromSide = bFromSide;
				Plan.bValid = true;
			}
		}
		if (Plan.bValid)
		{
			// Time guides the guard and the cue. The first legal rebound and
			// the last reachable height bound contact, even when the apex is
			// much earlier than the preferred position near the end line.
			Plan.Opens = First + .012;
			Plan.Closes = Last;
			Plan.bValid = Plan.Closes > Plan.Opens;
		}
		return Plan;
	}

	void FMatch::PlanReturn()
	{
		const int32 Receiver = 1 - Hitter;
		const double Dir = Direction(Receiver);
		FPlayerBody& Body = Bodies[Receiver];
		Body.DrawTime = Body.SetBack = 0.;
		// The predictor and the live ball must agree even on a grazing
		// bounce. A different step can put the return on the wrong side
		// of the edge, disabling every swing during a legal flight.
		Body.Plan = ForecastReturn(Ball, Dir, bServing, FarBounces > 0, Tuning.TimingWindow, BallSeconds(TickSeconds));
		// Keep the previous follow-through intact during the opponent's
		// reaction. The rival will choose its guard with its own stroke.
		if (!ComputerPlays(Receiver)) SetGuard(Receiver);
	}

	void FMatch::SetGuard(int32 Receiver)
	{
		const double Dir = Direction(Receiver);
		FPlayerBody& Body = Bodies[Receiver];
		const FIntercept& Plan = Body.Plan;
		if (!Plan.bValid) return;
		Body.bOpening = false;
		Body.Stroke = Plan.Position.Z > .43 ? EStroke::Smash :
			-Plan.Position.X * Dir < HalfLength - 0.15 ? EStroke::Push : EStroke::Drive;
		// A long cut needs a lower guard before the forward gesture is
		// detected. A push or a drive can still replace the preparation.
		if (Plan.bUnderspin && Plan.bLeavesTable && Body.Stroke == EStroke::Drive)
		{
			Body.bOpening = true;
			Body.Stroke = EStroke::Loop;
		}
		Body.bForehand = OnForehand(Plan, Body.Position, Dir);
	}

	bool FMatch::ChooseWing(int32 Player, const FVector& At, bool bPreferred, double Time, double Evidence) const
	{
		const FPlayerBody& Body = Bodies[Player];
		if (Body.Plan.bFromSide) return Body.Plan.Position.Y * Direction(Player) < 0.;
		const double Lead = FMath::Clamp(Time, 0., 0.45);
		const double Coast = FMath::Min(.11, .78 * Lead);
		const FVector2D ToBall = (FVector2D(At.X, At.Y) - Body.Position - Body.Velocity * Coast) * Direction(Player);
		const double Step = FMath::Min(1.52 * Lead, .5 * Tuning.RunAcceleration * Lead * Lead);
		const double Set = 1. - FMath::SmoothStep(.035, .150, Lead);
		// An automatic change of wing also moves the grip through
		// half a circle. If the sensor shows that the wrist has
		// already turned there is no extra travel to pay for.
		const double Turn = GripToBlade * FMath::Max(0., UE_DOUBLE_PI - 34. * Lead);
		const auto Cost = [&](bool bForehand)
		{
			const double Error = FVector2D::Distance(ToBall, ReturnPlace(bForehand, At));
			// A backhand can extend in front of the chest. A forehand
			// needs the elbow outside it. Allow for a step into position
			// and the time to turn the wrist over from the current guard.
			// In front of the waist the arm can turn across the body.
			// The rib cage constrains the same change on a late ball.
			const double Front = FMath::SmoothStep(.23, .65, ToBall.X);
			const double Elbow = bForehand ? .205 - .17 * Front - ToBall.Y : ToBall.Y - .35 - .13 * Front;
			const double Reach = FMath::Max(Error - Tuning.Reach, .82 * Elbow);
			const double Change = bForehand == Body.bForehand ? 0. :
				.06 * (1. - Evidence) + .118 * Set * (1. - .60 * Evidence) + (bPreferred == bForehand ? 0. : Turn);
			const double Opposite = bForehand == bPreferred ? 0. : .137 * Evidence;
			return FMath::Max(0., Reach - Step) + .065 * Error + Change + Opposite;
		};
		return Cost(true) < Cost(false);
	}

	FVector2D FMatch::ServeRecovery(int32 Player) const
	{
		// Back to the same ground from wherever the serve was hit.
		return Bodies[Player].Plant + FVector2D(-.065, .65 - (ServeSpot[Player] - FBodySteer::ServeUsual)) * Direction(Player);
	}

	void FMatch::MoveBody(int32 Player, const FPlayerInput& Input)
	{
		FPlayerBody& Body = Bodies[Player];
		const double Dir = Direction(Player);
		const bool bServingNow = PreparingServe(Player) || ((Phase == EPhase::Serve || Phase == EPhase::Toss) && Server == Player);
		const bool bWaiting = ReadingReturn(Player);
		FVector2D Goal(-Dir * (HalfLength + 0.62), -Dir * 0.09);
		const bool bRecoverServe = Phase == EPhase::Rally && Hitter == Player && Body.Stroke == EStroke::Serve;
		if (Phase == EPhase::Rally && Hitter == Player)
		{
			// Allow the weight transfer to finish, then guard the angle of the return.
			const FIntercept& Other = Bodies[1 - Player].Plan;
			if (Other.bValid)
			{
				Goal.Y += FMath::Clamp(0.26 * Other.Position.Y, -0.25, 0.25);
				Goal.X -= Dir * FMath::Clamp((Body.StrikeVelocity.Size() - 7.) * 0.022, -0.07, 0.10);
				// Recover deeper after leaving a high ball. The player
				// knows the height of their own lob before the opponent
				// attacks. It is too late to start backing up at impact.
				Goal.X -= Dir * .54 * FMath::SmoothStep(.31, .62, Other.Position.Z);
			}
			// A server pushes out of the backhand corner as soon as the
			// ball leaves. Stay on that side to cover the likely third ball.
			if (bRecoverServe) Goal = ServeRecovery(Player);
		}
		if (!bServingNow && Phase != EPhase::GameOver) Goal = Steer[Player].Guard(Goal);
		if (bServingNow || (Body.Plan.bValid && !bWaiting))
		{
			const bool bCommitted = Body.Meeting.bValid && !Body.Meeting.bFreeSwing;
			FVector At = bServingNow ? ServePoint(Player) : bCommitted ?
				FMath::Lerp(Body.Plan.Position, Body.Meeting.Position, Body.Meeting.Guidance) : Body.Plan.Position;
			if (!bServingNow && !bCommitted && Body.Plan.bValid && !ComputerPlays(Player))
			{
				const FIntercept& Read = Body.Plan;
				const double Until = Real(Read.Time);
				// Require hand translation as well as a sustained draw. Pure
				// rotation, follow-through and an isolated packet do not count.
				const bool bLoad = Input.Pose.bTracked && !Input.bSwinging && Body.SinceStrike > .30 &&
					Input.Pose.Draw > .25 && Input.Pose.Offset.X < -.032 && Until < .70;
				Body.DrawTime = FMath::Clamp(Body.DrawTime + TickSeconds * (bLoad ? 1. : -2.), 0., .11);
				const double Draw = FMath::SmoothStep(.044, .093, Body.DrawTime) * FMath::SmoothStep(.24, .74, Input.Pose.Draw);
				Body.SetBack = FMath::Max(Draw, Body.SetBack * FMath::Exp(-3.5 * TickSeconds));
				// Follow the ball into the back court when the player waits.
				// This offset is only for the feet. Arrange advances the live
				// ball to the actual swing time, including bounce and spin.
				const double Wait = 1. - FMath::SmoothStep(-.097, Input.Pose.bTracked ? .079 : .171, Until);
				const double Depth = FMath::Clamp(Input.Depth + Steer[Player].Depth(), -1., 1.);
				// A draw on a high ball loads the shoulder. Taking a full
				// retreat here leaves the rising ball beyond the player's arm.
				const double High = FMath::SmoothStep(.31, .54, Read.Position.Z);
				const double Fast = FMath::SmoothStep(3.6, 8.5, -Dir * Read.Velocity.X);
				const double Follow = Input.Pose.bTracked ?
					(.39 + .29 * Fast) * (1. - FMath::SmoothStep(-.11, .13 + .11 * Fast, Until)) : .44 * Wait;
				// The original intercept is only a cue. If the player
				// waits, keep travelling with the ball as it descends,
				// leaving room for the elbow on a late cut or block.
				const double Late = Input.Pose.bTracked ? FMath::SmoothStep(-.012, .172, -Until) : 0.;
				const double Ahead = -Dir * Read.Velocity.X * BallSeconds(FMath::Max(0., .163 - Until));
				const double Travelled = Follow * (1. - .56 * High);
				const double Track = FMath::Lerp(Travelled, FMath::Max(Travelled, Ahead), Late);
				// Approach a slow, high bounce from in front of the usual
				// hitting stance. Cover the rise first, then drift back with
				// the ball if the player waits for it to come down.
				const double StepIn = Input.Pose.bTracked ?
					.36 * High * (1. - .96 * Fast) * FMath::SmoothStep(.20, .55, Until) : 0.;
				const double Shift = Read.bLeavesTable ?
					FMath::Clamp(.28 * Body.SetBack * (1. - .8 * High) + Track + .39 * Depth - StepIn,
						FMath::Min(-.30, -StepIn), .76 + 1.17 * Late) :
					FMath::Min(0., .19 * Depth);
				const double Travel = FMath::Clamp(Shift / FMath::Max(.70, -Dir * Read.Velocity.X),
					Read.Opens - Read.Time, Read.Closes - Read.Time);
				At += Read.Velocity * Travel;
				if (Read.bUnderspin && Read.bLeavesTable && (Body.SetBack > .16 || Depth > .4))
				{
					Body.Stroke = EStroke::Loop;
					Body.bOpening = true;
				}
			}
			if (bServingNow) Body.bForehand = !bCommitted || Body.Meeting.bForehand;
			const bool bTracked = !bServingNow && Input.Pose.bTracked;
			FVector2D Offset = bTracked ? ReturnPlace(Body.bForehand, At) :
				HandPlace(Body.bForehand, bServingNow ? EStroke::Serve : Body.Stroke);
			if (Body.bOpening && Body.bForehand && !bServingNow && !bTracked)
			{
				Offset.X -= .075;
				if (Body.Plan.bLeavesTable) Offset.Y += .062;
			}
			double ClearLine = 0.;
			if (!bServingNow && !bCommitted && !bTracked && !ComputerPlays(Player))
			{
				// Leave room to turn either face into a drive. A long cut
				// gives time to turn and load the outside leg for a loop.
				const double Load = Body.bOpening ? 1. - FMath::SmoothStep(.32, .69, Real(Body.Plan.Time)) : 0.;
				Offset.Y = FMath::Lerp(.205, Offset.Y, .55 + .45 * Load);
			}
			if (bTracked && !bCommitted)
			{
				// A flick can start edge-on with the opposite face showing. Approach
				// the middle of the reachable lane until the player shows a rubber.
				const double Show = FMath::SmoothStep(.32, .90, FMath::Abs(Input.Pose.Face.X));
				const double Near = 1. - FMath::SmoothStep(.15, .39, Real(Body.Plan.Time));
				const double Deep = FMath::SmoothStep(HalfLength - .14, HalfLength + .13, -At.X * Dir);
				const double Sure = Show * FMath::Max(Near, Body.SetBack);
				// A backhand has to come out in front of the hip. Open
				// that lane as a deep ball arrives. Standing directly behind
				// it steals the last part of an otherwise reachable descent.
				ClearLine = Deep * Near;
				if (!Body.bForehand)
				{
					// On a crossover ball that is already outside the
					// playing shoulder, take the backhand in front rather
					// than stepping right through the line of the ball.
					// Allow for the momentum of the current step. A wrist
					// turn cannot reverse the hips in a single tick.
					const double Coast = FMath::Clamp(.09 * Body.Velocity.Y, -.19, .19);
					const double Across = (At.Y - Body.Position.Y - Coast) * Dir;
					const double Crossover = FMath::SmoothStep(.02, .15, Across);
					Offset.Y = FMath::Lerp(Offset.Y, FMath::Lerp(-.305, .254, Crossover), ClearLine);
				}
				Offset.Y = FMath::Lerp(.205, Offset.Y, FMath::Max(Sure, ClearLine));
				// Leave room for the phone to finish a compact stroke on a deep
				// ball. Holding the sternum right over the ideal intercept lets
				// late samples arrive after a body hit, especially on backhands.
				Offset.X += .12 * Deep * (Body.bForehand ? 1. - .55 * Sure : 1.);
			}
			Goal = FVector2D(At.X, At.Y) - Offset * Dir;
			if (!bServingNow)
			{
				const double Left = bCommitted ? Body.Meeting.In : Real(Body.Plan.Time);
				if (Body.Plan.bFromSide)
				{
					const double Side = FMath::Sign(Body.Plan.Position.Y);
					Goal.Y = Side * FMath::Max(Goal.Y * Side, HalfWidth + .74);
				}
				else Goal = Steer[Player].Stance(Goal, Body.Plan.Position.Y, Body.Position, Left, bCommitted);
				const double Margin = FMath::Lerp(0.17, 0.04, FMath::SmoothStep(0., 0.25, Left));
				Goal += (Body.Position - Goal).GetClampedToMaxSize(Margin * (1. - .79 * ClearLine));
			}
			const double Depth = bServingNow ? HalfLength : FMath::Abs(Body.Plan.Position.X);
			const double Clearance = FMath::Max(NearestStance(Body.Position.Y, Depth), NearestStance(Goal.Y, Depth));
			Goal.X = -Dir * FMath::Max(-Goal.X * Dir, Clearance);
		}
		// Back away from the end before cutting across the corner on recovery.
		if (-Body.Position.X * Dir < HalfLength + .13 && FMath::Abs(Body.Position.Y) > HalfWidth + .25)
		{
			const double Side = FMath::Sign(Body.Position.Y);
			Goal.Y = Side * FMath::Max(Goal.Y * Side, HalfWidth + .47);
		}

		if (Phase == EPhase::Rally && Hitter != Player && Body.Plan.bValid && Input.Pose.bTracked)
		{
			// Recover into a split step before pushing off in the new
			// direction. The hand can intercept at any time. Only the
			// feet need to transfer weight before moving across the court.
			const double Read = Steer[Player].PushOff(FMath::SmoothStep(.052, .211, Real(SinceStrike)));
			Goal = FMath::Lerp(Body.Position, Goal, Read);
		}
		Body.Destination = Goal;
		if (Phase == EPhase::Rally && Hitter == Player)
		{
			const double Open = bRecoverServe ? FMath::SmoothStep(.052, .330, Body.SinceStrike) :
				FMath::SmoothStep(.09 + .16 * Body.Strain, .42 + .60 * Body.Strain, Body.SinceStrike);
			Goal = FMath::Lerp(Body.Plant, Goal, Open);
		}
		// Getting the feet back under the body after an awkward stroke takes until the next ball is on its way.
		const double Slow = Body.Strain * (1. - FMath::SmoothStep(.45, 1.55, Body.SinceStrike)), Pace = Steer[Player].Pace();
		const double Top = (ComputerPlays(Player) ? Controller(Player).RunSpeed() : Tuning.RunSpeed) * (1. - .55 * Slow) * Pace;
		const double Remaining = FVector2D::Distance(Goal, Body.Position);
		// Braking distance prevents shuffling through a plant. Reach the stance before the arm accelerates.
		const double Limit = FMath::Min(Top, FMath::Sqrt(2. * Tuning.RunAcceleration * Pace * Remaining));
		const double Response = HasRead(Player) ? 8.6 : bRecoverServe ? 9. : bServingNow ? 9. : 4.6;
		const FVector2D Wanted = ((Goal - Body.Position) * Response * Pace).GetClampedToMaxSize(Limit);
		// It is the push off that suffers. Anyone can still stop.
		const bool bPushing = (Wanted | Body.Velocity) >= Body.Velocity.SizeSquared();
		const double Push = Tuning.RunAcceleration * Pace * (bPushing ? 1. - .65 * Slow : 1.);
		Body.Velocity += (Wanted - Body.Velocity).GetClampedToMaxSize(Push * TickSeconds);
		Body.Position += Body.Velocity * TickSeconds;
		Body.SinceStrike += TickSeconds;
	}
}
