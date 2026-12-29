#include "ShotAssist.h"

namespace Rally
{
	using namespace Court;

	namespace
	{
		const double Lowest = FMath::DegreesToRadians(-50.);
		/** Depth grows with elevation up to about here, then falls again. */
		const double LongestArc = FMath::DegreesToRadians(38.);
		/** A drive has to have at least this much room between the net and the end line. */
		const double Room = FMath::DegreesToRadians(.5);
		/** The least of its pace a hard hit keeps from a ball that can be hit down or flat, and from one that has to be lifted first. */
		constexpr double HardestBrake = .65, LiftedBrake = .45;

		struct FLaunch
		{
			double Speed, Elevation, Heading;
			/** Extra topspin, rad/s. */
			double Dip = 0.;
		};

		FBallState Apply(const FBallState& Ball, double Direction, const FLaunch& Launch)
		{
			FBallState Result = Ball;
			const double Level = FMath::Cos(Launch.Elevation) * Launch.Speed;
			const FVector Along(Direction * FMath::Cos(Launch.Heading), FMath::Sin(Launch.Heading), 0.);
			Result.Velocity = Level * Along + FVector(0., 0., Launch.Speed * FMath::Sin(Launch.Elevation));
			Result.Spin += (FVector::UpVector ^ Along) * Launch.Dip;
			return Result;
		}

		/** The smallest value in the range for which Test holds. Test has to go from false to true once. */
		template <typename F>
		double FirstTrue(double From, double To, int32 Steps, F Test)
		{
			for (int32 I = 0; I < Steps; ++I)
			{
				const double Middle = .5 * (From + To);
				(Test(Middle) ? To : From) = Middle;
			}
			return To;
		}

		/** Below the table's surface the ball first has to get over the near end. */
		double ClearEnd(const FVector& At, double Direction, double Heading)
		{
			const double Behind = -Direction * At.X - HalfLength;
			if (Behind <= 0.) return Lowest;
			const double Run = Behind / FMath::Max(.10, FMath::Cos(Heading));
			const double Across = At.Y + Run * FMath::Sin(Heading);
			const double Height = At.Z + FMath::Max(0., FMath::Abs(Across) - HalfWidth);
			const double Range = FMath::Sqrt(Run * Run + Height * Height);
			const double Tangent = FMath::Asin(FMath::Min(1., BallRadius / Range)) - FMath::Atan2(Height, Run);
			return Tangent + .055 * FMath::SmoothStep(0., .19, Run);
		}

		/**
		 * The share of an error that remains after help, for an error of Size units. Half is
		 * forgiven at one unit, nearly all of it below two thirds, and almost none beyond two.
		 * Size * RemainingError(Size) always increases, and its slope never exceeds 49/24, so
		 * there is no point where swinging slightly harder suddenly loses the shot.
		 */
		double RemainingError(double Size)
		{
			const double Sixth = FMath::Cube(FMath::Square(Size));
			return Sixth / (1. + Sixth);
		}
	}

	double SoftArc(const FBallState& Ball, double Direction)
	{
		const double Run = FMath::Max(.15, -Direction * Ball.Position.X);
		const double Tape = FMath::Atan2(NetHeight + 2. * BallRadius - Ball.Position.Z, Run);
		return FMath::Clamp(Tape + FMath::DegreesToRadians(14.), FMath::DegreesToRadians(20.), LongestArc - .03);
	}

	FShotProbe ProbeShot(const FBallState& Launch, double Direction)
	{
		FShotProbe Result;
		FBallState Ball = Launch;
		for (int32 I = 0; I < 720; ++I)
		{
			const FVector Old = Ball.Position;
			Fly(Ball, 1. / 120.);
			const double From = Old.X * Direction, To = Ball.Position.X * Direction;
			if (From < 0. && To >= 0.)
			{
				Result.bReachesNet = true;
				Result.NetClearance = FMath::Lerp(Old.Z, Ball.Position.Z, -From / (To - From)) - BallRadius - NetHeight;
			}
			// A low lift can peak below the table. Stop on its first
			// descending sample even when it never crossed table height.
			if (Ball.Velocity.Z < 0. && Ball.Position.Z < BallRadius)
			{
				const double Alpha = Old.Z <= BallRadius ? 0. : (Old.Z - BallRadius) / (Old.Z - Ball.Position.Z);
				Result.Depth = FMath::Lerp(From, To, Alpha);
				Result.Across = FMath::Lerp(Old.Y, Ball.Position.Y, Alpha);
				break;
			}
		}
		if (!Result.bReachesNet) Result.NetClearance = FMath::Min(0., Result.Depth) - NetHeight;
		return Result;
	}

	FShotWindow FindWindow(const FBallState& Ball, double Direction, double Speed, double Heading, double Dip, const FAssistTuning& Tuning)
	{
		const auto Probe = [&](double Elevation) { return ProbeShot(Apply(Ball, Direction, { Speed, Elevation, Heading, Dip }), Direction); };
		const double Limit = HalfLength - Tuning.EndMargin;
		FShotWindow Window;
		const FShotProbe Far = Probe(LongestArc);
		// Too soft for this arc. Keep the edge moving so that a little more pace always helps.
		Window.Low = Far.NetClearance < Tuning.NetMargin ? LongestArc + Tuning.NetMargin - Far.NetClearance :
			FirstTrue(Lowest, LongestArc, 11, [&](double Angle) { return Probe(Angle).NetClearance >= Tuning.NetMargin; });
		Window.High = Far.Depth <= Limit ? LongestArc :
			FirstTrue(Lowest, LongestArc, 11, [&](double Angle) { return Probe(Angle).Depth >= Limit; });
		Window.Low = FMath::Max(Window.Low, ClearEnd(Ball.Position, Direction, Heading));
		return Window;
	}

	FBallState AssistShot(const FBallState& Struck, double Direction, const FAssistTuning& Tuning)
	{
		const double Speed = Struck.Velocity.Size();
		if (Speed < 0.05 || Tuning.HeadingLimit <= 0. || Tuning.SpeedLimit <= 0. || Tuning.ElevationLimit <= 0.) return Struck;
		const FLaunch Launch{ Speed, FMath::Asin(FMath::Clamp(Struck.Velocity.Z / Speed, -1., 1.)),
			FMath::Atan2(Struck.Velocity.Y, Struck.Velocity.X * Direction) };

		// Measured to the deepest good landing, where a diagonal shot is widest.
		const double Distance = FMath::Max(0.6, HalfLength - Tuning.EndMargin - Struck.Position.X * Direction);
		const double Side = HalfWidth - Tuning.SideMargin;
		FLaunch Good = Launch;
		Good.Heading = FMath::Clamp(Launch.Heading, FMath::Atan2(-Side - Struck.Position.Y, Distance), FMath::Atan2(Side - Struck.Position.Y, Distance));

		const auto Open = [&](double Pace, double Dip)
		{
			const FShotWindow W = FindWindow(Struck, Direction, Pace, Good.Heading, Dip, Tuning);
			return W.High - W.Low;
		};
		const double Arc = SoftArc(Struck, Direction);
		// Below the tape a ball has to go up before it can come down, and there is little room for that. Nobody hits those at
		// full pace. Close to the net there is no distance for a curve either, so spin is not the way to get them down.
		const double ToNet = FMath::Max(.15, -Direction * Struck.Position.X);
		const double Below = FMath::SmoothStep(-.03, .09, FMath::Atan2(NetHeight + 2. * BallRadius - Struck.Position.Z, ToNet));
		const double Brake = FMath::Lerp(HardestBrake, LiftedBrake, Below);
		// The curve belongs to the racket. Help can only sharpen a topspin that is already there. A cut keeps its
		// backspin and a flat hit stays flat, and both have to come down by pace and angle alone.
		const double Rolling = FMath::Max(0., TopSpin(Struck.Velocity, Struck.Spin));
		// Past the most that is useful it goes the other way. The best players reach about 180 turns a second, and a low ball
		// with more than 150 has less room at every speed, so a harder swing used to come out slower.
		const double Spare = Tuning.UsefulSpin - Rolling;
		const double MostDip = Spare < 0. ? Spare : FMath::Min(Spare,
			FMath::Min(Tuning.DipLimit, Tuning.DipShare * Rolling) * FMath::Lerp(.35, 1., FMath::SmoothStep(.6, 1.45, ToNet)));
		const auto Soft = [&](double Pace)
		{
			return ProbeShot(Apply(Struck, Direction, { Pace, Arc, Good.Heading }), Direction).NetClearance >= Tuning.NetMargin;
		};

		// The floor. A soft touch still has to reach the other side.
		if (!Soft(Speed)) Good.Speed = FirstTrue(Speed, FMath::Max(16., Speed), 12, Soft);
		// The top. Curve a hard hit down onto the table first. Take pace off only when no curve is enough.
		else if (Open(Speed, 0.) < Room)
		{
			const double Best = Open(Speed, MostDip);
			if (Best >= Room)
				Good.Dip = FirstTrue(0., MostDip, 9, [&](double Dip) { return Open(Speed, Dip) >= Room; });
			else
			{
				Good.Dip = MostDip;
				const double Easy = Speed + 2. - FirstTrue(2., Speed, 9, [&](double Less) { return Open(Speed + 2. - Less, MostDip) >= Room; });
				// A heavy spin can leave the easy pace a long way down. Only slow as far as room is short, and
				// never so much that a hard swing turns into a soft one. Past that it is simply overhit.
				Good.Speed = FMath::Max(FMath::Lerp(Speed, Easy, FMath::Clamp((Room - Best) / Room, 0., 1.)), Brake * Speed);
			}
		}
		const FShotWindow Window = FindWindow(Struck, Direction, Good.Speed, Good.Heading, Good.Dip, Tuning);
		// Bring a miss a little way inside the window, never exactly onto the line. The worse the miss, the nearer the
		// middle, so that the small share of the error that is left does not spill over the end.
		const double Middle = .5 * (Window.Low + Window.High);
		const double Width = FMath::Max(0., Window.High - Window.Low);
		const double Outside = FMath::Max(0., FMath::Abs(Launch.Elevation - Middle) - .35 * Width);
		const double Half = Width * FMath::Lerp(.35, 0., FMath::SmoothStep(0., FMath::DegreesToRadians(9.), Outside));
		Good.Elevation = FMath::Clamp(Launch.Elevation, Middle - Half, Middle + Half);

		// Past the longest arc more height lands shorter. Keep the angle there and settle the pace.
		const double Lob = FMath::SmoothStep(LongestArc - .22, LongestArc + .08, Launch.Elevation);
		if (Lob > 0.)
		{
			FLaunch High{ Speed, FMath::Min(Launch.Elevation, FMath::DegreesToRadians(68.)), Good.Heading };
			const auto Depth = [&](double Pace)
			{
				High.Speed = Pace;
				return ProbeShot(Apply(Struck, Direction, High), Direction).Depth;
			};
			const double Limit = HalfLength - Tuning.EndMargin;
			const double Shortest = .42;
			const double Now = Depth(Speed);
			const double Pace = Now < Shortest ? FirstTrue(Speed, 18., 13, [&](double V) { return Depth(V) >= Shortest; }) :
				Now > Limit ? FirstTrue(1., Speed, 13, [&](double V) { return Depth(V) >= Limit; }) : Speed;
			Good.Speed = FMath::Lerp(Good.Speed, Pace, Lob);
			Good.Elevation = FMath::Lerp(Good.Elevation, High.Elevation, Lob);
			Good.Dip *= 1. - Lob;
		}

		// Side spin bends flight even after the direction has been clamped. Correct only the excess.
		const FShotProbe Landing = ProbeShot(Apply(Struck, Direction, Good), Direction);
		if (Landing.bReachesNet && FMath::Abs(Landing.Across) > Side)
		{
			const double Run = FMath::Max(0.5, Landing.Depth - Struck.Position.X * Direction);
			Good.Heading -= FMath::Atan2(Landing.Across - FMath::Clamp(Landing.Across, -Side, Side), Run);
		}

		// Everything the shot needed counts toward one size. A little is free, a lot is the player's own.
		const double SpeedError = FMath::Loge(Speed / Good.Speed);
		const double ElevationError = Launch.Elevation - Good.Elevation;
		const double HeadingError = Launch.Heading - Good.Heading;
		// How far a high ball carries is hard to judge, so its pace is held to the gentler limit.
		const double PaceLimit = SpeedError < 0. ? Tuning.FloorLimit : FMath::Lerp(Tuning.SpeedLimit, Tuning.FloorLimit, Lob);
		const double Size = FMath::Sqrt(FMath::Square(Tuning.ContactError) +
			FMath::Square(SpeedError / PaceLimit) +
			FMath::Square(ElevationError / Tuning.ElevationLimit) + FMath::Square(HeadingError / Tuning.HeadingLimit) +
			FMath::Square(.25 * Good.Dip / Tuning.DipLimit));
		const double Keep = RemainingError(Size);
		return Apply(Struck, Direction, { Good.Speed * FMath::Exp(Keep * SpeedError), Good.Elevation + Keep * ElevationError,
			Good.Heading + Keep * HeadingError, Good.Dip * (1. - Keep) });
	}
}
