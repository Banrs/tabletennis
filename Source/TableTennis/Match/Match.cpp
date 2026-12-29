#include "Match/Match.h"

#include "Match/Positioning.h"

namespace Rally
{
	using namespace Court;

	namespace
	{
		constexpr double ReadyDistance = HalfLength + 0.62;
		constexpr double TossSpeed = 2.13;
		/** The toss is shown at the pace of a ball hit this hard, m/s. */
		constexpr double TossPace = 9.;
	}

	void FMatch::ChangeControls(int32 Player, bool bKeepStroke)
	{
		if (Player < 0 || Player > 1) return;
		UsedSwing[Player] = SeenSwing[Player] = 0;
		SwingAge[Player] = 10.;
		// A short outage should preserve an already arranged stroke. Detach it
		// from the old sensor ID so no further packets can alter that path.
		if (bKeepStroke && Bodies[Player].Meeting.bValid)
		{
			StrikeSwing[Player].Id = INDEX_NONE;
			return;
		}
		Bodies[Player].Meeting = {};
		StrikeSwing[Player] = {};
	}

	void FMatch::SetComputer(bool bPlays)
	{
		if (bPlays == bComputer) return;
		bComputer = bPlays;
		bRivalService = false;
		ChangeControls(1);
		if (!bPlays)
		{
			if (Phase == EPhase::Rally && Hitter == 0) SetGuard(1);
			return;
		}
		Opponent.Reset();
		if (Phase == EPhase::Rally && Hitter == 0) BeginRead();
		if (Phase == EPhase::Toss && Server == 1)
		{
			Reply = Opponent.Serve(Random);
			Arrange(1, Reply.Swing, FMath::Max(0.05, TossLead + Real(TossFlight) - PhaseTime));
		}
	}

	void FMatch::SetRival(ERivalLevel Level, ERivalStyle Style)
	{
		if (Phase != EPhase::Serve || (Level == Tuning.Rival && Style == Tuning.Style)) return;
		Tuning.Rival = Level;
		Tuning.Style = Style;
		Opponent = FOpponent(Level, Style, Tuning.RunAcceleration);
		bRivalService = false;
	}

	FMatch::FMatch(int32 Seed, bool bRivalIsComputer, const FMatchTuning& InTuning)
		: Tuning(InTuning), Random(Seed), bComputer(bRivalIsComputer),
		  Opponent(InTuning.Rival, InTuning.Style, InTuning.RunAcceleration),
		  ExhibitionPlayer(ERivalLevel::Club, ERivalStyle::Attacker, InTuning.RunAcceleration)
	{
		for (int32 P = 0; P < 2; ++P) Bodies[P].Position = FVector2D(-Direction(P) * ReadyDistance, 0.);
		if (Practising()) Server = 1;
		const FVector Serve = ServePoint(Server);
		Bodies[Server].Position = FVector2D(Serve.X, Serve.Y) - Direction(Server) * HandPlace(true, EStroke::Serve);
		for (FPlayerBody& Body : Bodies) Body.Destination = Body.Position;
		Enter(EPhase::Serve);
	}

	FVector FMatch::ServePoint(int32 Player) const
	{
		// Leave room for a first bounce near the end line on a fast serve.
		const double Room = .135 + ServiceDepth * (ServiceDepth > 0. ? .143 : .067);
		return { -Direction(Player) * (HalfLength + Room), Direction(Player) * (ServeSpot[Player] - .057 * ServiceDepth), .29 };
	}

	FVector FMatch::Presentation(int32 Player) const
	{
		const FVector2D Hand = Bodies[Player].Position + HandPlace(true, EStroke::Serve) * Direction(Player);
		// The hand speeds up evenly, so it covers half of what the ball would in the same time.
		// Use the toss's own clock. Between points the last rally's is still running.
		const double Lead = TossLead * FlightRate(TossPace, Tuning.BallTimeScale);
		return FVector(Hand.X, Hand.Y, ServePoint(Player).Z - 0.5 * TossSpeed * Lead);
	}

	void FMatch::CarryBall()
	{
		Ball = {};
		Ball.Position = Presentation(Server);
	}

	void FMatch::StepToss(FBallState& State, int32 Done) const
	{
		// Whole steps, so that looking ahead lets go of the ball at the very same one.
		const int32 Lead = FMath::RoundToInt(TossLead / TickSeconds);
		const double Step = BallSeconds(TickSeconds);
		if (Done < Lead)
		{
			State.Velocity = FVector(0., 0., TossSpeed * (Done + 0.5) / Lead);
			State.Position += State.Velocity * Step;
			return;
		}
		if (Done == Lead) State.Velocity = FVector(0., 0., TossSpeed);
		Fly(State, Step);
	}

	double FMatch::FlightRate(double Speed, double Pace)
	{
		const double Normal = 1.9 * FMath::Pow(FMath::Max(1., Speed), -.44);
		return FMath::Clamp(Normal * Pace / FMatchTuning::NormalPace, .25, 1.);
	}

	void FMatch::SetBallSpeed(double Share)
	{
		if (Phase != EPhase::Serve) return;
		Tuning.BallTimeScale = FMath::Clamp(Share, .2, 1.);
		Rate = FlightRate(TossPace, Tuning.BallTimeScale);
	}

	void FMatch::Enter(EPhase Next)
	{
		Phase = Next;
		PhaseTime = 0.;
		Replay = 0.;
		TossSteps = 0;
		bTossWanted = false;
		Bodies[0].Meeting = Bodies[1].Meeting = {};
		if (Next == EPhase::Serve)
		{
			Rate = FlightRate(TossPace, Tuning.BallTimeScale);
			bRivalService = false;
			ServiceDepth = 0.;
			ReturnSpin = 0.;
			PointReason = EPointReason::None;
			CarryBall();
			Hitter = Server;
			RallyLength = 0;
			Bodies[0].Plan = Bodies[1].Plan = {};
			RivalDelay = Random.FRandRange(0.5, 0.9);
		}
	}

	void FMatch::Rematch(int32 PointsToWin)
	{
		if (Phase != EPhase::GameOver) return;
		Tuning.PointsToWin = FMath::Max(1, PointsToWin);
		Score[0] = Score[1] = 0;
		Records[0] = Records[1] = {};
		Opponent.Reset();
		ExhibitionPlayer.Reset();
		Enter(EPhase::Serve);
	}

	void FMatch::Tick(const FPlayerInput& First, const FPlayerInput& Second)
	{
		FPlayerInput Rival;
		Rival.bMainPressed = (Phase == EPhase::Serve && ComputerPlays(Server) && PhaseTime > RivalDelay) ||
			(Tuning.bExhibition && Phase == EPhase::GameOver && PhaseTime > 8.);
		Rival.Swing = Reply.Swing;
		const FPlayerInput* Inputs[2] = { ComputerPlays(0) ? &Rival : &First, ComputerPlays(1) ? &Rival : &Second };
		PhaseTime += TickSeconds;
		if (Phase == EPhase::Serve && !bTossWanted)
		{
			if (ComputerPlays(Server) && !bRivalService)
			{
				Reply = Controller(Server).Serve(Random, Practising());
				bRivalService = true;
			}
			const FPlayerInput& Serving = *Inputs[Server];
			// Latch the position on the toss request. No steering in flight.
			if (ComputerPlays(Server)) ServiceDepth = Reply.Depth;
			else if (Serving.Pose.bTracked)
			{
				// Holding neutral keeps the feet where they are. Only a
				// translated hand sets a deeper or closer starting position.
				const double Load = FMath::SmoothStep(.31, .85, Serving.Pose.Draw) *
					FMath::SmoothStep(.025, .13, -Serving.Pose.Offset.X);
				const double Reach = FMath::SmoothStep(.05, .16, Serving.Pose.Offset.X);
				ServiceDepth = FMath::Lerp(ServiceDepth, Load - .62 * Reach, 1. - FMath::Exp(-9. * TickSeconds));
			}
			else ServiceDepth = FMath::Clamp(Serving.Depth, -1., 1.);
		}

		// Quicker feet are for both people or for neither.
		const double Fair = bComputer ? 1. : FMath::Min(First.Body.Weight, Second.Body.Weight);
		for (int32 P = 0; P < 2; ++P)
			Steer[P].Read(ComputerPlays(P) ? FBodyInput() : Inputs[P]->Body, Fair, Direction(P), Phase == EPhase::Rally && Hitter != P, TickSeconds);
		if (PreparingServe(Server) || WaitingForToss()) ServeSpot[Server] = Steer[Server].ServeSpot(ServeSpot[Server], TickSeconds);
		for (int32 P = 0; P < 2; ++P)
		{
			FPlayerBody& Body = Bodies[P];
			const FIntercept& Plan = Body.Plan;
			if (Inputs[P]->Swing.Id != SeenSwing[P])
			{
				SeenSwing[P] = Inputs[P]->Swing.Id;
				SwingAge[P] = FMath::Max(0., Inputs[P]->SwingAgeAtRead);
			}
			else SwingAge[P] += TickSeconds;
			if (ComputerPlays(P))
			{
				if (ReadingReturn(P) && Plan.bValid)
				{
					RivalDelay -= TickSeconds;
					if (RivalDelay <= 0.) ArrangeRival();
				}
			}
			else if (Plan.bValid && !Body.Meeting.bValid)
			{
				// Start with the incoming line. Allow a clear choice of rubber close
				// to the stroke without chasing every roll of the wrist.
				const double Face = Inputs[P]->Pose.Face.X;
				const double Until = Real(Plan.Time);
				const bool bLoaded = Inputs[P]->Pose.Draw > 0.12;
				const bool bTracking = Inputs[P]->Pose.bTracked;
				// On a deep cut the legs and playing shoulder turn together.
				// Read a clear face early enough to load on the correct wing.
				const double ReadWing = Plan.bUnderspin && Plan.bLeavesTable ? .72 : bTracking ? .52 : .35;
				if ((Until <= ReadWing || bLoaded) && (Inputs[P]->bSwinging || FMath::Abs(Face) > 0.48))
				{
					const bool bSide = Inputs[P]->bSwinging ? Inputs[P]->Swing.bForehand : Face > 0.;
					Body.bForehand = ChooseWing(P, Plan.Position, bSide, Until, WingEvidence(Face, bTracking));
				}
			}
			MoveBody(P, *Inputs[P]);
		}

		switch (Phase)
		{
		case EPhase::Serve:
		{
			CarryBall();
			const FVector Target = ServePoint(Server);
			if (Inputs[Server]->Pose.bTracked)
			{
				// A phone draw can change the setup right until the tap.
				// Let the free arm cover the last few centimetres as the
				// feet settle. The palm follows the ball through the lift.
				const FVector Reach(Target.X - Ball.Position.X, Target.Y - Ball.Position.Y, 0.);
				Ball.Position += Reach * (1. - FMath::SmoothStep(.02, .10, Reach.Size()));
			}
			// Swings made before the toss belong to nobody.
			for (int32 P = 0; P < 2; ++P)
				if (P != Server || (!bTossWanted && !Inputs[P]->bMainPressed))
					UsedSwing[P] = FMath::Max(UsedSwing[P], Inputs[P]->Swing.Id);
			// A tap that comes a moment early still counts.
			bTossWanted |= Inputs[Server]->bMainPressed;
			// The toss waits until the server has walked to the table.
			if (bTossWanted && PhaseTime > .380 && ((Target - Ball.Position).Size2D() < .021 || PhaseTime > 3.))
			{
				Phase = EPhase::Toss;
				PhaseTime = 0.;
				Emit(EMatchEvent::Toss, Server, Ball.Position);
				if (ComputerPlays(Server))
				{
					if (!bRivalService) Reply = Controller(Server).Serve(Random, Practising());
					const double Contact = .485 + .018 * ServiceDepth + Random.FRandRange(-.005, .005);
					Arrange(Server, Reply.Swing, TossLead + Real(Contact));
				}
			}
			return;
		}
		case EPhase::Toss:
		{
			const FBallState BeforeToss = Ball;
			if (!ComputerPlays(Server)) TrySwing(Server, *Inputs[Server]);
			UpdateSwing(Server, *Inputs[Server]);
			StepToss(Ball, TossSteps++);
			if (Approach(Server, BeforeToss, Ball, 0., BallSeconds(TickSeconds))) return;
			// Nobody swung. It falls back into the hand, with no penalty.
			if (!Bodies[Server].Meeting.bValid && Ball.Velocity.Z < 0. && Ball.Position.Z < 0.095) Enter(EPhase::Serve);
			return;
		}
		case EPhase::PointOver:
			Coast();
			if (PhaseTime > 1.6)
			{
				if (IsGamePointWon())
				{
					Emit(EMatchEvent::Game, PointWinner, Ball.Position);
					// The next server can walk into the corner while the camera is on the winner.
					Server = 1 - PointWinner;
					Enter(EPhase::GameOver);
				}
				else Enter(EPhase::Serve);
			}
			return;
		case EPhase::GameOver:
			Coast();
			if ((Inputs[0]->bMainPressed || (!bComputer && Inputs[1]->bMainPressed)) && PhaseTime > 1.)
			{
				Rematch(Tuning.PointsToWin);
			}
			return;
		case EPhase::Rally:
			break;
		}

		const double Step = BallSeconds(TickSeconds);
		if (Replay > 0.)
		{
			// A serve that touched the net still flies on for a moment before it is played again.
			Coast();
			if ((Replay -= TickSeconds) <= 0.) Enter(EPhase::Serve);
			return;
		}

		const int32 Receiver = 1 - Hitter;
		if (!ComputerPlays(Receiver)) TrySwing(Receiver, *Inputs[Receiver]);
		UpdateSwing(Receiver, *Inputs[Receiver]);

		const FBallState Before = Ball;
		FBallContacts Contacts;
		Advance(Ball, Step, &Contacts);
		SinceStrike += Step;
		FIntercept& Plan = Bodies[Receiver].Plan;
		Plan.Time -= Step;
		Plan.Opens -= Step;
		Plan.Closes -= Step;
		bool bReplan = false;
		// A blade can get there just before the second bounce, or just
		// after the first one. Only score surfaces the ball actually reached.
		FBallState Leg = Before;
		double Elapsed = 0.;
		for (const FBallContact& Contact : Contacts)
		{
			if (Approach(Receiver, Leg, Contact.Before(), Elapsed, Contact.Time)) return;
			Observe(Contact);
			if (Phase != EPhase::Rally || Replay > 0.) return;
			bReplan |= Contact.Surface == EBallSurface::Net;
			Leg = Contact.After();
			Elapsed = Contact.Time;
		}
		// A ball that has passed the end without a bounce cannot come
		// back into play by ricocheting off the receiver. Allow the full
		// radius for a clip of the top edge before calling it long.
		const double Depth = Ball.Position.X * Direction(Hitter);
		if (!FarBounces && Depth > HalfLength + BallRadius)
		{
			Award(Receiver, EPointReason::Long);
			return;
		}
		if (Approach(Receiver, Leg, Ball, Elapsed, Step)) return;
		if (HitBody(Receiver))
		{
			// A bounce followed by a body contact ends the point at once.
			// Without a bounce distinguish obstruction from an outgoing ball.
			if (Bodies[Receiver].Meeting.bValid) Emit(EMatchEvent::Whiff, Receiver, Ball.Position);
			if (FarBounces > 0) Award(Hitter, EPointReason::Body);
			else if (Before.Position.Z > 0. && FMath::Abs(Before.Position.Y) <= HalfWidth && Depth <= HalfLength)
				Award(Hitter, EPointReason::Obstruction);
			else Award(Receiver, FMath::Abs(Before.Position.Y) > HalfWidth ? EPointReason::Wide : EPointReason::Long);
			return;
		}
		if (bReplan)
		{
			Bodies[Receiver].Meeting = {};
			PlanReturn();
			if (ComputerPlays(Receiver)) BeginRead();
		}
		// Expiry alone is not a swing. Only a missed attempt gets a swish and haptic.
		if (Plan.bValid && Plan.Closes < 0.) Plan.bValid = false;
		if (SinceStrike > 6.) Award(FarBounces > 0 ? Hitter : Receiver, FarBounces > 0 ? Miss : EPointReason::Short);
	}

	void FMatch::Coast()
	{
		FBallContacts Contacts;
		Advance(Ball, BallSeconds(TickSeconds), &Contacts);
		for (int32 P = 0; P < 2; ++P) HitBody(P);
		for (const FBallContact& C : Contacts)
		{
			if (C.ApproachSpeed >= 0.6) BounceEvent(C, 0.);
		}
		// The slow clock is there to give a player time to reach the ball. Nobody is chasing this one,
		// so let it fall and roll away at the speed of a real ball.
		constexpr double WakeUp = .12;
		Rate += (1. - Rate) * (1. - FMath::Exp(-TickSeconds / WakeUp));
	}

	bool FMatch::Touches(int32 Player, const FVector& At, double Margin, FVector& On, double& Deep) const
	{
		// Both legs as one shape, then the hips and chest, leaning a little over the table, then the head. Arms are left out, because they move with the bat.
		const FVector2D Place = Bodies[Player].Position;
		const double Dir = Direction(Player);
		const FVector Feet(Place.X, Place.Y, FloorZ);
		const struct { FVector Low, High; double Radius; } Parts[] = {
			{ Feet + FVector(0., 0., 0.16), Feet + FVector(0., 0., 0.80), 0.15 },
			{ Feet + FVector(0.03 * Dir, 0., 0.90), Feet + FVector(0.16 * Dir, 0., 1.28), 0.17 },
			{ Feet + FVector(0.22 * Dir, 0., 1.50), Feet + FVector(0.22 * Dir, 0., 1.52), 0.12 } };
		Deep = -Margin;
		for (const auto& Part : Parts)
		{
			const FVector Near = FMath::ClosestPointOnSegment(At, Part.Low, Part.High);
			const double In = Part.Radius + BallRadius - FVector::Dist(At, Near);
			if (In <= Deep) continue;
			Deep = In;
			On = Near;
		}
		return Deep > -Margin;
	}

	bool FMatch::HitBody(int32 Player)
	{
		FVector On;
		double Deep;
		if (!Touches(Player, Ball.Position, 0., On, Deep)) return false;
		const FVector Normal = (Ball.Position - On).GetSafeNormal(UE_SMALL_NUMBER, FVector(Direction(Player), 0., 0.));
		const FPlayerBody& Body = Bodies[Player];
		// The body moves in real time and the ball in its own.
		const FVector Relative = Ball.Velocity - FVector(Body.Velocity.X, Body.Velocity.Y, 0.) * Real(1.);
		const double Into = -(Relative | Normal);
		if (Into <= 0.) return false;
		// Clothes and skin take most of the speed out of it.
		Ball.Position += Normal * Deep;
		Ball.Velocity += Normal * (1.35 * Into) - FVector::VectorPlaneProject(Relative, Normal) * 0.3;
		Ball.Spin *= 0.4;
		Emit(EMatchEvent::Body, Player, Ball.Position, Into);
		return true;
	}

	void FMatch::BounceEvent(const FBallContact& Contact, double Offset)
	{
		const EMatchEvent Kind = Contact.Surface == EBallSurface::Floor ? EMatchEvent::FloorBounce :
			Contact.Surface == EBallSurface::Net ? EMatchEvent::NetTouch : EMatchEvent::TableBounce;
		Events.Add({ Kind, Hitter, Contact.Position, Contact.ApproachSpeed, 0., Offset + Contact.Time, Contact.OutgoingSpin });
	}

	void FMatch::Observe(const FBallContact& Contact, double Offset)
	{
		const double Dir = Direction(Hitter);
		const int32 Receiver = 1 - Hitter;
		if (Contact.Surface == EBallSurface::Net)
		{
			BounceEvent(Contact, Offset);
			bTouchedNet = true;
			return;
		}
		if (Contact.Surface == EBallSurface::Floor)
		{
			BounceEvent(Contact, Offset);
			if (FarBounces > 0) Award(Hitter, Miss);
			else if (bTouchedNet && Dir * Contact.Position.X < BallRadius) Award(Receiver, EPointReason::Net);
			else Award(Receiver, FMath::Abs(Contact.Position.Y) > HalfWidth ? EPointReason::Wide : EPointReason::Short);
			return;
		}
		// A side face or the underside is out. A glancing hit on the top edge is good.
		if (Contact.Normal.Z < 0.3)
		{
			if (FarBounces) Award(Hitter, Miss);
			else Award(Receiver, FMath::Abs(Contact.Position.Y) > HalfWidth ? EPointReason::Wide : EPointReason::Short);
			return;
		}
		BounceEvent(Contact, Offset);
		if (Contact.Position.X * Dir < 0.)
		{
			++OwnBounces;
			if (FarBounces > 0) Award(Hitter, EPointReason::SpinBack);
			else if (!bServing || OwnBounces > 1) Award(Receiver, bTouchedNet ? EPointReason::Net :
				bServing ? EPointReason::ServiceFault : EPointReason::Short);
			return;
		}
		++FarBounces;
		if (bServing && OwnBounces == 0) { Award(Receiver, EPointReason::ServiceFault); return; }
		if (FarBounces == 1 && bServing && bTouchedNet)
		{
			Emit(EMatchEvent::Let, Hitter, Contact.Position);
			Replay = 0.9;
			Bodies[0].Plan = Bodies[1].Plan = {};
			Bodies[0].Meeting = Bodies[1].Meeting = {};
			return;
		}
		if (FarBounces == 1)
		{
			bServing = false;
			Records[Hitter].Fastest = FMath::Max(Records[Hitter].Fastest, LaunchSpeed);
			if (Practising() && Hitter == 0) Award(0, EPointReason::Unreturned);
		}
		if (FarBounces > 1) Award(Hitter, EPointReason::DoubleBounce);
	}

	void FMatch::Award(int32 Winner, EPointReason Reason)
	{
		if (Practising() && Winner == 0 && Hitter == 1)
		{
			// A faulty feed is a replay, never credit it as a successful receive.
			Replay = .9;
			Bodies[0].Plan = Bodies[1].Plan = {};
			Bodies[0].Meeting = Bodies[1].Meeting = {};
			return;
		}
		PointWinner = Winner;
		PointReason = Reason;
		++Records[Server].Served;
		Records[Server].WonOnServe += Winner == Server;
		Records[Hitter].Unreturned += Winner == Hitter;
		++Score[Winner];
		Emit(EMatchEvent::Point, Winner, Ball.Position);
		// Two serves each, then one each from deuce.
		const int32 Total = Score[0] + Score[1];
		if (!Practising() && (Total >= 2 * (Tuning.PointsToWin - 1) || Total % 2 == 0)) Server = 1 - Server;
		Bodies[0].Plan = Bodies[1].Plan = {};
		Enter(EPhase::PointOver);
	}
}
