#pragma once

#include "Match/BodySteer.h"
#include "Match/Opponent.h"
#include "StrokePath.h"
#include "ShotAssist.h"

namespace Rally
{
	enum class EPhase : uint8 { Serve, Toss, Rally, PointOver, GameOver };
	enum class EMatchEvent : uint8 { Toss, Strike, TableBounce, NetTouch, FloorBounce, Whiff, Point, Let, Game, Contact, Body };
	enum class EPointReason : uint8
	{
		None, Unreturned, Missed, Early, Late, Body, DoubleBounce, SpinBack, Obstruction,
		Net, Short, Long, Wide, ServiceFault
	};

	struct FGameRecord
	{
		int32 Served = 0, WonOnServe = 0, Unreturned = 0;
		/** Fastest legal shot off the blade in metres per ball second. */
		double Fastest = 0.;
	};

	/** Contact and Strike happen together: how hard the bat meets the ball, and then the ball with its new speed. Body is the ball running into a player. */
	struct FMatchEvent
	{
		EMatchEvent Kind = EMatchEvent::Strike;
		/** Who struck, missed or won. Unused for bounces. */
		int32 Player = 0;
		FVector Position = FVector::ZeroVector;
		/** Closing speed in m/s for impacts. */
		double Strength = 0.;
		/** Speed across the rubber in m/s. Kept separate from normal impact speed. */
		double Slip = 0.;
		/** A change of flight at the ball centre, in ball seconds from
		 * tick start. Other events leave the interpolation path alone. */
		double FlightTime = -1.;
		FVector SpinAfter = FVector::ZeroVector;
	};

	/** One player's controls for this tick, already in that player's own axes: X is toward the net. */
	struct FPlayerInput
	{
		FSwing Swing;
		/** Estimated time already spent detecting and delivering this stroke, in real seconds. */
		double SwingAgeAtRead = 0.;
		bool bSwinging = false;
		/** The hand itself, before adding the rotation of the blade, m/s. */
		FVector HandVelocity = FVector::ZeroVector;
		/** How fast the racket is turning, rad/s. */
		double TurnRate = 0.;
		FPaddlePose Pose;
		bool bMainPressed = false;
		/** Negative steps in, positive gives the ball room. */
		double Depth = 0.;
		/** The player's own steps, when a camera sees them. */
		FBodyInput Body;
	};

	/** Where and when a player will meet the ball. Times are seconds of ball time from now. */
	struct FIntercept
	{
		bool bValid = false;
		FVector Position = FVector::ZeroVector;
		FVector Velocity = FVector::ZeroVector;
		FVector Spin = FVector::ZeroVector;
		double Time = 0.;
		double Opens = 0., Closes = 0.;
		bool bUnderspin = false;
		bool bLeavesTable = false;
		/** A short, turning bounce that needs an approach around the corner. */
		bool bFromSide = false;
	};

	/**
	 * Where and when a swing already under way will meet the ball. The ball never waits for it: it flies on,
	 * and the body has until then to bring the bat there.
	 */
	struct FMeeting
	{
		bool bValid = false;
		/** Outside the assist window. The player swings through their own lane and can still clip the ball. */
		bool bFreeSwing = false;
		/** Fraction of the reach available to adjust the swing from guard. */
		double Guidance = 1.;
		bool bForehand = true;
		/** Counts up, so the animation can tell one meeting from the next. */
		int32 Id = 0;
		FVector Position = FVector::ZeroVector, Normal = FVector::ForwardVector;
		/** Real seconds from now. */
		double In = 0.;
		/** Final approach has been predicted from the frozen path. */
		bool bCommitted = false;
		double Timing = 0.;
	};

	struct FMatchTuning
	{
		/** The pace setting. NormalPace is the game as designed, more is quicker. See FlightRate. */
		double BallTimeScale = NormalPace;
		static constexpr double NormalPace = .62;
		int32 PointsToWin = 7;
		/** Ball seconds either side of the ideal moment in which a swing connects. */
		double TimingWindow = 0.20;
		/** Anything slower, in m/s from the phone, is a gentle push: it blocks a ball that has arrived and does nothing else. */
		double RealSwing = 0.7;
		/** Real seconds from the start of a swing until the bat meets the ball, about when a swing is fastest. */
		double SwingLead = 0.112;
		/** Real seconds a swing may come before the ball can be hit at all, and still wait for it. */
		double SwingMemory = 0.36;
		double RunSpeed = 3.4, RunAcceleration = 10.;
		/** How far the hand can be from its ideal place and still reach the ball. */
		double Reach = 0.55;
		ERivalLevel Rival = ERivalLevel::Club;
		ERivalStyle Style = ERivalStyle::AllRound;
		/** Repeated long cut serves. Each legal receive ends one attempt. */
		bool bBackspinPractice = false;
		/** Two opponents play the title match through the same controls as the solo rival. */
		bool bExhibition = false;
	};

	struct FPlayerBody
	{
		/** The stroke being prepared, or the one just played. */
		EStroke Stroke = EStroke::Drive;
		/** Floor position, in court axes. */
		FVector2D Position = FVector2D::ZeroVector, Velocity = FVector2D::ZeroVector;
		FVector2D Plant = FVector2D::ZeroVector;
		/** Intended landing centre before smoothing the pelvis motion. Court metres. */
		FVector2D Destination = FVector2D::ZeroVector;
		/** Sustained draw during this receive. A wrist twitch cannot move a foot. */
		double DrawTime = 0., SetBack = 0.;
		bool bOpening = false;
		bool bForehand = true;
		FIntercept Plan;
		FMeeting Meeting;
		/** Retained through follow-through for the animation graph and contact diagnostics. */
		FStrokePath Path;
		/** Last strike, for animation. */
		FVector StrikePoint = FVector::ZeroVector, StrikeNormal = FVector::ForwardVector, StrikeVelocity = FVector::ZeroVector;
		/** How badly the last stroke left the player standing, 0 to 1, as it happened. Feet recover from it, the ball is not touched. */
		double Strain = 0.;
		/** Where the player stood when the other one hit the ball now coming. Says which wing that ball belongs to. */
		FVector2D Stood = FVector2D::ZeroVector;
		double SinceStrike = 100.;
		/** Help the last strike had already spent on getting to the ball. */
		double StrikeError = 0.;
		/** Share of its speed the last swing had already lost when the ball came, 0 to 1. */
		double Spent = 0.;
		/** Device timestamp of the sample that powered the last stroke. */
		double StrikePeakTime = 0.;
		double Timing = 0.;
	};

	class TABLETENNIS_API FMatch
	{
	public:
		static constexpr double TickSeconds = 1. / 240.;
		/** The hand rises for this long before the ball leaves it. */
		static constexpr double TossLead = 0.175;
		/** Ball seconds in the air before a typical serve makes contact. */
		static constexpr double TossFlight = 0.47;

		explicit FMatch(int32 Seed, bool bRivalIsComputer = true, const FMatchTuning& InTuning = {});
		/** Advances one fixed step of real time. */
		void Tick(const FPlayerInput& First, const FPlayerInput& Second);
		/** How long some ball time takes on the clock. */
		double Real(double BallSeconds) const { return BallSeconds / Rate; }
		/** Earliest playable service contact in seconds from release. */
		double EarliestBrush() const { return Real(.428 + .019 * ServiceDepth); }
		/**
		 * Share of real time at which a ball leaving a bat at this speed flies. The flight itself is real.
		 * Nobody at home can react to a real one, so quick balls are shown slower. A soft ball is close to
		 * real time, or it would float. Fixed at the hit, so a flight never speeds up or slows down, and
		 * a harder hit always looks faster and arrives sooner.
		 */
		static double FlightRate(double Speed, double Pace);
		/** Changes the pace setting. Only between points. */
		void SetBallSpeed(double Share);
		/** No changing tactics or reach after the server starts the toss. */
		void SetRival(ERivalLevel Level) { SetRival(Level, Tuning.Style); }
		void SetRival(ERivalLevel Level, ERivalStyle Style);
		ERivalLevel RivalLevel() const { return Tuning.Rival; }
		ERivalStyle RivalStyle() const { return Tuning.Style; }
		bool ComputerPlays(int32 Player) const { return bComputer && (Player == 1 || Tuning.bExhibition); }
		bool ReadingReturn(int32 Player) const
		{
			return ComputerPlays(Player) && Phase == EPhase::Rally && Hitter != Player && RivalDelay > 0.;
		}
		/** A flight can be forecast before the receiver has read it. */
		bool HasRead(int32 Player) const { return Bodies[Player].Plan.bValid && !ReadingReturn(Player); }
		/** The computer plays the far side until a second person takes it. */
		void SetComputer(bool bPlays);
		/** Keep the players on their feet. The previous loser is already in service position. */
		void Rematch(int32 PointsToWin);
		void ChangeControls(int32 Player, bool bKeepStroke = false);
		/** Ball centre over the server's open hand, also available during the walk to serve. */
		FVector Presentation(int32 Player) const;
		int32 TargetScore() const { return Tuning.PointsToWin; }
		bool HasLet() const { return Replay > 0.; }
		bool WaitingForToss() const { return Phase == EPhase::Serve && !bTossWanted; }
		bool Practising() const { return Tuning.bBackspinPractice && bComputer; }
		bool IsGamePointWon() const
		{
			return !Practising() && FMath::Max(Score[0], Score[1]) >= Tuning.PointsToWin && FMath::Abs(Score[0] - Score[1]) >= 2;
		}
		bool PreparingServe(int32 Player) const
		{
			if (Player != Server) return false;
			if (Phase == EPhase::GameOver) return PhaseTime > 0.20;
			return Phase == EPhase::PointOver && PhaseTime > 0.85 && !IsGamePointWon();
		}
		/** In ball seconds. Flight remains independent of the real-time motion clock. */
		double BallSeconds(double Seconds) const { return Seconds * Rate; }
		/** What this player's own steps are doing for the feet. */
		const FBodySteer& Steering(int32 Player) const { return Steer[Player]; }
		TArray<FMatchEvent> TakeEvents() { return MoveTemp(Events); }

		/** +1 for the player at the -X end, who hits toward +X. */
		static double Direction(int32 Player) { return Player == 0 ? 1. : -1.; }

		EPhase Phase = EPhase::Serve;
		FBallState Ball;
		FPlayerBody Bodies[2];
		int32 Score[2] = {};
		int32 Server = 0;
		int32 Hitter = 0;
		int32 RallyLength = 0;
		int32 PointWinner = 0;
		EPointReason PointReason = EPointReason::None;
		FGameRecord Records[2];
		double PhaseTime = 0.;
		/** How fast the ball left the last racket, in m/s. The ball on screen is slower. */
		double LaunchSpeed = 0.;
		/** Backspin practice only. Signed topspin in revolutions per second immediately off the receiver's rubber. */
		double ReturnSpin = 0.;

	private:
		FOpponent& Controller(int32 Player) { return Player == 1 ? Opponent : ExhibitionPlayer; }
		FVector ServePoint(int32 Player) const;
		FVector2D ServeRecovery(int32 Player) const;
		/** Puts the ball in the server's palm, low enough to be lifted into the toss. */
		void CarryBall();
		void Enter(EPhase Next);
		void PlanReturn();
		void SetGuard(int32 Receiver);
		void MoveBody(int32 Player, const FPlayerInput& Input);
		/** How surely the hand shows the wing it wants, 0 to 1. Face is how far a sensor's rubber points at the net. Keys are always sure. */
		static double WingEvidence(double Face, bool bSensor) { return bSensor ? FMath::SmoothStep(.12, .64, FMath::Abs(Face)) : 1.; }
		bool ChooseWing(int32 Player, const FVector& At, bool bPreferred, double Time, double Evidence) const;
		/** Starts a swing toward the ball if this player has just begun one. */
		void TrySwing(int32 Player, const FPlayerInput& Input);
		void TrackReturn(int32 Player, const FPlayerInput& Input);
		void Arrange(int32 Player, const FSwing& Swing, double In, bool bSensor = false, double Guidance = 1.);
		void PrepareBlade(int32 Player);
		void BeginRead();
		void ArrangeRival();
		void UpdateSwing(int32 Player, const FPlayerInput& Input);
		void PredictContact(int32 Player);
		/** Test one uninterrupted leg of this tick, in ball seconds from tick start. */
		bool Approach(int32 Player, const FBallState& Before, const FBallState& After, double Begin, double End);
		bool Strike(int32 Player, const FBladeHit& Impact, const FBallState& Touch, double Remaining);
		/** The hand speeds the ball up and lets it go. Done is the number of steps since the toss began. */
		void StepToss(FBallState& State, int32 Done) const;

		/** The ball flies on when nothing depends on it any more. */
		void Coast();
		/** Bounces the ball off a player it has run into. True if it did. */
		bool HitBody(int32 Player);
		/** Where a ball at this place presses on the player, and how deep. False if it is clear of them by more than Margin. */
		bool Touches(int32 Player, const FVector& At, double Margin, FVector& On, double& Deep) const;
		void Observe(const FBallContact& Contact, double Offset = 0.);
		void BounceEvent(const FBallContact& Contact, double Offset);
		/** The point does not count. The ball flies on for a moment before it is served again. */
		void PlayAgain();
		void Award(int32 Winner, EPointReason Reason);
		void Emit(EMatchEvent Kind, int32 Player, const FVector& Position, double Strength = 0.) { Events.Add({ Kind, Player, Position, Strength }); }

		FMatchTuning Tuning;
		/** Ball seconds per real second for this flight. */
		double Rate = .7;
		FRandomStream Random;
		bool bComputer = true;
		TArray<FMatchEvent> Events;
		FSwing StrikeSwing[2];
		struct FPhonePlan
		{
			int32 Meeting = 0;
			double Sample = -1.;
			FVector At = FVector::ZeroVector;
			FStrokePath Path;
		};
		FPhonePlan PhonePlan[2];
		FBallState Incoming[2];
		int32 Meetings = 0;
		int32 UsedSwing[2] = {};
		int32 SeenSwing[2] = {};
		double SwingAge[2] = { 10., 10. };
		bool bTossWanted = false, bServing = false, bTouchedNet = false;
		EPointReason Miss = EPointReason::Unreturned;
		int32 OwnBounces = 0, FarBounces = 0;
		double SinceStrike = 0.;
		int32 TossSteps = 0;
		double ServiceDepth = 0.;
		bool bRivalService = false;
		/** Time left of a serve that has to be played again. */
		double Replay = 0.;
		bool bSensorSwing[2] = {};
		FBodySteer Steer[2];
		/** Metres to each player's own right of the middle. Follows them until they tap for the toss. */
		double ServeSpot[2] = { FBodySteer::ServeUsual, FBodySteer::ServeUsual };
		FOpponent Opponent, ExhibitionPlayer;
		// Only the server or the current receiver has a pending shot.
		FBotReply Reply;
		double RivalDelay = 0.;
	};
}
