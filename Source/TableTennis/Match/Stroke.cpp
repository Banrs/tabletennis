#include "Match/Match.h"

#include "Match/Positioning.h"
#include "PhoneStroke.h"

namespace Rally
{
	using namespace Court;

	namespace
	{
		/** Forward speed at the virtual rubber, m/s. Below the first it is a touch, above the second a full hit. */
		constexpr double TouchSpeed = 1., HitSpeed = 2.8;
		/** How much faster both have to be to count a quarter of a second before the ball is there. */
		constexpr double EarlyDoubt = .8;
		/** Seconds from the start of a swing to its fastest point, for most people. */
		constexpr double TypicalPeak = .13;
		/** The blade needs this long to come through once the hand has peaked. */
		constexpr double AtOnce = .020;
		/** Far enough ahead that the contact is not yet decided. */
		constexpr double StillLoading = .045;
		/** How long after its peak a swing can still meet the ball. A racket held out blocks for longer. */
		constexpr double HitMemory = .24, TouchMemory = .42;
		/** A swing runs out after its peak. The blade that meets the ball this much later has lost up to this share of its speed. */
		constexpr double Fresh = .055, Spent = .22, MostSpent = .5;

		// The feet brake into a plant. Extrapolating a retreat to the
		// end of the whole swing can move contact past the recovery.
		FVector2D StanceAt(const FPlayerBody& Body, double In)
		{
			return Body.Position + Body.Velocity * FMath::Min(.11, In);
		}

		double ForwardReach(double Height)
		{
			return 1.04 - .22 * FMath::SmoothStep(.39, .82, Height);
		}

		// Seconds of swing room left, in the moving player's frame.
		// The ball uses flight time while the feet run on the real clock.
		double TimeToHip(const FPlayerBody& Body, const FBallState& Ball, double Direction, double FlightRate)
		{
			const double Space = (Ball.Position.X - Body.Position.X) * Direction;
			const double Closing = (Body.Velocity.X - FlightRate * Ball.Velocity.X) * Direction;
			return (Space + .065) / FMath::Max(.45, Closing);
		}

		/**
		 * The speed a swing still has when the ball arrives. A racket is fast for an instant, and an early swing meets the ball
		 * with its follow-through. A touch is a racket held in the way, and has no such instant.
		 */
		double LeftOver(double SincePeak, double Pressure)
		{
			return 1. - MostSpent * FMath::SmoothStep(Fresh, Spent, SincePeak) * FMath::SmoothStep(TouchSpeed, HitSpeed, Pressure);
		}

		// Help is spent on getting to the ball and on taking its pace. Standing beside an easy one costs nothing.
		double ContactError(const FPlayerBody& Body, const FBallState& Ball, double SincePeak, double Timing, double Effort)
		{
			const double Reach = FMath::Max(0., FVector2D::Distance(FVector2D(Ball.Position), Body.Position) - .75) / .40;
			const double Run = Body.Velocity.Size() / 4.;
			const double Late = FMath::Max(0., SincePeak) / .20;
			// A held-out paddle takes the pace off a good shot by itself, and only a real swing at one is difficult.
			// Nothing about a smash is easy.
			const double Block = (1. - FMath::SmoothStep(2.5, 8., Effort)) * (1. - FMath::SmoothStep(10., 13., Ball.Velocity.Size()));
			const double Demand = Phone::Demand(Ball) * (1. - .6 * Block);
			return .4 * FMath::Sqrt(Reach * Reach + Run * Run + Late * Late + .5 * Timing * Timing + 2. * Demand * Demand);
		}

		/**
		 * What a poor choice of stroke costs. It still goes over, but a backhand played at a ball on the forehand side sends the
		 * feet the long way round it, and a forehand from the backhand corner is nearly as far. Being caught on the wrong side,
		 * or at full stretch, costs the same. Measured from where the ball found the player, not from where the feet got to.
		 */
		double Awkward(const FPlayerBody& Body, const FVector& At, bool bForehand, double Dir)
		{
			const auto Wrong = [bForehand](double Across)
			{
				return bForehand ? .8 * FMath::SmoothStep(.10, .70, -Across) : FMath::SmoothStep(.18, .66, Across);
			};
			const double Chosen = Wrong((At.Y - Body.Stood.Y) * Dir);
			const double Caught = bForehand ? FMath::SmoothStep(-.02, .42, -(At.Y - Body.Position.Y) * Dir) :
				FMath::SmoothStep(.14, .50, (At.Y - Body.Position.Y) * Dir);
			const double Stretched = .6 * FMath::SmoothStep(.95, 1.35, FVector2D::Distance(FVector2D(At), Body.Position));
			return FMath::Min(1., FMath::Max(Chosen, Caught) + Stretched);
		}
	}

	/**
	 * When a phone swing meets the ball. The game reads the swing, the ball never waits for it:
	 *
	 * - A real hit lands at the fastest point of the swing. While the hand is still speeding up,
	 *   contact stays just ahead of it. Once the hand slows, the ball is hit at once.
	 * - A soft touch is a racket held in the way, so it plays when the ball gets there. If it was only
	 *   the start of something bigger, the bigger swing takes over at any time before that.
	 * - Both have to happen while the ball can be reached. Too early or too late is a miss.
	 */
	void FMatch::TrackReturn(int32 Player, const FPlayerInput& Input)
	{
		FPlayerBody& Body = Bodies[Player];
		FMeeting& Meeting = Body.Meeting;
		if (Meeting.bCommitted) return;
		const FSwing& Hand = Input.Swing;
		const FSwing& Active = StrikeSwing[Player];
		const double Age = SwingAge[Player];
		const double After = FMath::Max(0., Age - (Hand.PeakTime - Hand.StartTime));
		const bool bSame = Meeting.bValid && Hand.Id == Active.Id;
		// One gesture plays one ball. Another one has to be stronger to take its place.
		if (!bSame && (Hand.Id == UsedSwing[Player] || (Hand.Id == Active.Id && Hand.PeakTime <= Active.PeakTime) ||
			(Meeting.bValid && Hand.Pressure() <= Active.Pressure()))) return;

		const double Opens = Real(Body.Plan.Opens);
		const double Ready = Real(Body.Plan.Time);
		// The last chance is the end of the flight, or the ball passing the hip.
		const double Closes = FMath::Min(Real(Body.Plan.Closes),
			FMath::Max(Ready, TimeToHip(Body, Ball, Direction(Player), Rate)));

		// Watch for the crest on the phone's own clock. A gap in the Wi-Fi is not a hand slowing down.
		// A real hit is over in an instant. A slow start can pause for a moment before it takes off, so
		// give it one if the ball does too.
		const double SincePeak = Hand.SampleTime - Hand.PeakTime;
		const double Slow = (1. - FMath::SmoothStep(HitSpeed, 1.6 * HitSpeed, Hand.Pressure())) * FMath::SmoothStep(.10, .40, Closes);
		const double Growing = Input.bSwinging ? 1. - FMath::SmoothStep(.008, FMath::Lerp(.032, .100, Slow), SincePeak) : 0.;
		const double Hit = FMath::Lerp(AtOnce, FMath::Max(StillLoading, TypicalPeak - Age), Growing);

		// 0 is a touch, 1 is a hit. People wave the racket about as they get ready, so with plenty of
		// time left it takes a more convincing swing to go and meet the ball early.
		const double Soon = 1. + EarlyDoubt * FMath::SmoothStep(.05, .25, Ready - Hit);
		const double Power = FMath::SmoothStep(TouchSpeed * Soon, HitSpeed * Soon, Hand.Pressure());

		// A touch waits for the ball. When the ball gets there it plays, if the rubber is showing and the
		// hand is not on its way up or back, or still turning the racket over. If not, this was the start of a bigger swing, and it waits
		// for that as long as the ball allows. A touch begun as the ball arrives is meant for it.
		// The fainter it is, the less it looks like an answer, and the longer the real one gets to come.
		const double Last = Closes - StillLoading;
		const double Faint = .6 * (1. - FMath::SmoothStep(TouchSpeed, 2.2 * TouchSpeed, Hand.Pressure()));
		const double Natural = FMath::Lerp(Ready, FMath::Max(Ready, Last), Faint);
		const FVector& Going = Input.HandVelocity;
		const double Settled = (1. - FMath::SmoothStep(.5, 1.3, FMath::Max(-Going.X, Going.Z - Going.X))) *
			(1. - FMath::SmoothStep(5., 9., Input.TurnRate));
		const double Showing = FMath::SmoothStep(.25, .60, FMath::Abs(Input.Pose.Face.X)) * Settled *
			FMath::SmoothStep(-.05, 0., Natural);
		const double Answer = 1. - FMath::SmoothStep(.04, .10, Ready + Age);
		const double Touch = FMath::Max(Hit, FMath::Lerp(Last, Natural, FMath::Max(Showing, Answer)));

		const double Wanted = FMath::Lerp(Touch, Hit, Power);
		const double In = FMath::Max3(TickSeconds, Opens, FMath::Min(Wanted, Closes - AtOnce));

		// How far the swing and the ball are apart. Help fades with it.
		const double Memory = FMath::Lerp(TouchMemory, HitMemory, Power);
		const double Early = After + In - Growing * TypicalPeak;
		const double Guidance = (1. - FMath::SmoothStep(.6 * Memory, Memory, Early)) * FMath::SmoothStep(-.03, .01, Closes);
		if (Guidance <= 0.)
		{
			if (Power > .5 && Opens > 0.) Miss = EPointReason::Early;
			if (bSame)
			{
				Meeting = {};
				Body.Stroke = EStroke::Drive;
			}
			return;
		}
		if (bSame)
		{
			Meeting.Guidance = Guidance;
			// Move the contact on new motion only, and not for a hair.
			const bool bNews = Hand.SampleTime > Active.SampleTime || Hand.bFinished != Active.bFinished;
			if (!bNews || FMath::Abs(In - Meeting.In) < .010) return;
		}
		Arrange(Player, Hand, In, true, Guidance);
	}

	void FMatch::TrySwing(int32 Player, const FPlayerInput& Input)
	{
		FPlayerBody& Body = Bodies[Player];
		const FSwing& Stroke = Input.Swing;
		const bool bToss = Phase == EPhase::Toss && Server == Player;
		const bool bReturn = Phase == EPhase::Rally && Hitter != Player && Body.Plan.bValid;
		if ((!bToss && !bReturn) || Stroke.Id == 0) return;
		if (bReturn && Input.Pose.bTracked)
		{
			TrackReturn(Player, Input);
			return;
		}

		const double Age = SwingAge[Player];
		const double PeakAge = FMath::Max(0., Age - (Stroke.PeakTime - Stroke.StartTime));
		const double Speed = Stroke.Velocity.X;
		const bool bGentle = !Stroke.bBrush && Stroke.Intent != EStroke::Loop && Speed < Tuning.RealSwing;
		if (Stroke.Id == UsedSwing[Player] || (!Input.bSwinging && PeakAge > Tuning.SwingMemory)) return;
		const double Until = Real(Body.Plan.Time);
		if (bToss)
		{
			if (bGentle || (!Input.bSwinging && PeakAge > .20)) return;
			// A gesture completed on the way up cannot reserve a strike on
			// the way down. A continuing brush can still qualify on a new peak.
			if (Input.Pose.bTracked && (Stroke.bWithdrawn ||
				PhaseTime - PeakAge < TossLead + EarliestBrush() - Tuning.SwingMemory)) return;
		}
		else if (Stroke.bWithdrawn || (bGentle && (Until > .105 || Speed < .35))) return;

		const FMeeting& Meeting = Body.Meeting;
		if (Meeting.bValid)
		{
			const FSwing& Prior = StrikeSwing[Player];
			const bool bStronger = Speed > Prior.Velocity.X * 1.18 || (Stroke.bBrush && !Prior.bBrush) ||
				(!bGentle && Prior.Velocity.X < Tuning.RealSwing);
			if (bGentle || (!Meeting.bFreeSwing && (!bStronger || Meeting.In < 0.026))) return;
		}
		UsedSwing[Player] = Stroke.Id;
		const double Lead = FMath::Max(Tuning.SwingLead - Age, Input.bSwinging ? .055 : .032);
		if (bToss)
		{
			const double Earliest = TossLead + EarliestBrush() - PhaseTime;
			Arrange(Player, Stroke, FMath::Max(Earliest, Lead), Input.Pose.bTracked);
			return;
		}
		const double Opens = Real(Body.Plan.Opens);
		const double Closes = Real(Body.Plan.Closes);
		const double Desired = Until + FMath::Clamp(Lead - Until, -.19, .212) * .91;
		const double In = FMath::Min(Closes, FMath::Max3(.026, Desired, Opens));
		const double Early = FMath::SmoothStep(-.057, .057, Opens - Tuning.SwingMemory);
		const double Late = FMath::SmoothStep(0., .057, -Closes);
		const double Guidance = (1. - Early) * (1. - Late);
		Arrange(Player, Stroke, FMath::Lerp(Lead, In, Guidance), false, Guidance);
	}

	void FMatch::Arrange(int32 Player, const FSwing& Swing, double In, bool bSensor, double Guidance)
	{
		FPlayerBody& Body = Bodies[Player];
		const bool bToss = Phase == EPhase::Toss;
		const bool bRival = ComputerPlays(Player);
		const bool bFreeSwing = Guidance <= 0.;
		const double Dir = Direction(Player);
		const int32 Target = FMath::Clamp(FMath::RoundToInt(In / TickSeconds), 1, 3 * 240);
		const int32 Last = bToss || bFreeSwing ? Target : FMath::Max(Target, FMath::FloorToInt(Real(Body.Plan.Closes) / TickSeconds));
		const bool bLift = !bToss && !bFreeSwing && Swing.Intent == EStroke::Loop &&
			Body.Plan.bUnderspin && Body.Plan.bLeavesTable;
		const bool bSmash = Swing.Intent == EStroke::Smash || Body.Stroke == EStroke::Smash;

		FBallState Ahead = Ball;
		int32 Ticks = 0;
		while (Ticks < Last)
		{
			FBallState Next = Ahead;
			if (bToss) StepToss(Next, TossSteps + Ticks);
			else Advance(Next, BallSeconds(TickSeconds));
			// Low and far back still needs a line from the first bounce
			// over the tape. Reserve a little more drop for a deep setup.
			const double Minimum = .083 + .037 * FMath::Max(0., ServiceDepth);
			if (bToss && Next.Velocity.Z < 0. && Next.Position.Z < Minimum) break;
			// Compare the flight to where the feet will be at the same
			// instant. A player giving ground can keep loading the stroke.
			// A fast drive needs room for the rubber in front of the
			// chest. Ease that allowance away on a slow lob or when a
			// last-second interception is already under way.
			if (!bRival && !bToss && !bFreeSwing && Ticks > 0)
			{
				const double Lead = (Ticks + 1) * TickSeconds;
				const FVector Shift(StanceAt(Body, Lead) - Body.Position, 0.);
				const double Closing = bSensor ? FMath::SmoothStep(2.9, 6.9, -Dir * Next.Velocity.X) : 1.;
				const double Margin = .018 + .077 * Closing * FMath::SmoothStep(0., .064, Lead);
				FVector Nearest;
				double Depth;
				if (Touches(Player, Next.Position - Shift, Margin, Nearest, Depth)) break;
			}
			Ahead = Next;
			++Ticks;
			if (Ticks < Target) continue;
			// When starting before the bounce, allow just enough height
			// for a forward brush. Leave compact cuts and late strokes alone.
			if (bSensor && !bToss && !bFreeSwing && Next.Velocity.Z > 0. && Next.Position.Z < .090 &&
				Swing.Velocity.Z > -.35 * Swing.Velocity.X && Ticks - Target < 10) continue;
			// On a deep cut the first frames after the bounce can leave
			// the lower half of a lifting blade inside the table. Stay
			// loaded until the rubber can clear the edge or rise above it.
			if (bLift && -Ahead.Position.X * Dir < HalfLength + .054 && Ahead.Position.Z < BladeRadius + .022)
				continue;
			if (Body.Plan.bFromSide && !bToss && !bFreeSwing)
			{
				// This intercept is measured from the sideline. The player
				// may still be behind the end line when the swing is booked.
				if (FMath::Abs(Ahead.Position.Y) < HalfWidth + .17) continue;
				break;
			}
			const double Walked = StanceAt(Body, Ticks * TickSeconds).X;
			// A high finish needs room above the shoulder. Meet the rising
			// ball nearer the body before driving it down.
			// A fast ball is coming into the centre of the rubber. A ball
			// losing its forward speed may only advance a few centimetres
			// before the second bounce. Meet its near face at full reach.
			const double Approach = FMath::SmoothStep(.25, 1.9, -Dir * Ahead.Velocity.X);
			const double Reserve = FMath::Lerp(-.5 * ContactOffset, .034, Approach);
			const double Extension = bSensor ? ForwardReach(Ahead.Position.Z) - Reserve :
				bSmash ? .69 - .09 * FMath::SmoothStep(.53, .88, Ahead.Position.Z) :
				(Body.Plan.bLeavesTable ? .77 : .94);
			const double Limit = NearestStance(Body.Position.Y, FMath::Abs(Body.Plan.Position.X));
			if (bToss || bFreeSwing || Ahead.Position.X * Dir + FMath::Max(-Walked * Dir, Limit) <= Extension) break;
		}

		if (Ticks < 1) Guidance = 0.;
		if (bRival && !bToss && Guidance > 0.)
		{
			// The chosen timing may put the actual ball farther away
			// than the initial read. Fade toward the player's own lane
			// over the width of the blade at full extension.
			const double Lead = Ticks * TickSeconds;
			const FVector2D Hand = StanceAt(Body, Lead) + Dir * HandPlace(Body.bForehand, Swing.Intent);
			const double Extension = FVector2D::Distance(Hand, FVector2D(Ahead.Position)) -
				Controller(Player).RunRange(Lead) - Controller(Player).Reach();
			Guidance *= 1. - FMath::SmoothStep(0., 2. * BladeRadius, Extension);
		}
		FMeeting& Meeting = Body.Meeting;
		const int32 Id = Meeting.bValid && StrikeSwing[Player].Id == Swing.Id ? Meeting.Id : ++Meetings;
		Incoming[Player] = Ahead;
		StrikeSwing[Player] = Swing;
		bSensorSwing[Player] = bSensor;
		Meeting = {};
		Meeting.bValid = true;
		Meeting.Guidance = Guidance;
		Meeting.bFreeSwing = Guidance <= 0.;
		Meeting.Id = Id;
		Meeting.Position = Ahead.Position;
		Meeting.In = FMath::Max(1, Ticks) * TickSeconds;
		Meeting.Timing = bToss ? 0. : FMath::Clamp((BallSeconds(In) - Body.Plan.Time) / Tuning.TimingWindow, -1., 1.);
		Meeting.bForehand = bToss ? Swing.bForehand : (bRival ? Body.bForehand :
			ChooseWing(Player, Ahead.Position, Swing.bForehand, Meeting.In, WingEvidence(Swing.Face.X, bSensor)));
		if (!Meeting.bFreeSwing) Body.bForehand = Meeting.bForehand;
		PrepareBlade(Player);
	}

	void FMatch::PrepareBlade(int32 Player)
	{
		FPlayerBody& Body = Bodies[Player];
		FMeeting& Meeting = Body.Meeting;
		const bool bToss = Phase == EPhase::Toss;
		if (bToss) Body.bForehand = Meeting.bForehand = StrikeSwing[Player].bForehand;
		else if (!bSensorSwing[Player]) StrikeSwing[Player].bForehand = Meeting.bForehand;
		const FSwing& Stroke = StrikeSwing[Player];
		const double Dir = Direction(Player);
		// The same swing at the same ball has the same answer. Only work it out for news.
		FPhonePlan& Known = PhonePlan[Player];
		if (Known.Meeting != Meeting.Id || Known.Sample != Stroke.PeakTime || Known.At != Incoming[Player].Position)
		{
			FSwing AtBall = Stroke;
			if (bSensorSwing[Player] && !bToss)
				AtBall.Velocity *= LeftOver(SwingAge[Player] + Meeting.In - (Stroke.PeakTime - Stroke.StartTime), Stroke.Pressure());
			Known = { Meeting.Id, Stroke.PeakTime, Incoming[Player].Position, bToss ?
				PlanServe(Incoming[Player], Stroke, Dir, bSensorSwing[Player]) : Phone::Plan(Incoming[Player], AtBall, Dir, Meeting.Timing) };
		}
		Body.Path = Known.Path;
		// Choosing a reachable arm pose at the crossover must not mirror
		// the recorded wrist action or steer the ball to another lane.
		Body.Path.FitGrip(Meeting.bForehand);
		Body.Stroke = Body.Path.Kind;
		// Against a long cut the hand sometimes peaks after the upward
		// brush. Keep a rising phone drive in the same low kinetic chain
		// without changing the measured velocity, spin or contact path.
		const bool bRising = bSensorSwing[Player] && Body.Stroke == EStroke::Drive && Body.Plan.bLeavesTable &&
			Body.Path.Velocity.Z > FMath::Max(1.5, .29 * Body.Path.Velocity.Size2D());
		Body.bOpening = !bToss && Body.Plan.bUnderspin && (Body.Stroke == EStroke::Loop || bRising);
		Meeting.Normal = Body.Path.Contact.Face(Meeting.bForehand);
		if (bToss) return;

		// Limit the blade's reach, not the size of the ball. The sweep below has the last word
		// even on the edge of an outstretched bat. Neither skeleton gets a gameplay advantage.
		const double Reach = ComputerPlays(Player) ? Controller(Player).Reach() : Tuning.Reach;
		const FVector2D Stance = StanceAt(Body, Meeting.In);
		const FVector2D Hand = bSensorSwing[Player] ? ReturnPlace(Meeting.bForehand, Meeting.Position) :
			HandPlace(Meeting.bForehand, Body.Stroke);
		const FVector2D Preferred = Stance + Hand * Dir;
		FVector& Centre = Body.Path.Contact.Centre;
		if (ComputerPlays(Player))
		{
			Centre.Y -= Dir * Reply.Offset.X;
			Centre.Z += Reply.Offset.Y;
		}
		const FVector2D Correction = FVector2D(Centre.X, Centre.Y) - Preferred;
		const FVector2D Allowed = Correction.GetClampedToMaxSize(Reach + 0.5 * Tuning.RunAcceleration * FMath::Square(Meeting.In));
		Centre.X = Preferred.X + Allowed.X;
		Centre.Y = Preferred.Y + Allowed.Y;
		// The hand can reach farther across the table at waist height
		// than above the shoulder. Never award a high ball beyond the
		// span of the rig, even on a well timed swing.
		const double Forward = ForwardReach(Centre.Z);
		Centre.X = Dir * FMath::Min(Dir * Centre.X, Dir * Stance.X + Forward);
		// Off the end a low cut can meet the ball below table height.
		// Leave room for the centre of a tilted rubber to pass underneath
		// that contact. The sweep still clears the actual tabletop.
		const double Below = FMath::SmoothStep(HalfLength, HalfLength + 2. * BladeRadius, -Dir * Centre.X);
		Centre.Z = FMath::Clamp(Centre.Z, -.08 - Below * BladeRadius, 1.05);
		if (Meeting.Guidance < 1.)
		{
			const FVector Guard(Preferred.X, Preferred.Y, FMath::Clamp(Body.Plan.Position.Z, 0.15, 0.45));
			Centre = FMath::Lerp(Guard, Centre, Meeting.Guidance);
		}
	}

	void FMatch::UpdateSwing(int32 Player, const FPlayerInput& Input)
	{
		FPlayerBody& Body = Bodies[Player];
		FMeeting& Meeting = Body.Meeting;
		if (!Meeting.bValid) return;
		const bool bHuman = !ComputerPlays(Player);
		const bool bToss = Phase == EPhase::Toss;
		FSwing& Swing = StrikeSwing[Player];
		// A 30 Hz display can receive a whole burst of samples at the end.
		// Keep a centred strike responsive to a new peak of the same gesture
		// until the final fixed step. Never redirect an edge that has already been timed.
		const bool bRefine = bSensorSwing[Player] && Meeting.In > 0. &&
			FMath::IsNearlyZero(Body.Path.ContactPhase, 1.e-6) && Input.Swing.Id == Swing.Id &&
			!Input.Swing.bWithdrawn && Input.Swing.PeakTime > Swing.PeakTime;
		if (Meeting.bCommitted && !bRefine) return;
		if (Meeting.In > TickSeconds || bRefine)
		{
			if (bHuman && Input.Swing.Id == Swing.Id && !Input.Swing.bWithdrawn)
			{
				Swing = Input.Swing;
				// A turning phone can still be edge-on when the stroke is
				// booked. Honour the rubber it shows before the final sweep
				// if that wing can reach from the current stance.
				const bool bSensor = bSensorSwing[Player];
				if (!bToss && !Meeting.bFreeSwing && (bSensor ? !Meeting.bCommitted : Meeting.In > .085))
				{
					Body.bForehand = Meeting.bForehand = ChooseWing(Player, Meeting.Position, Swing.bForehand, Meeting.In,
						WingEvidence(Swing.Face.X, bSensor));
				}
			}
			if (Meeting.In < 0.18) PrepareBlade(Player);
		}
		// At full extension the edge can intercept the ball long before
		// the centre would have arrived. Start checking the actual sweep
		// now. Lock it only on the final approach to first contact.
		if (Meeting.In <= .10)
		{
			PredictContact(Player);
			if (Meeting.bCommitted && bHuman) UsedSwing[Player] = Swing.Id;
		}
	}

	namespace
	{
		bool ContactDuringStep(const FPlayerBody& Body, const FBallState& A, const FBallState& B,
			double Start, double Step, FBladeHit& Hit)
		{
			const FBladePose From = Body.Path.Sample(Start);
			const FBladePose To = Body.Path.Sample(Start + Step);
			if (!SweepBlade(From, To, A.Position, B.Position, Step, Hit) || (Hit.Normal | Body.Meeting.Normal) <= .10) return false;
			// A centred collision usually falls exactly on the tick boundary.
			// Discard sub-microsecond residuals from the sweep's distance tolerance.
			if (1. - Hit.Fraction < 1.e-5) Hit.Fraction = 1.;
			return ((Hit.Velocity - FMath::Lerp(A.Velocity, B.Velocity, Hit.Fraction)) | Hit.Normal) > 0.;
		}
	}

	void FMatch::PredictContact(int32 Player)
	{
		// The edge can meet the ball before the centre, especially when the
		// tabletop limits how low a tilted blade can go. Find that instant on a
		// copy and rebase the animation clock without moving the blade or ball.
		FPlayerBody& Body = Bodies[Player];
		FMeeting& Meeting = Body.Meeting;
		constexpr double Commit = .032 + TickSeconds;
		Meeting.bCommitted = Meeting.In <= Commit;
		const double Horizon = Meeting.bCommitted ? Meeting.In + .021 : Commit;
		const double Step = BallSeconds(TickSeconds);
		const bool bToss = Phase == EPhase::Toss;
		bool bBounced = FarBounces == 1;
		FBallState Probe = Ball;
		for (int32 I = 0; I * TickSeconds <= Horizon; ++I)
		{
			const FBallState Previous = Probe;
			FBallContacts Surfaces;
			if (bToss) StepToss(Probe, TossSteps + I);
			else Advance(Probe, Step, &Surfaces);

			// Use precisely the same legs as the live sweep. A chord from
			// before to after a bounce cuts across the real flight.
			double Begin = 0.;
			FBallState Leg = Previous;
			auto Meets = [&](const FBallState& Next, double End)
			{
				if (bToss ? Next.Velocity.Z >= 0. : !bBounced) return false;
				const double Start = BallSeconds(I * TickSeconds - Meeting.In) + Begin;
				FBladeHit Hit;
				if (!ContactDuringStep(Body, Leg, Next, Start, End - Begin, Hit)) return false;
				const double Into = (End - Begin) * Hit.Fraction;
				Body.Path.ContactPhase = Start + Into;
				Meeting.In = I * TickSeconds + Real(Begin + Into);
				Meeting.Position = FMath::Lerp(Leg.Position, Next.Position, Hit.Fraction);
				Meeting.bCommitted = true;
				return true;
			};
			for (const FBallContact& Touch : Surfaces)
			{
				if (Meets(Touch.Before(), Touch.Time)) return;
				if (Touch.Surface != EBallSurface::Table || bBounced || Touch.Normal.Z < .3) return;
				bBounced = Touch.Position.X * Direction(Player) < 0.;
				Begin = Touch.Time;
				Leg = Touch.After();
			}
			if (Meets(Probe, Step)) return;
		}
	}

	bool FMatch::Approach(int32 Player, const FBallState& Before, const FBallState& After, double Begin, double End)
	{
		FPlayerBody& Body = Bodies[Player];
		FMeeting& Meeting = Body.Meeting;
		if (!Meeting.bValid || End <= Begin) return false;
		const double From = -BallSeconds(Meeting.In) + Begin;
		const double Step = BallSeconds(TickSeconds);
		if (Meeting.bCommitted && (Phase == EPhase::Toss ? After.Velocity.Z < 0. : FarBounces == 1))
		{
			FBladeHit Hit;
			if (ContactDuringStep(Body, Before, After, From, End - Begin, Hit))
			{
				// Only the portion of this leg before impact belongs to
				// the incoming ball. Spend all remaining time on its return.
				const double T = Hit.Fraction;
				const FBallState Touch{
					FMath::Lerp(Before.Position, After.Position, T),
					FMath::Lerp(Before.Velocity, After.Velocity, T),
					FMath::Lerp(Before.Spin, After.Spin, T)
				};
				const double Remaining = Step - End + (End - Begin) * (1. - T);
				if (Strike(Player, Hit, Touch, Remaining)) return true;
			}
		}
		if (End < Step) return false;
		Meeting.In -= TickSeconds;
		if (Meeting.In < -0.021)
		{
			if (Phase == EPhase::Rally)
			{
				Miss = Meeting.bFreeSwing ? (Meeting.Timing < 0. ? EPointReason::Early : EPointReason::Late) : EPointReason::Missed;
			}
			Meeting = {};
			Emit(EMatchEvent::Whiff, Player, Ball.Position);
		}
		return false;
	}

	bool FMatch::Strike(int32 Player, const FBladeHit& Impact, const FBallState& Touch, double Remaining)
	{
		const double Dir = Direction(Player);
		FPlayerBody& Body = Bodies[Player];
		const bool bToss = Phase == EPhase::Toss;
		const FVector Relative = Impact.Velocity - Touch.Velocity;
		const double Closing = Relative | Impact.Normal;
		if (Closing <= 0.) return false;
		const double Slip = (Relative - Closing * Impact.Normal + (Touch.Spin ^ Impact.Normal) * FlightRadius).Size();
		FBallState Struck = Touch;
		if (bToss)
		{
			Struck = AssistServe(Touch, StrikeSwing[Player], Body.Path, Dir);
		}
		else
		{
			if (!StrikeWithRubber(Struck, Impact.Normal, Impact.Velocity)) return false;
			// The same help for everyone. Some of it goes on getting to the ball and on reading a hard one.
			const FSwing& Swing = StrikeSwing[Player];
			const double SincePeak = bSensorSwing[Player] ? SwingAge[Player] - (Swing.PeakTime - Swing.StartTime) : 0.;
			FAssistTuning Help;
			Help.ContactError = ContactError(Body, Touch, SincePeak, Body.Meeting.Timing, Swing.Velocity.Size());
			Struck = AssistShot(Struck, Dir, Help);
			Body.StrikeError = Help.ContactError;
			Body.Spent = 1. - LeftOver(SincePeak, Swing.Pressure());
			if (Practising() && Player == 0) ReturnSpin = TopSpin(Struck.Velocity, Struck.Spin) / UE_DOUBLE_TWO_PI;
		}

		bServing = bToss;
		if (bToss) Body.Spent = 0.;
		Body.Strain = bToss ? 0. : Awkward(Body, Touch.Position, StrikeSwing[Player].bForehand, Dir);
		Body.StrikePoint = Touch.Position;
		Body.StrikePeakTime = StrikeSwing[Player].PeakTime;
		// The weight falls toward a ball that was reached for.
		Body.Plant = Body.Position + FVector2D(0., FMath::Sign(Touch.Position.Y - Body.Position.Y) * .28 * Body.Strain);
		Body.SinceStrike = Real(Remaining);
		Body.Timing = Body.Meeting.Timing;
		Body.StrikeNormal = Impact.Normal;
		Body.StrikeVelocity = Impact.Velocity;
		Body.Plan = {};
		Body.Meeting = {};
		Ball = Struck;
		Hitter = Player;
		Phase = EPhase::Rally;
		PhaseTime = Body.SinceStrike;
		OwnBounces = FarBounces = 0;
		bTouchedNet = false;
		Miss = EPointReason::Unreturned;
		LaunchSpeed = Ball.Velocity.Size();
		SinceStrike = Remaining;
		++RallyLength;
		const double At = FMath::Max(0., BallSeconds(TickSeconds) - Remaining);
		Events.Add({ EMatchEvent::Contact, Player, Impact.Point, Closing, Slip });
		Events.Add({ EMatchEvent::Strike, Player, Ball.Position, Closing, 0., At, Ball.Spin });
		UsedSwing[1 - Player] = SeenSwing[1 - Player];
		Bodies[1 - Player].Stood = Bodies[1 - Player].Position;
		if (Remaining > 0.)
		{
			FBallContacts Surfaces;
			Advance(Ball, Remaining, &Surfaces);
			for (const FBallContact& Surface : Surfaces)
			{
				Observe(Surface, At);
				if (Phase != EPhase::Rally || Replay > 0.) return true;
			}
		}
		// The rest of this step belonged to the old flight. The new one has its own pace.
		Rate = FlightRate(LaunchSpeed, Tuning.BallTimeScale);
		// Let the receiver's shot play out to the table without an
		// opponent starting another swing before the result is known.
		if (Practising() && Hitter == 0) return true;
		PlanReturn();
		if (ComputerPlays(1 - Hitter)) BeginRead();
		return true;
	}

	void FMatch::BeginRead()
	{
		// Don't choose a lane or start preparing a swing on the frame
		// the other racket makes contact. Keep recovering through the read.
		const int32 Receiver = 1 - Hitter;
		if (Bodies[Receiver].Plan.bValid) RivalDelay = Controller(Receiver).Reaction(Random);
	}

	void FMatch::ArrangeRival()
	{
		const int32 Receiver = 1 - Hitter;
		const double Dir = Direction(Receiver);
		FPlayerBody& Rival = Bodies[Receiver];
		FOpponent& Reader = Controller(Receiver);
		const FIntercept& Plan = Rival.Plan;
		if (!Plan.bValid) return;
		const double Seconds = Real(Plan.Time);
		const FVector2D Target(Plan.Position.X, Plan.Position.Y);
		const FVector2D Feet = StanceAt(Rival, FMath::Max(0., Seconds));
		Rival.bForehand = Plan.bFromSide ? Plan.Position.Y * Dir < 0. : (Target.Y - Feet.Y) * Dir > .21;
		const double Run = FVector2D::Distance(Target, Feet + Dir * ReturnPlace(Rival.bForehand, Plan.Position));
		// Return reads the court from the far end. Rotate the entire
		// trajectory together so side spin and cross-court aim agree.
		FIntercept Read = Plan;
		const FVector Frame(-Dir, -Dir, 1.);
		Read.Position *= Frame;
		Read.Velocity *= Frame;
		Read.Spin *= Frame;
		Reply = Reader.Return(Read, LaunchSpeed, Seconds, Run, -Dir * Bodies[Hitter].Position.Y, Rival.bForehand, bServing, Random, RallyLength);
		Rival.Stroke = Reply.Swing.Intent;
		const double Opens = Real(Plan.Opens);
		const double Closes = Real(Plan.Closes);
		const double Early = FMath::SmoothStep(.45 * Reader.Memory(), Reader.Memory(), Opens - Reply.In);
		const double Late = FMath::SmoothStep(0., .057, Reply.In - Closes);
		const double Guidance = (1. - Early) * (1. - Late);
		Arrange(Receiver, Reply.Swing, FMath::Lerp(Reply.In, FMath::Max(Opens, Reply.In), Guidance), false, Guidance);
	}
}
