#include "Match/Opponent.h"
#include "Match/Match.h"
#include "PhoneStroke.h"

namespace Rally
{
	namespace
	{
		// Weight only the strokes there is room to play. In particular,
		// height alone doesn't make a fast, dipping return a put-away.
		EStroke ChooseReturn(const FVector& At, double Pressure, double Seconds, bool bShort, bool bCut,
			double Top, ERivalLevel Level, ERivalStyle Style, double Choice)
		{
			const bool bCasual = Level == ERivalLevel::Casual;
			const bool bExpert = Level == ERivalLevel::Expert;
			const bool bAttack = Style == ERivalStyle::Attacker;
			const bool bBlock = Style == ERivalStyle::Blocker;
			const bool bDefend = Style == ERivalStyle::Defender;
			const double Rush = FMath::SmoothStep(.25, .94, Pressure);
			const double Set = FMath::SmoothStep(.095, .285, Seconds);
			const double Room = FMath::SmoothStep(Court::HalfLength - .02, Court::HalfLength + .37, FMath::Abs(At.X));
			const double High = FMath::SmoothStep(.33, .55, At.Z);
			const double Low = 1. - FMath::SmoothStep(.085, .24, At.Z);
			const double Attack = FMath::SmoothStep(.235, .39, Seconds) * (1. - FMath::SmoothStep(.17, .50, Pressure));
			const double Safe = 1. - FMath::SmoothStep(.12, .34, At.Z);
			const double Spin = FMath::SmoothStep(190., 475., Top);
			// A half-long ball can eventually leave the table yet still
			// be taken over it. Let the wrist play that ball. A cut that
			// has kicked forward at the bounce needs less lift.
			const double Short = bShort ? 1. : 1. - FMath::SmoothStep(Court::HalfLength - .19,
				Court::HalfLength + .055, FMath::Abs(At.X));
			const double Under = bCut ? 1. - .8 * FMath::SmoothStep(0., 160., Top) :
				1. - FMath::SmoothStep(-105., -15., Top);
			struct FOption { EStroke Stroke; double Weight; };
			const FOption Options[] = {
				{ EStroke::Smash, (bAttack ? 8. : bCasual || bDefend ? 2. : 4.8) * High * Attack * (1. - .7 * Under) },
				{ EStroke::Flick, Short * (bAttack ? 2.7 : bDefend ? .56 : bExpert ? 1.8 : bCasual ? .36 : .96) *
					Set * (1. - .75 * Rush) * (1. - Low) * (1. - High) },
				{ EStroke::Push, (bDefend || bCasual ? 1.5 : .9) * (Under + Short + .19 * Low) *
					Safe * (1. - Spin) * (1. - .85 * Rush * (1. - Short)) },
				{ EStroke::Loop, (bAttack ? 1.25 : bBlock ? .37 : .77) * (1. - Short) * Set *
					(1. - .93 * Rush) * (1. + 2.5 * Under) * (1. - High) },
				{ EStroke::Drive, (bAttack ? 1.46 : bDefend ? .62 : 1.) * (1. - .86 * Short) *
					(1. - .78 * Under) * (1. - .92 * Rush) * (1. - .62 * Low) * (1. - .57 * High) },
				{ EStroke::Block, (bBlock ? 2.4 : bAttack ? .72 : 1.) * (.09 + 1.55 * Rush + .58 * Spin) *
					(1. - .83 * Under) * (1. - .78 * Short) * (1. - .55 * Room) },
				{ EStroke::Chop, (bDefend ? 2.8 : bBlock ? .22 : .56) * Room *
					(.11 + .66 * Rush + .46 * Spin) * (1. - Under) * (1. - High) },
				{ EStroke::Lob, (bDefend ? .68 : .26) * Room * Rush * (1. - High) * (1. - Under) }
			};
			double Total = 0.;
			for (const FOption& Option : Options) Total += Option.Weight;
			double Remaining = Choice * Total;
			for (const FOption& Option : Options)
			{
				Remaining -= Option.Weight;
				if (Remaining < 0.) return Option.Stroke;
			}
			return EStroke::Block;
		}

		double PrepareTime(EStroke Kind)
		{
			switch (Kind)
			{
			case EStroke::Block: return .078;
			case EStroke::Push: return .102;
			case EStroke::Flick: return .116;
			case EStroke::Smash: return .224;
			case EStroke::Loop: return .171;
			default: return .138;
			}
		}
	}

	EStroke ReadReturn(const FBallState& Flight, const FVector& At, double Pressure, double Choice, ERivalLevel Level)
	{
		const double Top = TopSpin(Flight.Velocity, Flight.Spin);
		return ChooseReturn(At, Pressure, .32, FMath::Abs(At.X) < Court::HalfLength - .065, Top < -55., Top,
			Level, ERivalStyle::AllRound, Choice);
	}

	FVector StrokeMotion(EStroke Kind, double Yaw, double Effort)
	{
		// Speed at the rubber as a phone would read it, and how steeply it rises.
		double Speed = 4.6, Rise = .22;
		switch (Kind)
		{
		case EStroke::Push:  Speed = 2.4; Rise = -.28; break;
		case EStroke::Chop:  Speed = 4.2; Rise = -.62; break;
		case EStroke::Block: Speed = 1.4; Rise = .08; break;
		case EStroke::Flick: Speed = 3.8; Rise = .45; break;
		case EStroke::Smash: Speed = 8.6; Rise = -.05; break;
		case EStroke::Loop:  Speed = 5.6; Rise = .68; break;
		case EStroke::Lob:   Speed = 2.7; Rise = .95; break;
		default: break;
		}
		const double Level = Speed * FMath::Cos(Rise);
		return FVector(Level * FMath::Cos(Yaw), Level * FMath::Sin(Yaw), Speed * FMath::Sin(Rise)) * Effort;
	}

	FVector StrokeFace(EStroke Kind, double Yaw, double Slip)
	{
		double Tilt = -.12;
		switch (Kind)
		{
		case EStroke::Push:  Tilt = .38; break;
		case EStroke::Chop:  Tilt = .62; break;
		case EStroke::Block: Tilt = -.05; break;
		case EStroke::Flick: Tilt = 0.; break;
		case EStroke::Smash: Tilt = -.25; break;
		case EStroke::Loop:  Tilt = -.42; break;
		case EStroke::Lob:   Tilt = .85; break;
		default: break;
		}
		return DirectionAt(Yaw, Tilt + Slip, 1.);
	}

	FOpponent::FOpponent(ERivalLevel InLevel, ERivalStyle InStyle, double RunAcceleration)
		: Level(InLevel), Style(InStyle), Acceleration(RunAcceleration)
	{
		if (Level == ERivalLevel::Casual)
		{
			Speed = 2.04;
			Stretch = .355;
			Early = .115;
		}
		else if (Level == ERivalLevel::Expert)
		{
			Speed = 3.28;
			Stretch = .54;
			Early = .215;
		}
	}

	double FOpponent::Reaction(FRandomStream& Random) const
	{
		// Real time, independent of flight speed. The incoming shot
		// cannot cause an earlier response by carrying more pace.
		const double Centre = Level == ERivalLevel::Casual ? .246 : Level == ERivalLevel::Expert ? .178 : .207;
		return Centre + .035 * (Random.FRand() + Random.FRand() - 1.);
	}

	double FOpponent::RunRange(double Seconds) const
	{
		if (Acceleration <= 0.) return 0.;
		const double Travel = FMath::Max(0., Seconds - .063);
		const double Build = FMath::Min(Travel, Speed / Acceleration);
		return .5 * Acceleration * Build * Build + Speed * (Travel - Build);
	}

	FBotReply FOpponent::Return(const FIntercept& Ball, double LaunchSpeed, double Seconds, double Run, double OpponentY,
		bool bForehand, bool bServe, FRandomStream& Random, int32 Shots)
	{
		FBotReply Result;
		const bool bCasual = Level == ERivalLevel::Casual;
		const bool bExpert = Level == ERivalLevel::Expert;
		const FVector& At = Ball.Position;
		// The reaction has already happened. Reserve time to plant before
		// the strike, then compare the required travel with the available
		// acceleration, foot speed and arm extension.
		const double Range = RunRange(Seconds);
		const double Stretching = FMath::SmoothStep(.42, 1.06, Run / (Range + Stretch));
		const double Hurry = 1. - FMath::SmoothStep(.10, .34, Seconds);
		const double Fast = bExpert ? FMath::SmoothStep(5.75, 13.5, Ball.Velocity.Size()) :
			FMath::SmoothStep(4.4, 10.2, Ball.Velocity.Size());
		// A flat put-away can lose half its speed before reaching the
		// receiver. The first part of the flight still costs preparation.
		// Fast balls hurry an Expert less, here and above, or the strongest players would beat it too easily.
		const double Attack = bExpert ? FMath::SmoothStep(17., 29., LaunchSpeed) : FMath::SmoothStep(10.5, 20., LaunchSpeed);
		const double Pressure = 1. - (1. - .88 * Stretching) * (1. - .78 * Hurry) *
			(1. - .60 * Fast) * (1. - .62 * Attack);
		const double Top = TopSpin(Ball.Velocity, Ball.Spin);
		const EStroke Kind = ChooseReturn(At, Pressure, Seconds, !Ball.bLeavesTable, Ball.bUnderspin, Top,
			Level, Style, Random.FRand());

		// Aim from the position that can actually be reached. Under
		// pressure leave room on both sides of the line. Mix a ball at
		// the elbow with changes of direction and angles into space.
		const double Spread = (bExpert ? .61 : bCasual ? .35 : .52) * (1. - .24 * Pressure);
		const double Elbow = FMath::Clamp(OpponentY + .16, -Spread, Spread);
		const double Opposite = OpponentY < 0. ? Spread : -Spread;
		const double Cross = -FMath::Clamp(At.Y, -Spread, Spread);
		const double Pick = Random.FRand();
		const double Outside = bExpert ? .54 : bCasual ? .15 : .34;
		double Lane = Pick < Outside ? Opposite :
			Pick < Outside + .22 ? Elbow : Pick < Outside + .34 ? Cross :
			(LastLane < 0. ? Spread : -Spread) * Random.FRandRange(.32, 1.);
		Lane += Random.FRandRange(-.082, .082);
		LastLane = Lane;
		// The hand plays the same stroke a person would, through the same rubber and the same help.
		// What makes a level is how close it comes: the line, the face, the pace and the moment.
		const auto Bell = [&Random]() { return 2. * (Random.FRand() + Random.FRand() + Random.FRand() - 1.5); };
		// Nobody pushes the ball back for ever. As a rally goes on it swings harder, so somebody wins the point.
		// It does not miss more as well. Strong players have the longest rallies, so only they would gain.
		const double Eager = FMath::SmoothStep(5., 18., double(Shots));
		// Tuned together with Strength so that a beginner wins about 65, 50 and 35% of points against the three levels.
		// Expert is hard because of its pace, its aim and its reading of fast balls, not because it never errs. Fewer errors
		// here would cost a beginner far more than a strong player. Rally.Match.Rival checks the balance.
		const double Hands = bCasual ? 1.95 : bExpert ? 1.9 : 1.45;
		// Sideways error has its own size, because a ball sent wide by mistake is hard work for a beginner.
		const double Aim = bCasual ? 1.5 : bExpert ? .55 : 1.;
		const double Yaw = Phone::YawFor(-Lane, -At.Y) + Bell() * Aim * (.045 + .10 * Pressure);
		// The computer swings through the same curve as a phone, so it holds back a little.
		const double Strength = bCasual ? .76 : bExpert ? 1.08 : .92;
		const double Intent = Style == ERivalStyle::Attacker ? 1.085 : Style == ERivalStyle::Defender ? .90 : 1.;
		const double Effort = Strength * Intent * Random.FRandRange(.90, 1.09) * (1. - .22 * Pressure) * (1. + .2 * Eager);
		FSwing& Swing = Result.Swing;
		Swing.Intent = Kind;
		Swing.Velocity = StrokeMotion(Kind, Yaw, Effort);
		Swing.Face = StrokeFace(Kind, Yaw, Bell() * Hands * (.12 + .30 * Pressure)) * (bForehand ? 1. : -1.);
		Swing.bForehand = bForehand;
		Swing.bFinished = true;
		// Give ground for a cut or lob. Keep the short strokes in
		// front and take a compact block earlier against pace. An
		// attacker steps in while a defender prefers more space.
		const double Set = Kind == EStroke::Chop || Kind == EStroke::Lob ? .092 :
			Kind == EStroke::Loop && Ball.bUnderspin ? .074 :
			Kind == EStroke::Block ? -.036 - .038 * Fast :
			Kind == EStroke::Push || Kind == EStroke::Flick ? -.036 :
			Style == ERivalStyle::Attacker ? -.033 : Style == ERivalStyle::Defender ? .041 : 0.;
		const double Error = Bell() * Hands * (.030 + .085 * Pressure) * (bServe ? .67 : 1.);
		Result.In = FMath::Max(PrepareTime(Kind), Seconds + Set + Error);
		// One imperfect read of where the ball will be. A graze, a clean hit and a miss are all
		// outcomes of the same sweep. A block is the easiest way to get something on a fast ball.
		const double Reach = (.024 + .050 * Pressure) * (Kind == EStroke::Block ? .8 : 1.) * FMath::Sqrt(Hands);
		Result.Offset.X = Bell() * Reach;
		Result.Offset.Y = Bell() * Reach;
		return Result;
	}

	FBotReply FOpponent::Serve(FRandomStream& Random, bool bLongCut)
	{
		FBotReply Result;
		double Pace = Random.FRandRange(1.64, 2.92);
		bool bCut = Random.FRand() < .36;
		double Across = Random.FRandRange(-1.25, 1.25);
		if (bLongCut)
		{
			// Drive a low cut through the end line. Vary pressure and
			// placement using the same inputs as a regular serve.
			Pace = Random.FRandRange(3.19, 3.54);
			Across = Random.FRandRange(-.92, .44);
			bCut = true;
		}
		else if (Level == ERivalLevel::Casual)
		{
			Pace = FMath::Clamp(Pace, 1.90, 2.42);
			Across *= .45;
			bCut = false;
		}
		else if (Level == ERivalLevel::Expert)
		{
			// Short and long underspin demand different opening strokes.
			int32 Pick = Random.RandRange(0, 3);
			if (Pick == LastServe) Pick = (Pick + Random.RandRange(1, 3)) % 4;
			LastServe = Pick;
			Pace = Pick == 0 ? 1.46 : Pick == 1 ? 2.08 : 3.32;
			Across = (Across < 0. ? -1. : 1.) * (FMath::Abs(Across) * .56 + (Pick == 1 ? 2.0 : .90));
			bCut = Pick == 0 || Pick == 3 || (Pick == 1 && bCut);
		}
		else if (bCut && Pace > 2.28) Pace = 3.15;
		const double Brush = bLongCut ? Random.FRandRange(-1.62, -1.12) : Level == ERivalLevel::Expert ? -1.62 : -.94;
		Result.Swing.Velocity = FVector(Pace, Across, bCut ? Brush : .12);
		Result.Swing.Face = bCut ? FVector(0.6, 0., 0.8) : FVector::ForwardVector;
		Result.Swing.bBrush = bCut;
		Result.Swing.bFinished = true;
		Result.Depth = bLongCut ? Random.FRandRange(.46, .76) :
			bCut && Pace < 2.5 ? -.84 : FMath::Clamp((Pace - 2.15) * .90, -.4, 1.);
		return Result;
	}
}
