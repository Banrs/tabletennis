#include "Async/ParallelFor.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"
#include "Misc/Crc.h"
#include "Match/Positioning.h"
#include "Tests/StepPerson.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace Rally;

namespace
{
	constexpr auto TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;

	enum class EFeet { Off, Still, Right, Late, Wrong, Random, Back, In, KeyBack };
	const TCHAR* FeetName(EFeet Feet)
	{
		static const TCHAR* Names[] = { TEXT("camera off"), TEXT("standing still"), TEXT("steps to the ball"), TEXT("steps late"), TEXT("steps the wrong way"),
			TEXT("steps at random"), TEXT("stands back"), TEXT("stands in"), TEXT("key held back") };
		return Names[int32(Feet)];
	}

	/** Somebody's own feet in a living room. A full step is 45 cm. They need time to see the ball, and the camera needs time to see them. */
	struct FRoom
	{
		EFeet Feet = EFeet::Off;
		int32 Me = 0;
		double Reaction = .24, Delay = .07;
		FRandomStream Random{ 77 };
		FBodyInput Body;
		TArray<FVector2D> Seen;
		FVector2D At = FVector2D::ZeroVector, Speed = FVector2D::ZeroVector, Goal = FVector2D::ZeroVector;
		int32 Planned = -1;
		double Luck = 0.;
		/** What W and S would give. */
		double Keys = 0.;

		const FBodyInput& Step(const FMatch& Match)
		{
			Keys = Feet == EFeet::KeyBack ? 1. : 0.;
			if (Feet == EFeet::Off || Feet == EFeet::KeyBack) return Body;
			const FPlayerBody& Mine = Match.Bodies[Me];
			const double Dir = FMatch::Direction(Me);
			const bool bComing = Match.Phase == EPhase::Rally && Match.Hitter != Me && Mine.Plan.bValid;
			if (!bComing) { Goal = FVector2D::ZeroVector; Planned = -1; }
			else if (Planned != Match.RallyLength && Match.PhaseTime > Reaction * (Feet == EFeet::Late ? 2. : 1.))
			{
				Planned = Match.RallyLength;
				Luck = Random.FRandRange(-1., 1.);
				const double Ball = FMath::Clamp(Mine.Plan.Position.Y * Dir / .75, -1., 1.);
				Goal.X = Feet == EFeet::Right || Feet == EFeet::Late ? Ball : Feet == EFeet::Wrong ? -Ball : Feet == EFeet::Random ? Luck : 0.;
			}
			Goal.Y = Feet == EFeet::Back ? 1. : Feet == EFeet::In ? -1. : 0.;
			// At most 1.4 m/s and 7 m/s2, in steps of 45 cm.
			const FVector2D Wanted = ((Goal - At) * 9.).GetClampedToMaxSize(1.4 / .45);
			Speed += (Wanted - Speed).GetClampedToMaxSize(7. / .45 * FMatch::TickSeconds);
			At += Speed * FMatch::TickSeconds;
			Seen.Add(At);
			const int32 Then = FMath::Max(0, Seen.Num() - 1 - FMath::RoundToInt(Delay / FMatch::TickSeconds));
			Body.Side = FMath::Clamp(Seen[Then].X, -1., 1.);
			Body.Back = FMath::Clamp(Seen[Then].Y, -1., 1.);
			Body.Weight = 1.;
			return Body;
		}
	};

	struct FTally
	{
		int32 Points = 0, Won = 0, Feeds = 0, Met = 0, Landed = 0, Wide = 0, WideLanded = 0;
		double Strikes = 0., Off = 0., Run = 0., Early = 0., Error = 0.;
		void Add(const FTally& T)
		{
			Points += T.Points; Won += T.Won; Feeds += T.Feeds; Met += T.Met; Landed += T.Landed; Wide += T.Wide; WideLanded += T.WideLanded;
			Strikes += T.Strikes; Off += T.Off; Run += T.Run; Early += T.Early; Error += T.Error;
		}
		double Share(int32 Of) const { return 100. * Of / FMath::Max(1, Feeds); }
		FString Say() const
		{
			const double Hits = FMath::Max(1, Met);
			return FString::Printf(TEXT("won %.0f%%, %.1f hits a point, met %.1f%% and landed %.1f%% of %d balls (wide ones %.1f%% of %d). At the hit: feet at %.2f m/s, there %.0f ms before it, %.2f m behind the table, help used %.3f"),
				100. * Won / FMath::Max(1, Points), Strikes / FMath::Max(1, Points), Share(Met), Share(Landed), Feeds, 100. * WideLanded / FMath::Max(1, Wide), Wide,
				Run / Hits, 1000. * Early / Hits, Off / Hits, Error / Hits);
		}
	};

	/** Seconds since the feet came within a shoe's length of where they are now. */
	double Arrived(const TArray<FVector2D>& Path)
	{
		int32 I = Path.Num() - 1;
		while (I > 0 && FVector2D::Distance(Path[I - 1], Path.Last()) < .15) --I;
		return (Path.Num() - 1 - I) * FMatch::TickSeconds;
	}

	FTally Play(EFeet Feet, ERivalLevel Level, int32 Points, int32 Seed, double Timing = .16)
	{
		FTally T;
		FMatch Match(Seed);
		Match.SetRival(Level);
		FStepPerson Person(Seed + 3);
		Person.TimingError = Timing;
		FRoom Room;
		Room.Feet = Feet;
		Person.Power = 4.;
		Person.Spread = 1.4;
		TArray<FVector2D> Path;
		bool bOpen = false, bWide = false;
		for (int32 Guard = 0; T.Points < Points && Guard < 240 * 60 * 240; ++Guard)
		{
			Person.Input.Body = Room.Step(Match);
			FPlayerInput Input = Person.Step(Match);
			Person.Input.Depth = Input.Depth = Room.Keys;
			const FPlayerBody Was = Match.Bodies[0];
			Match.Tick(Input, {});
			Path.Add(Was.Position);
			for (const FMatchEvent& E : Match.TakeEvents())
			{
				if (E.Kind == EMatchEvent::Strike)
				{
					++T.Strikes;
					bOpen = false;
					if (E.Player == 0 && Match.RallyLength > 1)
					{
						++T.Met;
						bOpen = true;
						T.Off += -Match.Bodies[0].StrikePoint.X - Court::HalfLength;
						T.Run += Was.Velocity.Size();
						T.Early += Arrived(Path);
						T.Error += Match.Bodies[0].StrikeError;
					}
					else if (E.Player == 1 && Match.Bodies[0].Plan.bValid)
					{
						++T.Feeds;
						Path.Reset();
						bWide = FMath::Abs(Match.Bodies[0].Plan.Position.Y) > .50;
						T.Wide += bWide;
					}
				}
				if (E.Kind == EMatchEvent::TableBounce && bOpen && E.Position.X > 0.)
				{
					++T.Landed;
					T.WideLanded += bWide;
					bOpen = false;
				}
				if (E.Kind == EMatchEvent::Point) { ++T.Points; T.Won += E.Player == 0; bOpen = false; }
			}
		}
		return T;
	}
}

/** Leaves most of the Mac to whoever is using it. */
constexpr int32 Workers = 3;

/** Plays each way of moving over the same seeds, a few at a time. */
static TArray<FTally> Compare(TArrayView<const EFeet> Ways, ERivalLevel Level, int32 Points, int32 Seeds)
{
	TArray<FTally> Games, Sums;
	Games.SetNum(Ways.Num() * Seeds);
	Sums.SetNum(Ways.Num());
	std::atomic<int32> Next = 0;
	ParallelFor(Workers, [&](int32)
	{
		for (int32 I; (I = Next++) < Games.Num();) Games[I] = Play(Ways[I / Seeds], Level, Points, 11 + 13 * (I % Seeds));
	});
	for (int32 I = 0; I < Games.Num(); ++I) Sums[I / Seeds].Add(Games[I]);
	return Sums;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStepRallyTest, "Rally.Steps.Rallies", TestFlags)
bool FStepRallyTest::RunTest(const FString&)
{
	// RALLY_STEP_SEEDS=8 plays enough points to compare who wins. The normal run only looks for a clear loss.
	const FString Many = FPlatformMisc::GetEnvironmentVariable(TEXT("RALLY_STEP_SEEDS"));
	const int32 Seeds = Many.IsEmpty() ? 2 : FMath::Clamp(FCString::Atoi(*Many), 1, 60);
	TArray<EFeet> Ways = { EFeet::Off, EFeet::Still, EFeet::Right, EFeet::Wrong };
	if (!Many.IsEmpty()) Ways.Append({ EFeet::Late, EFeet::Random, EFeet::Back, EFeet::KeyBack, EFeet::In });
	for (ERivalLevel Level : { ERivalLevel::Club, ERivalLevel::Expert })
	{
		AddInfo(Level == ERivalLevel::Club ? TEXT("Against Club") : TEXT("Against Expert"));
		const TArray<FTally> Results = Compare(Ways, Level, Many.IsEmpty() ? 50 : 120, Seeds);
		for (int32 I = 0; I < Results.Num(); ++I)
		{
			AddInfo(FString::Printf(TEXT("%-20s %s"), FeetName(Ways[I]), *Results[I].Say()));
			if (I < 4) TestTrue(FString::Printf(TEXT("%s keeps the ball in play"), FeetName(Ways[I])),
				Results[I].Share(Results[I].Landed) > Results[0].Share(Results[0].Landed) - 4.);
		}
	}
	return true;
}

namespace
{
	/** One ball from the far end. Speed over the table, where it crosses our end line, and where it bounces, metres from the net. */
	struct FFeed { double Speed, Wide, Bounce, Spin; };

	/** Finds the lift that lands it there. */
	FBallState Launch(const FFeed& Feed)
	{
		FBallState Best;
		double Least = 1.e9;
		for (double Lift = -2.; Lift < 5.; Lift += .02)
		{
			FBallState Ball{ FVector(1.60, .15 * FMath::Sign(Feed.Wide), .24), FVector(-Feed.Speed, 0., Lift), FVector(0., -Feed.Spin, 0.) };
			Ball.Velocity.Y = (Feed.Wide - Ball.Position.Y) * Feed.Speed / (1.60 + Court::HalfLength);
			FBallState Probe = Ball;
			for (int32 I = 0; I < 800; ++I)
			{
				FBallContacts Contacts;
				Advance(Probe, 1. / 400., &Contacts);
				if (Contacts.IsEmpty()) continue;
				const FBallContact& First = *Contacts.begin();
				const double Miss = FMath::Abs(-First.Position.X - Feed.Bounce);
				if (First.Surface == EBallSurface::Table && First.Normal.Z > .9 && Miss < Least) { Least = Miss; Best = Ball; }
				break;
			}
		}
		return Least < .05 ? Best : FBallState();
	}

	struct FAnswer { bool bValid = false, bIn = false; double Early = 0., Run = 0., Help = 0., Depth = 0., Time = 0.; };

	/** From is where the player starts, to the side away from the ball. */
	FAnswer Answer(const FBallState& Ball, EFeet Feet, int32 Me, double Pace, double From)
	{
		FAnswer A;
		if (Ball.Velocity.IsZero()) return A;
		FMatch Game(5, false);
		// Two people, both tracked, so either end gets the same.
		FRoom Room, Other;
		Room.Feet = Feet;
		Other.Feet = Feet == EFeet::Off ? EFeet::Off : EFeet::Still;
		Room.Me = Me;
		Other.Me = 1 - Me;
		Game.Phase = EPhase::PointOver;
		Game.Server = 1 - Me;
		for (int32 P = 0; P < 2; ++P)
			Game.Bodies[P].Position = Game.Bodies[P].Plant = -FMatch::Direction(P) * FVector2D(Court::HalfLength + .62, .09);
		// They have been standing there for a while.
		for (int32 I = 0; I < 200; ++I)
		{
			FPlayerInput Input[2];
			Input[Me].Body = Room.Step(Game);
			Input[1 - Me].Body = Other.Step(Game);
			Game.PhaseTime = 0.;
			Game.Tick(Input[0], Input[1]);
		}
		Game.TakeEvents();
		// A ball between points runs in real time. Go back to the pace of play, as a serve does.
		Game.Phase = EPhase::Serve;
		Game.SetBallSpeed(Pace);
		const double Dir = FMatch::Direction(Me);
		const FVector Frame(Dir, Dir, 1.);
		Game.Phase = EPhase::Rally;
		Game.PhaseTime = 0.;
		Game.Hitter = 1 - Me;
		Game.RallyLength = 3;
		FPlayerBody& Body = Game.Bodies[Me];
		Body.Position.Y -= Dir * From * FMath::Sign(Ball.Velocity.Y);
		Body.Destination = Body.Plant = Body.Position;
		Body.Velocity = FVector2D::ZeroVector;
		Game.Ball = { Ball.Position * Frame, Ball.Velocity * Frame, Ball.Spin * FVector(Dir, Dir, 1.) };
		Body.Plan = ForecastReturn(Game.Ball, Dir, false, false, FMatchTuning().TimingWindow, Game.BallSeconds(FMatch::TickSeconds));
		A.bValid = Body.Plan.bValid;
		FStepPerson Person(9, Me);
		Person.TimingError = 0.;
		Person.Spread = 0.;
		TArray<FVector2D> Path;
		for (int32 I = 0; A.bValid && I < 240 * 5 && Game.Phase == EPhase::Rally; ++I)
		{
			FPlayerInput Input[2];
			Person.Input.Body = Room.Step(Game);
			Input[Me] = Person.Step(Game);
			Person.Input.Depth = Input[Me].Depth = Room.Keys;
			Input[1 - Me].Body = Other.Step(Game);
			Path.Add(Body.Position);
			const double Speed = Body.Velocity.Size();
			Game.Tick(Input[0], Input[1]);
			for (const FMatchEvent& E : Game.TakeEvents())
			{
				if (E.Kind == EMatchEvent::Strike && E.Player == Me)
				{
					A.Early = Arrived(Path);
					A.Run = Speed;
					A.Help = Body.StrikeError;
					A.Depth = -Body.StrikePoint.X * Dir - Court::HalfLength;
					A.Time = I * FMatch::TickSeconds;
				}
				if (E.Kind == EMatchEvent::TableBounce && Game.Hitter == Me && Dir * E.Position.X > 0.) { A.bIn = true; return A; }
			}
		}
		return A;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStepHardTest, "Rally.Steps.HardBalls", TestFlags)
bool FStepHardTest::RunTest(const FString&)
{
	struct FKind { const TCHAR* Name; TArray<double> Speeds; double Bounce, Spin; TArray<double> Wides; };
	const FKind Kinds[] = {
		{ TEXT("Wide"), { 6., 8., 10., 12. }, 1.0, 60., { -1.1, -.85, .85, 1.1 } },
		{ TEXT("Deep and fast"), { 10., 12., 14., 16. }, 1.22, 120., { -.45, -.15, .15, .45 } },
		{ TEXT("Short"), { 3., 3.6, 4.2 }, .42, -90., { -.6, -.2, .2, .6 } },
	};
	const EFeet Ways[] = { EFeet::Off, EFeet::Still, EFeet::Right, EFeet::Late, EFeet::Wrong, EFeet::Back, EFeet::In };
	struct FSum { int32 Played = 0, In = 0; double Early = 0., Run = 0., Help = 0., Depth = 0.; };
	FSum Sums[UE_ARRAY_COUNT(Kinds)][UE_ARRAY_COUNT(Ways)];
	double Uneven = 0.;
	for (int32 K = 0; K < UE_ARRAY_COUNT(Kinds); ++K)
	{
		struct FTry { FBallState Ball; double Pace, From; int32 Way, Me; FAnswer A; };
		TArray<FTry> Tries;
		for (double Speed : Kinds[K].Speeds)
		for (double Wide : Kinds[K].Wides)
		{
			const FBallState Ball = Launch({ Speed, Wide, Kinds[K].Bounce, Kinds[K].Spin });
			if (Ball.Velocity.IsZero()) continue;
			for (int32 Way = 0; Way < UE_ARRAY_COUNT(Ways); ++Way)
			for (double Pace : { .62, .74 })
			for (double From : { 0., .5 })
			for (int32 Me : { 0, 1 }) Tries.Add({ Ball, Pace, From, Way, Me });
		}
		std::atomic<int32> Next = 0;
		ParallelFor(Workers, [&](int32)
		{
			for (int32 I; (I = Next++) < Tries.Num();) Tries[I].A = Answer(Tries[I].Ball, Ways[Tries[I].Way], Tries[I].Me, Tries[I].Pace, Tries[I].From);
		});
		for (int32 I = 0; I < Tries.Num(); ++I)
		{
			const FAnswer& A = Tries[I].A;
			if (Tries[I].Me) Uneven = FMath::Max(Uneven, FMath::Abs(A.Early - Tries[I - 1].A.Early));
			if (!A.bValid) continue;
			FSum& Sum = Sums[K][Tries[I].Way];
			++Sum.Played;
			if (A.bIn) { ++Sum.In; Sum.Early += A.Early; Sum.Run += A.Run; Sum.Help += A.Help; Sum.Depth += A.Depth; }
		}
		for (int32 Way = 0; Way < UE_ARRAY_COUNT(Ways); ++Way)
		{
			FSum& Sum = Sums[K][Way];
			const double Hits = FMath::Max(1, Sum.In);
			Sum.Early /= Hits; Sum.Run /= Hits; Sum.Help /= Hits; Sum.Depth /= Hits;
			AddInfo(FString::Printf(TEXT("%s, %-20s %d of %d back. Feet there %.0f ms before the hit, moving at %.2f m/s. Hit %.2f m behind the table, help used %.3f"),
				Kinds[K].Name, FeetName(Ways[Way]), Sum.In, Sum.Played, 1000. * Sum.Early, Sum.Run, Sum.Depth, Sum.Help));
			TestTrue(FString::Printf(TEXT("%s, %s: about as many come back as without a camera"), Kinds[K].Name, FeetName(Ways[Way])),
				Sum.Played > 40 && Sum.In >= Sums[K][0].In - .04 * Sum.Played);
		}
		for (int32 Way : { 1, 3, 4 })
			TestTrue(FString::Printf(TEXT("%s, %s: hit about as well as without a camera"), Kinds[K].Name, FeetName(Ways[Way])),
				Sums[K][Way].Help < Sums[K][0].Help + .02 && Sums[K][Way].Early > Sums[K][0].Early - .02);
	}
	TestTrue(TEXT("A step to a wide ball gets there clearly sooner"), Sums[0][2].Early > Sums[0][0].Early + .035);
	TestTrue(TEXT("and is no worse a hit"), Sums[0][2].Help <= Sums[0][0].Help + .01);
	TestTrue(TEXT("Standing back takes a deep ball later"), Sums[1][5].Depth > Sums[1][0].Depth + .15);
	TestTrue(TEXT("Standing in takes it sooner"), Sums[1][6].Depth < Sums[1][0].Depth - .06);
	AddInfo(FString::Printf(TEXT("The two ends differ by %.1f ms at most"), 1000. * Uneven));
	TestTrue(TEXT("Both ends get the same help"), Uneven < .001);
	return true;
}

/** Every place and speed in a match, down to the last bit. */
static uint32 Print(const FMatch& Match, uint32 Crc)
{
	const double Numbers[] = { Match.Ball.Position.X, Match.Ball.Position.Y, Match.Ball.Position.Z, Match.Ball.Velocity.X, Match.Ball.Spin.Y,
		Match.Bodies[0].Position.X, Match.Bodies[0].Position.Y, Match.Bodies[1].Position.X, Match.Bodies[1].Position.Y,
		Match.Bodies[0].Velocity.Y, Match.Bodies[1].Velocity.Y, double(Match.Score[0]), double(Match.Score[1]) };
	return FCrc::MemCrc32(Numbers, sizeof(Numbers), Crc);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStepPrintTest, "Rally.Steps.Print", TestFlags)
bool FStepPrintTest::RunTest(const FString&)
{
	for (int32 Level = 0; Level < 4; ++Level)
	{
		FMatch Match(70 + Level, Level < 3);
		if (Level < 3) Match.SetRival(ERivalLevel(Level));
		FStepPerson Near(3 + Level, 0), Far(8, 1);
		uint32 Crc = 0;
		for (int32 I = 0; I < 240 * 240; ++I)
		{
			const FPlayerInput& A = Near.Step(Match), & B = Far.Step(Match);
			Match.Tick(A, Level < 3 ? FPlayerInput() : B);
			Crc = Print(Match, Crc);
		}
		AddInfo(FString::Printf(TEXT("print %d: %08x, %d to %d"), Level, Crc, Match.Score[0], Match.Score[1]));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStepServeSpotTest, "Rally.Steps.ServeSpot", TestFlags)
bool FStepServeSpotTest::RunTest(const FString&)
{
	// Serve from where the player stands. The tap fixes the place, and every place gives a serve that works.
	struct FServe { bool bHit = false, bIn = false; double Held = 0., Moved = 0., Landed = 0., Speed = 0., Waits = 0., Later = 0.; };
	const auto Serve = [](int32 Seat, double Side, double Weight, int32 Seed, bool bLeaves)
	{
		FServe R;
		FMatch Match(Seed, false);
		Match.Server = Seat;
		FStepPerson Person(Seed + 5, Seat);
		const double Dir = FMatch::Direction(Seat);
		double Tapped = -1., Clock = 0., Struck = -1.;
		for (; Clock < 9.; Clock += FMatch::TickSeconds)
		{
			FPlayerInput Mine = Person.Step(Match);
			Mine.bMainPressed = Match.Phase == EPhase::Serve && Clock > 1.5 && Tapped < 0.;
			if (Mine.bMainPressed)
			{
				Tapped = Clock;
				R.Held = Match.Ball.Position.Y * Dir;
			}
			// After the tap, run to the other side, or walk out of the picture.
			Mine.Body = Tapped < 0. ? FBodyInput{ Side, 0., Weight } : bLeaves ? FBodyInput() : FBodyInput{ -Side, 0., Weight };
			Match.Tick(Seat == 0 ? Mine : FPlayerInput(), Seat == 0 ? FPlayerInput() : Mine);
			if (Match.Phase == EPhase::Toss)
			{
				if (R.Waits == 0.) R.Waits = Clock - Tapped;
				R.Moved = FMath::Max(R.Moved, FMath::Abs(Match.Ball.Position.Y * Dir - R.Held));
			}
			for (const FMatchEvent& E : Match.TakeEvents())
			{
				if (E.Kind == EMatchEvent::Strike && E.Player == Seat && !R.bHit)
				{
					R.bHit = true;
					R.Speed = Match.Ball.Velocity.Size();
					Struck = Clock;
				}
				if (E.Kind == EMatchEvent::TableBounce && R.bHit && !R.bIn && E.Position.X * Dir > 0.)
				{
					R.bIn = true;
					R.Landed = E.Position.Y * Dir;
				}
			}
			if (Struck > 0. && Clock <= Struck + .5) R.Later = Match.Bodies[Seat].Position.Y * Dir;
			if (R.bIn || (R.bHit && Match.Phase == EPhase::PointOver)) break;
		}
		return R;
	};
	constexpr int32 Games = 60;
	double Usual = 0.;
	for (const double Side : { 0., -1., -.5, .5, 1. })
	{
		const double Place = FMath::Lerp(FBodySteer::ServeUsual, Side > 0. ? FBodySteer::ServeRight : FBodySteer::ServeLeft, FMath::Abs(Side));
		TArray<FServe> All;
		All.SetNum(2 * Games);
		ParallelFor(All.Num(), [&](int32 I) { All[I] = Serve(I % 2, Side, 1., 300 + I, I % 4 > 1); });
		double Hit = 0., In = 0., Held = 0., Off = 0., Moved = 0., Speed = 0., Least = 9., Most = -9., Waits = 0., Later = 0.;
		for (const FServe& R : All)
		{
			// The stand-in sometimes swings after the ball has dropped. That is no serve, and the toss is played again.
			if (R.bHit)
			{
				++Hit;
				In += R.bIn;
				Speed += R.Speed;
				Later += R.Later;
			}
			if (R.bIn)
			{
				Least = FMath::Min(Least, R.Landed);
				Most = FMath::Max(Most, R.Landed);
			}
			Held += R.Held / All.Num();
			Off = FMath::Max(Off, FMath::Abs(R.Held - Place));
			Moved = FMath::Max(Moved, R.Moved);
			Waits = FMath::Max(Waits, R.Waits);
		}
		In *= 100. / FMath::Max(1., Hit);
		if (Side == 0.) Usual = In;
		TestTrue(TEXT("Nearly every serve goes in"), Hit > .75 * All.Num() && In > 90.);
		TestTrue(TEXT("The player can still aim to both sides"), Least < -.15 && Most > .15);
		AddInfo(FString::Printf(TEXT("Standing at %+.1f: serves from %+.2f m (at most %.0f cm from the plan), %.0f of %d hit, %.1f%% of them in at %.1f m/s, landing from %+.2f to %+.2f m. The toss waits %.2f s, the ball moves %.1f cm aside. Half a second later the body is at %+.2f m"),
			Side, Held, 100. * Off, Hit, All.Num(), In, Speed / FMath::Max(1., Hit), Least, Most, Waits, 100. * Moved, Later / FMath::Max(1., Hit)));
		TestTrue(TEXT("The server stands where the player chose"), Off < .08);
		TestTrue(TEXT("Nothing after the tap moves the toss"), Moved < .03);
		TestTrue(TEXT("The toss does not keep the player waiting"), Waits < .5);
		TestTrue(TEXT("A serve from anywhere works as often as from the usual corner"), In >= Usual - 3.);
	}
	// A player who drifts out of view before the tap gets the usual place back.
	TestTrue(TEXT("Without a camera the serve is where it always was"), FMath::Abs(Serve(0, 1., 0., 7, false).Held - FBodySteer::ServeUsual) < .03);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStepOffTest, "Rally.Steps.Off", TestFlags)
bool FStepOffTest::RunTest(const FString&)
{
	// Whatever a tracker says, no weight means today's footwork to the last bit. Also after it has been used.
	for (int32 Level = 0; Level < 4; ++Level)
	{
		FMatch Plain(70 + Level, Level < 3), Other(70 + Level, Level < 3);
		FStepPerson Near(3 + Level, 0), Far(8, 1);
		bool bSame = true;
		for (int32 I = 0; I < 240 * 60; ++I)
		{
			if (Level < 3 && I == 0) { Plain.SetRival(ERivalLevel(Level)); Other.SetRival(ERivalLevel(Level)); }
			FPlayerInput A = Near.Step(Plain), B = Level < 3 ? FPlayerInput() : Far.Step(Plain);
			Plain.Tick(A, B);
			A.Body = { FMath::Sin(.01 * I), FMath::Cos(.013 * I), 0. };
			B.Body = { -1., 1., 0. };
			Other.Tick(A, B);
			bSame &= Print(Plain, 0) == Print(Other, 0);
		}
		TestTrue(TEXT("The same match without a player in view"), bSame);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStepBlendTest, "Rally.Steps.Blend", TestFlags)
bool FStepBlendTest::RunTest(const FString&)
{
	// Found and lost again and again, once a full step to each side and once back.
	double Fastest = 0., Hardest = 0., Jump = 0.;
	FMatch Match(21);
	FStepPerson Person(4);
	double Weight = 0.;
	FVector2D Was = Match.Bodies[0].Position, WasSpeed = FVector2D::ZeroVector;
	for (int32 I = 0; I < 240 * 120; ++I)
	{
		const double Second = I * FMatch::TickSeconds;
		const bool bSeen = FMath::Fmod(Second, 3.1) < 1.7;
		// The rates of FBodyTracker.
		Weight = FMath::Clamp(Weight + FMatch::TickSeconds * (bSeen ? 1. / .60 : -1. / .35), 0., 1.);
		FPlayerInput Input = Person.Step(Match);
		Input.Body = { FMath::Clamp(3. * FMath::Sin(1.9 * Second), -1., 1.), FMath::Clamp(2. * FMath::Sin(.7 * Second), -1., 1.), Weight };
		Match.Tick(Input, {});
		const FPlayerBody& Body = Match.Bodies[0];
		Jump = FMath::Max(Jump, FVector2D::Distance(Body.Position, Was));
		Fastest = FMath::Max(Fastest, Body.Velocity.Size());
		Hardest = FMath::Max(Hardest, (Body.Velocity - WasSpeed).Size() / FMatch::TickSeconds);
		Was = Body.Position;
		WasSpeed = Body.Velocity;
	}
	AddInfo(FString::Printf(TEXT("Fastest %.2f m/s, hardest push %.1f m/s2, largest move in a step %.1f mm"), Fastest, Hardest, 1000. * Jump));
	const FMatchTuning Rules;
	TestTrue(TEXT("The feet never jump"), Jump <= 1.3 * Rules.RunSpeed * FMatch::TickSeconds + 1.e-6);
	TestTrue(TEXT("nor push harder than they can"), Hardest <= 1.3 * Rules.RunAcceleration + 1.e-6);

	// Standing somewhere else moves the waiting character there, to the player's own right at both ends.
	for (int32 Me : { 0, 1 })
	{
		FMatch Game(5, false);
		Game.Phase = EPhase::PointOver;
		FPlayerInput Input[2];
		Input[Me].Body = { 1., 0., 1. };
		const auto Wait = [&] { for (int32 I = 0; I < 240; ++I) { Game.PhaseTime = 0.; Game.Tick(Input[0], Input[1]); } return Game.Bodies[Me].Position.Y * FMatch::Direction(Me); };
		const double Right = Wait();
		Input[Me].Body.Side = -1.;
		const double Left = Wait();
		Input[Me].Body.Weight = 0.;
		const double Middle = Wait();
		AddInfo(FString::Printf(TEXT("Player %d waits at %.2f m after a step right, %.2f m after a step left, %.2f m when lost"), Me + 1, Right, Left, Middle));
		TestTrue(TEXT("Right is right"), Right > Middle + .4 && Left < Middle - .4);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStepFairTest, "Rally.Steps.Fair", TestFlags)
bool FStepFairTest::RunTest(const FString&)
{
	// Quicker feet for one of two people would decide points, so both have to be in view.
	for (int32 Me : { 0, 1 })
	for (bool bBoth : { false, true })
	{
		FMatch Match(31, false);
		FStepPerson Person[2] = { FStepPerson(5, 0), FStepPerson(6, 1) };
		FRoom Room;
		Room.Feet = EFeet::Right;
		Room.Me = Me;
		double Most = 0., Other = 0.;
		for (int32 I = 0; I < 240 * 60; ++I)
		{
			FPlayerInput Input[2] = { Person[0].Step(Match), Person[1].Step(Match) };
			Input[Me].Body = Room.Step(Match);
			if (bBoth) Input[1 - Me].Body.Weight = 1.;
			Match.Tick(Input[0], Input[1]);
			Most = FMath::Max(Most, Match.Steering(Me).Agreement());
			Other = FMath::Max(Other, Match.Steering(1 - Me).Agreement());
		}
		TestTrue(bBoth ? TEXT("Two people in view both get quick feet") : TEXT("One alone does not"), bBoth ? Most > .9 : Most == 0.);
		TestTrue(TEXT("Nobody gets them for standing still"), Other == 0.);
	}
	return true;
}

#endif
