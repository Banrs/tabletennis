#include "PhoneStroke.h"

namespace Rally::Phone
{
	namespace
	{
		constexpr int32 Looks = 7;
		/** Widest aim at the far end in metres, how fast a turn gets there, and how much of the ball's own line stays. */
		constexpr double Widest = .78, Turning = 2., Straight = .30;
		/** The room between net and end line that a player is comfortable with, and the most the path turns to keep the ball in play. */
		constexpr double EasyWindow = .045, MostTurn = .9;
		/** The most of that which may go into brushing up the ball. More topspin than this has to come from the player's own swing.
		 * The hardest swings get a little more for each m/s of racket, or they would come out slower than softer ones. */
		constexpr double MostBrush = .30, BrushGain = .10, HardRacket = 14.;
		/** How far from the line of the shot the racket's path may go, sideways and downward, in radians. */
		constexpr double MostAcross = .65, SteepestCut = 1.15;
		/** A phone in a relaxed hand faces across the body, on either side. Only a turn away from that is meant. */
		constexpr double NaturalTurn = .36;
		/** Nobody turns a flat hit into a steeper brush than this, in radians. */
		constexpr double SteepBrush = .75;
		/** A brush still presses into the ball with this share of the speed. */
		constexpr double LeastPressure = .2;
		/** The most the player's own face raises or lowers the shot off an easy ball, in radians. Demand adds to it. */
		constexpr double OwnHeight = .14;
		/** The tilt away from the coach's face that does most of that. */
		constexpr double MostTilt = .6;

		/** Upward tilt of the rubber that is showing, in radians. Positive is open. */
		double OwnTilt(const FSwing& Swing)
		{
			return FMath::Asin(FMath::Clamp(Swing.bForehand ? Swing.Face.Z : -Swing.Face.Z, -1., 1.));
		}

		double Slope(const FSwing& Swing)
		{
			return Swing.Velocity.Z / FMath::Max(.35, Swing.Velocity.Size2D());
		}

		/** 1 for a cut: downward with an open face. A smash goes down too, with the face over the ball. */
		double Cut(const FSwing& Swing)
		{
			return (1. - FMath::SmoothStep(-.55, -.20, Slope(Swing))) * FMath::SmoothStep(-.10, .25, OwnTilt(Swing));
		}

		/** An open racket carried gently upward asks for a high ball. A hard one is still a hit. */
		double Loft(const FSwing& Swing)
		{
			return FMath::SmoothStep(.40, .80, OwnTilt(Swing)) * FMath::SmoothStep(.6, 1.4, Slope(Swing)) *
				(1. - FMath::SmoothStep(3., 5., Swing.Velocity.Size()));
		}

		/** The swing as it met the ball: all of its speed, along the line it had just before the arm began to wrap round. */
		FSwing AtBall(const FSwing& Swing)
		{
			FSwing Result = Swing;
			if (Swing.Line.IsNearlyZero()) return Result;
			Result.Velocity = Swing.Line * Swing.Velocity.Size();
			Result.Face = Swing.LineFace;
			return Result;
		}

		/** Keeps small angles and never passes the limit. */
		double Within(double Angle, double Limit) { return Limit * FMath::Tanh(Angle / Limit); }

		double Climb(const FVector& V) { return FMath::Atan2(V.Z, FMath::Max(.3, V.Size2D())); }

		/**
		 * The face that sends this ball off at a heading and elevation with this racket velocity.
		 * Between the two grazes, fully closed and fully open, the ball climbs as the face opens. Take
		 * the face where it gets there. A brush too steep for it settles on the nearest thing.
		 */
		FVector FaceToward(const FBallState& Ball, const FVector& Racket, double Heading, double Elevation, double Direction)
		{
			const FVector U = Racket - Ball.Velocity;
			const double Solid = LeastPressure * U.Size();
			double Around = Heading, Tilt = 0.;
			for (int32 Pass = 0; Pass < 3; ++Pass)
			{
				const auto Leaves = [&](double T, FVector& Out)
				{
					const FVector Face = DirectionAt(Around, T, Direction);
					if ((U | Face) < Solid) return false;
					FBallState Trial = Ball;
					if (!StrikeWithRubber(Trial, Face, Racket)) return false;
					Out = Trial.Velocity;
					return true;
				};
				constexpr double Step = .16;
				double Below = 0., Best = TNumericLimits<double>::Max();
				bool bBelow = false;
				FVector Out;
				Tilt = Climb(U);
				for (double T = -1.44; T <= 1.44; T += Step)
				{
					if (!Leaves(T, Out)) { if (bBelow) break; continue; }
					const double Miss = Climb(Out) - Elevation;
					if (Miss >= 0. && bBelow)
					{
						double High = T;
						for (int32 I = 0; I < 9; ++I)
						{
							const double Middle = .5 * (Below + High);
							(Leaves(Middle, Out) && Climb(Out) < Elevation ? Below : High) = Middle;
						}
						Tilt = High;
						break;
					}
					if (FMath::Abs(Miss) < Best) { Best = FMath::Abs(Miss); Tilt = T; }
					// A fully closed graze follows the brush upward. It comes down as the face presses in.
					if (Miss >= 0.) continue;
					bBelow = true;
					Below = T;
				}
				if (!Leaves(Tilt, Out)) break;
				Around += .7 * (Heading - FMath::Atan2(Out.Y, FMath::Max(.3, Direction * Out.X)));
				Around = FMath::Clamp(Around, Heading - .9, Heading + .9);
			}
			return DirectionAt(Around, Tilt, Direction);
		}

		/** For the stance, the animation and the scoreboard only. */
		EStroke Name(const FSwing& Swing, const FVector& Bat, const FVector& Ball)
		{
			const double Rise = Slope(Swing);
			const double Speed = Bat.Size();
			const bool bShort = FMath::Abs(Ball.X) < Court::HalfLength - .04;
			if (Loft(Swing) > .4 && !bShort) return EStroke::Lob;
			if (Rise < -.35 && (OwnTilt(Swing) > -.1 || Swing.Velocity.X < 3.)) return !bShort && -Bat.Z > 2.5 ? EStroke::Chop : EStroke::Push;
			if (Ball.Z > .30 && Speed > 10. && Rise < .45) return EStroke::Smash;
			if (Speed > 2. && bShort && Ball.Z < .33 && Rise > .15) return EStroke::Flick;
			if (Speed > 2. && Rise > .5) return EStroke::Loop;
			return Speed < 4.5 ? EStroke::Block : EStroke::Drive;
		}
	}

	double RacketSpeed(double Hand)
	{
		// A phone reads low on every real swing, not only on the hardest. It is held in the palm, so the wrist
		// turns it about its own middle, where a racket is a lever with the rubber a hand's length outside
		// the grip. It has no handle, nobody wants to let go of it, and there is no ball to swing through.
		// Two ends hold the curve. An ordinary swing of 4 to 5 m/s loops the ball at about 10 m/s with 60 turns
		// a second, which is what amateurs were measured at. The hardest recorded phone smash, 12 m/s, comes out
		// near the 20 m/s and more of good players with a real racket. The line between them is a choice.
		// No study compares the two swings. The bend at the top is where the fastest real arms are.
		constexpr double Fastest = 34.;
		// A gentle push is mostly arm and body, which a phone hardly feels. It gets a little more behind it.
		const double Own = FMath::Max(0., Hand);
		const double Speed = .62 * FMath::Pow(Own, 1.5) + 1.6 * Own * FMath::Exp(-Own);
		return Speed / FMath::Pow(1. + FMath::Pow(Speed / Fastest, 4.), .25);
	}

	FVector Racket(const FSwing& Swing)
	{
		const double Hand = Swing.Velocity.Size();
		if (Hand < .01) return FVector::ZeroVector;
		// Nobody chops as hard as they smash. A cut is a controlled stroke with a soft hand.
		constexpr double FastestCut = 10.;
		const double Speed = RacketSpeed(Hand);
		const double Soft = Speed / FMath::Sqrt(1. + FMath::Square(Speed / FastestCut));
		return Swing.Velocity * (FMath::Lerp(Speed, Soft, Cut(Swing)) / Hand);
	}

	double AimAcross(const FSwing& Measured, double From, double Timing)
	{
		const FSwing Swing = AtBall(Measured);
		const double Side = Swing.bForehand ? 1. : -1.;
		const FVector Rubber = Swing.Face * Side;
		const double Path = FMath::Atan2(Swing.Velocity.Y, FMath::Max(.45, Swing.Velocity.X));
		// The path was read before the wrist came over, so it says the most. Computer players and the keyboard hold nothing.
		const double Face = Swing.Line.IsNearlyZero() ? FMath::Atan2(Rubber.Y, FMath::Max(.35, Rubber.X)) : Rubber.Y + Side * NaturalTurn;
		const double Yaw = FMath::Lerp(Face, Path, .6);
		// An early hit pulls the ball across the body. A late one leaves it behind.
		const double Pull = .18 * Side * Timing;
		return Widest * FMath::Tanh(Turning * (Yaw + Pull)) + Straight * From;
	}

	double YawFor(double Across, double From)
	{
		const double Share = FMath::Clamp((Across - Straight * From) / Widest, -.95, .95);
		return .5 * FMath::Loge((1. + Share) / (1. - Share)) / Turning;
	}

	double Demand(const FBallState& Incoming)
	{
		return 1. - (1. - FMath::SmoothStep(9., 15., Incoming.Velocity.Size())) *
			(1. - .7 * FMath::SmoothStep(200., 700., Incoming.Spin.Size()));
	}

	FStrokePath Plan(const FBallState& Incoming, const FSwing& Measured, double Direction, double Timing)
	{
		const FSwing Swing = AtBall(Measured);
		FStrokePath Path;
		const FVector Bat = Racket(Swing);
		Path.bForehand = Swing.bForehand;
		Path.Velocity = Bat * FVector(Direction, Direction, 1.);
		Path.Kind = Swing.Intent == EStroke::Auto || Swing.Intent == EStroke::Loop ? Name(Swing, Bat, Incoming.Position) : Swing.Intent;

		// The coach's shot. Aim where the player is aiming, over the net and onto the table at
		// whatever pace and spin this swing gives. A few looks are enough to agree on both.
		const FVector& From = Incoming.Position;
		const double Target = Direction * AimAcross(Swing, Direction * From.Y, Timing);
		const double High = Loft(Swing);
		Path.Aim = FMath::Atan2(Target - From.Y, FMath::Max(.5, 1. - Direction * From.X));
		double Heading = Path.Aim;
		// A racket that only goes across or down cannot send a ball anywhere. Someone holding a real one leans into it, so the
		// path turns toward the shot. The rest of the angle stays as spin, and all of the speed stays.
		const double Own = FMath::Atan2(Bat.Z, FMath::Max(.05, Bat.Size2D()));
		const double Rise = Own < 0. ? Within(Own, SteepestCut) : Own;
		const double Sideways = FMath::UnwindRadians(FMath::Atan2(Path.Velocity.Y, FMath::Max(.05, Direction * Path.Velocity.X)) - Heading);
		const FVector Level = DirectionAt(Heading + Within(Sideways, MostAcross), 0., Direction);
		const double Lift = (1. - Cut(Swing)) * (1. - High);
		const double Brushing = MostBrush + BrushGain * FMath::Max(0., Bat.Size() - HardRacket);
		double Elevation = .08, Turn = 0.;
		FVector Normal(Direction, 0., 0.);
		for (int32 I = 0; I < Looks; ++I)
		{
			Path.Velocity = Bat.Size() * (Level * FMath::Cos(Rise + Turn) + FVector::UpVector * FMath::Sin(Rise + Turn));
			Normal = FaceToward(Incoming, Path.Velocity, Heading, Elevation, Direction);
			FBallState Trial = Incoming;
			if (I == Looks - 1 || !StrikeWithRubber(Trial, Normal, Path.Velocity)) break;
			const FShotWindow Window = FindWindow(Trial, Direction, Trial.Velocity.Size(), Heading);
			const double Room = Window.High - Window.Low;
			Elevation = FMath::Lerp(FMath::Min(Window.Low + .45 * Room, SoftArc(Incoming, Direction) + .03), .95, High);
			// Hit this hard and this low, a flat ball cannot land. Players turn the extra speed into
			// spin by brushing across the ball. On a high ball there is room to hit flat. Only some of it is
			// done for them, so a level swing stays flatter than a rising one and gives up pace instead.
			const double Steep = FMath::SmoothStep(.5 * SteepBrush, SteepBrush, Rise + Turn);
			const double Brush = FMath::Min(Lift * (1. - Steep) * 2.5 * FMath::Clamp(EasyWindow - Room, 0., .1), FMath::Max(0., Brushing - Turn));
			// The steepest brushes leave no face that keeps the ball down, or gets it up. Players
			// flatten the swing a little. All of the speed stays.
			const double Flatten = .9 * (Elevation - Climb(Trial.Velocity));
			Turn = FMath::Clamp(Turn + Brush + Flatten, -MostTurn, MostTurn);
			// Allow for the curve of side spin.
			const FShotProbe Probe = ProbeShot(Trial, Direction);
			if (I == 2 && Probe.bReachesNet && Probe.Depth > .2)
				Heading += .7 * FMath::Clamp(FMath::Atan2(Target - Probe.Across, FMath::Max(.5, Probe.Depth - Direction * From.X)), -.3, .3);
		}

		// The player's own face pulls it away from there. Measured in where the ball goes, because the
		// same few degrees do little to a flat hit and far too much to a fine brush.
		const double Coach = FMath::Asin(FMath::Clamp(Normal.Z, -1., 1.));
		const double Pull = OwnHeight * (1. + .9 * Demand(Incoming)) * FMath::Tanh((OwnTilt(Swing) - Coach) / MostTilt);
		const FVector Face = FaceToward(Incoming, Path.Velocity, Heading, Elevation + Pull, Direction);
		PlaceBlade(Path, Incoming, Face, Direction, Timing, FMath::Atan(Slope(Swing)), Bat.Size());
		return Path;
	}
}
