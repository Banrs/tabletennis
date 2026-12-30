#include "Misc/AutomationTest.h"
#include "Async/ParallelFor.h"
#include "ShotAssist.h"
#include "Tests/PhoneReplay.h"
#include "Match/Match.h"
#include "World/FlightTrail.h"
#include "World/RallyCamera.h"
#include "World/RallyCrowd.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace Rally;

namespace
{
	constexpr auto TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;

	/** A stand-in for a person with a phone: aims for the right moment and misses it by a bit. Speeds are what a phone reads, m/s. */
	struct FSimulatedPerson
	{
		FRandomStream Random;
		/** Spread of the timing error in real seconds, and the usual and extra swing speed. */
		double TimingError, Power, PowerSpread;
		bool bPlays = true;
		/** Returns every ball with a small push instead of a swing, at this speed in m/s. */
		double Push = 0.;
		/** Which end they play from. */
		int32 Me = 0;
		/** Plays everything with one side of the racket: 1 forehand, -1 backhand. 0 chooses. */
		int32 Wing = 0;
		FPlayerInput Input;
		double SwingTime = -1., Error = 0., Speed = 0., Side = 0., Lift = 0., ServeAt = 0.8;
		bool bChosen = false, bWatches = false;

		FSimulatedPerson(int32 Seed, double InTiming, double InPower, double InSpread) : Random(Seed), TimingError(InTiming), Power(InPower), PowerSpread(InSpread) {}

		double Bell(double Spread) { return Spread * (Random.FRand() + Random.FRand() + Random.FRand() - 1.5) * 2.; }

		void Choose()
		{
			Error = Bell(TimingError);
			Speed = FMath::Max(0.8, Power + Bell(PowerSpread));
			// The less sure the timing, the less sure the path and the face, and the more balls just watched.
			Side = Bell(0.2 + 2.5 * TimingError);
			Lift = 0.35 + Bell(4. * TimingError);
			Tilt = Bell(5. * TimingError);
			bWatches = Random.FRand() < 0.5 * TimingError;
			// People swing at a toss anywhere from its rise to the last moment.
			ServeAt = Random.FRandRange(0.35, 0.95);
			bChosen = true;
		}

		const FPlayerInput& Step(const FMatch& Match)
		{
			Input.bMainPressed = Match.Phase == EPhase::Serve || Match.Phase == EPhase::GameOver;
			const FPlayerBody& Body = Match.Bodies[Me];
			const FIntercept& Plan = Body.Plan;
			const bool bServe = Match.Phase == EPhase::Toss && Match.Server == Me;
			const bool bReturn = Match.Phase == EPhase::Rally && Match.Hitter != Me && Plan.bValid;
			Clock += FMatch::TickSeconds;
			// A phone has news a hundred times a second, not on every step of the physics.
			const bool bPacket = Clock >= Packet;
			if (bPacket)
			{
				Packet += .01;
				Input.Swing.SampleTime = Clock;
			}
			Input.Pose.bTracked = true;
			Input.HandVelocity = FVector::ZeroVector;
			Input.Pose.Face = FVector(Plan.bValid && (Plan.Position.Y - Body.Position.Y) * FMatch::Direction(Me) < 0. ? -1. : 1., 0., 0.);
			if (Wing && !bServe) Input.Pose.Face.X = Wing;
			constexpr double Rise = 0.15;
			if (SwingTime >= 0.)
			{
				// Forward speed climbs to its peak over 150 ms and then falls away.
				SwingTime += FMatch::TickSeconds;
				const double Shape = SwingTime < Rise ? FMath::Sin(UE_DOUBLE_HALF_PI * SwingTime / Rise) : FMath::Max(0., 1. - (SwingTime - Rise) / 0.12);
				Input.HandVelocity = FVector(1., Side, Lift) * Speed * Shape;
				if (bPacket && Speed * Shape > Input.Swing.Velocity.X)
				{
					Input.Swing.Velocity = Input.HandVelocity;
					Input.Swing.PeakTime = Clock;
				}
				if (SwingTime > Rise && Shape < 0.5) { Input.Swing.bFinished = true; Input.bSwinging = false; SwingTime = -1.; }
			}
			else if (bPlays && (bServe || bReturn))
			{
				if (!bChosen) Choose();
				if (Push > 0. && bReturn) { Speed = Push; Side = Lift = 0.; }
				const double Until = bServe ? ServeAt - Match.PhaseTime : Match.Real(Plan.Time) - 0.12 + Error;
				if (Until <= 0. && (bServe || !bWatches))
				{
					Input.Swing = {};
					Input.Swing.Id = ++Swings;
					Input.Swing.bForehand = Input.Pose.Face.X > 0.;
					Input.Swing.Face = Input.Pose.Face.X * FVector(FMath::Cos(Tilt), 0., FMath::Sin(Tilt));
					Input.Swing.StartTime = Input.Swing.PeakTime = Input.Swing.SampleTime = Clock;
					Input.bSwinging = true;
					SwingTime = 0.;
				}
			}
			if (!bServe && !bReturn) bChosen = false;
			return Input;
		}
		int32 Swings = 0;
		double Clock = 1., Packet = 0., Tilt = 0.;
	};

	struct FSeries
	{
		int32 Points = 0, Won = 0, Strikes = 0, Games = 0, Longest = 0, Faults = 0, Winners[2] = {};
		int32 Feeds = 0, Wide = 0;
		double Seconds = 0., Pace = 0.;
		bool bStuck = false;
	};

	FSeries Play(FSimulatedPerson Person, int32 Points, int32 Seed, ERivalLevel Level = ERivalLevel::Club)
	{
		FSeries S;
		FMatch Match(Seed);
		Match.SetRival(Level);
		double Quiet = 0.;
		while (S.Points < Points && !S.bStuck)
		{
			Match.Tick(Person.Step(Match), {});
			S.Seconds += FMatch::TickSeconds;
			Quiet += FMatch::TickSeconds;
			for (const FMatchEvent& E : Match.TakeEvents())
			{
				Quiet = 0.;
				if (E.Kind == EMatchEvent::Strike)
				{
					++S.Strikes;
					if (E.Player == 1 && Match.RallyLength > 1)
					{
						++S.Feeds;
						S.Pace += Match.Ball.Velocity.Size();
						const FIntercept& Plan = Match.Bodies[0].Plan;
						S.Wide += Plan.bValid && FMath::Abs(Plan.Position.Y) > .55;
					}
				}
				if (E.Kind == EMatchEvent::Game) ++S.Games;
				if (E.Kind == EMatchEvent::Point)
				{
					++S.Points;
					S.Won += E.Player == 0;
					S.Winners[E.Player] += E.Player == Match.Hitter;
					S.Longest = FMath::Max(S.Longest, Match.RallyLength);
					if (Match.RallyLength == 1 && E.Player != Match.Hitter) ++S.Faults;
				}
			}
			S.bStuck = Quiet > 12. || !FMath::IsFinite(Match.Ball.Position.SizeSquared());
		}
		return S;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyMatchTest, "Rally.Match.Series", TestFlags)
bool FRallyMatchTest::RunTest(const FString&)
{
	struct FCase { const TCHAR* Name; double Timing, Power, Spread; };
	FSeries Results[4];
	const FCase Cases[] = { { TEXT("first-timer"), 0.16, 4.0, 1.4 }, { TEXT("regular"), 0.08, 4.6, 0.9 }, { TEXT("skilled"), 0.03, 5.6, 0.5 }, { TEXT("wild swinger"), 0.12, 9.0, 2.0 } };
	for (int32 I = 0; I < 4; ++I)
	{
		FSeries& S = Results[I] = Play({ 99 + I, Cases[I].Timing, Cases[I].Power, Cases[I].Spread }, 300, 7 + I);
		AddInfo(FString::Printf(TEXT("%-13s wins %d%% of points, %.1f strikes per point, longest %d, %d%% lost on own serve or its return, %d games"),
			Cases[I].Name, 100 * S.Won / S.Points, double(S.Strikes) / S.Points, S.Longest, 100 * S.Faults / S.Points, S.Games));
		TestFalse(FString::Printf(TEXT("%s never gets stuck"), Cases[I].Name), S.bStuck);
	}
	TestTrue(TEXT("A first-timer has real rallies"), double(Results[0].Strikes) / Results[0].Points >= 4.);
	TestTrue(TEXT("A first-timer wins at least a quarter of points"), Results[0].Won * 4 >= Results[0].Points);
	TestTrue(TEXT("Skill pays"), Results[2].Won > Results[1].Won && Results[1].Won > Results[0].Won);
	TestTrue(TEXT("Swinging wildly does worse than playing normally"), Results[3].Won < Results[1].Won);
	TestTrue(TEXT("Serve faults are rare"), Results[0].Faults * 10 <= Results[0].Points);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyRivalTest, "Rally.Match.Rival", TestFlags)
bool FRallyRivalTest::RunTest(const FString&)
{
	constexpr int32 Points = 150;
	const TCHAR* Names[] = { TEXT("Casual"), TEXT("Club"), TEXT("Expert") };
	for (int32 Skill = 0; Skill < 2; ++Skill)
	{
		const FSimulatedPerson Person = Skill ? FSimulatedPerson(200, .08, 4.6, .9) : FSimulatedPerson(199, .16, 4., 1.4);
		FSeries Series[3];
		for (int32 I = 0; I < 3; ++I)
		{
			const FSeries& S = Series[I] = Play(Person, Points, 57 + Skill, ERivalLevel(I));
			AddInfo(FString::Printf(TEXT("%s vs %s wins %d/%d, %.1f hits/point, %d serve faults"), Skill ? TEXT("Regular") : TEXT("Novice"),
				Names[I], S.Won, S.Points, S.Strikes / double(Points), S.Faults));
			AddInfo(FString::Printf(TEXT("Winners %d vs %d, CPU returns %.1f m/s, %d%% wide"), S.Winners[0], S.Winners[1],
				S.Pace / FMath::Max(1, S.Feeds), 100 * S.Wide / FMath::Max(1, S.Feeds)));
			TestFalse(TEXT("Matches flow"), S.bStuck);
			TestTrue(TEXT("First return is playable"), S.Strikes > 3 * Points && S.Faults < Points / 20);
		}
		TestTrue(TEXT("Each level adds a clear challenge"), Series[0].Won > Series[1].Won + 9 && Series[1].Won > Series[2].Won + 9);
		TestTrue(TEXT("The better opponent uses more of the table"), Series[2].Wide * Series[0].Feeds > 2 * Series[0].Wide * Series[2].Feeds);
		if (!Skill)
		{
			// The agreed shares of points for a beginner. 150 points can stray about 10 percentage points by luck.
			constexpr double Share[] = { .65, .50, .35 };
			for (int32 I = 0; I < 3; ++I)
			{
				TestTrue(FString::Printf(TEXT("A novice wins about %.0f%% against %s"), 100. * Share[I], Names[I]),
					FMath::Abs(Series[I].Won / double(Points) - Share[I]) < .11);
			}
		}
		else TestTrue(TEXT("An experienced player can compete on Expert"), Series[2].Won * 4 >= Points);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallySkillGapTest, "Rally.Match.SkillGap", TestFlags)
bool FRallySkillGapTest::RunTest(const FString&)
{
	// The game should keep players of different skill close together. Before phone swings were boosted, a very
	// skilled player won about 38 percentage points more than a beginner, averaged over the three levels.
	// 800 points a level now give about 42. These 200 a level can stray about 4 by luck.
	constexpr int32 Points = 200;
	int32 Won[2] = {};
	for (int32 I = 0; I < 3; ++I)
	{
		const FSeries Novice = Play(FSimulatedPerson(203, .16, 4., 1.4), Points, 85, ERivalLevel(I));
		const FSeries Skilled = Play(FSimulatedPerson(304, .03, 5.6, .5), Points, 87, ERivalLevel(I));
		TestFalse(TEXT("Matches flow"), Novice.bStuck || Skilled.bStuck);
		Won[0] += Novice.Won;
		Won[1] += Skilled.Won;
	}
	const double Gap = 100. * (Won[1] - Won[0]) / (3. * Points);
	AddInfo(FString::Printf(TEXT("A skilled player wins %.1f percentage points more than a novice"), Gap));
	TestTrue(TEXT("Skill still counts"), Gap > 25.);
	TestTrue(TEXT("The skill gap stays close to what it was"), Gap < 47.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyRivalSettingsTest, "Rally.Match.RivalSettings", TestFlags)
bool FRallyRivalSettingsTest::RunTest(const FString&)
{
	FMatch Left(337, false), Right(337, false);
	Left.SetRival(ERivalLevel::Expert);
	Right.SetRival(ERivalLevel::Casual);
	FSimulatedPerson Near(242, .08, 4.7, 1.), Far(229, .07, 4.5, .9);
	Far.Me = 1;
	int32 Hits = 0;
	for (int32 I = 0; I < 240 * 60; ++I)
	{
		const auto& A = Near.Step(Left);
		const auto& B = Far.Step(Left);
		Left.Tick(A, B);
		Right.Tick(A, B);
		if (Left.Phase != EPhase::Serve) Left.SetRival(ERivalLevel::Casual);
		if (Left.RivalLevel() != ERivalLevel::Expert || Left.Phase != Right.Phase ||
			Left.Ball.Position != Right.Ball.Position || Left.Bodies[1].Position != Right.Bodies[1].Position)
		{
			AddError(TEXT("A level change affected a live point or a human player"));
			return false;
		}
		for (const auto& Event : Left.TakeEvents()) Hits += Event.Kind == EMatchEvent::Strike;
		Right.TakeEvents();
	}
	TestTrue(TEXT("Compared complete two-player rallies"), Hits > 10);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyBlockTest, "Rally.Match.SoftBlock", TestFlags)
bool FRallyBlockTest::RunTest(const FString&)
{
	// How often each way of playing gets the ball back, out of the balls the player had a chance at.
	const auto Reply = [this](const TCHAR* Name, double Push)
	{
		FSimulatedPerson Person(31, 0.06, 4.3, 0.5);
		Person.Push = Push;
		FMatch Match(31);
		int32 Chances = 0, Hits = 0, Misses = 0;
		bool bChance = false;
		for (int32 I = 0; I < 240 * 900; ++I)
		{
			Match.Tick(Person.Step(Match), {});
			const bool bNow = Match.Phase == EPhase::Rally && Match.Hitter == 1 && Match.Bodies[0].Plan.bValid;
			if (bNow && !bChance) ++Chances;
			bChance = bNow;
			for (const FMatchEvent& E : Match.TakeEvents())
			{
				if (E.Kind == EMatchEvent::Strike && E.Player == 0 && Match.RallyLength > 1) ++Hits;
				if (E.Kind == EMatchEvent::Whiff && E.Player == 0) ++Misses;
			}
		}
		AddInfo(FString::Printf(TEXT("%s: met %d of %d balls, %d misses called"), Name, Hits, Chances, Misses));
		return Chances ? double(Hits) / Chances : 0.;
	};
	const double Swinging = Reply(TEXT("swinging"), 0.), Blocking = Reply(TEXT("pushing at 0.5 m/s"), 0.5);
	TestTrue(TEXT("A small push meets the ball nearly as often as a swing"), Blocking > 0.9 * Swinging);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyBallTest, "Rally.Match.BallNeverWaits", TestFlags)
/** In a rally the ball goes exactly where the physics alone would take it, in every step and at one pace, and every swing meets it where the bat was sent. */
bool FRallyBallTest::RunTest(const FString&)
{
	FMatch Match(17);
	FSimulatedPerson Person(17, 0.08, 4.6, 0.9);
	double Worst = 0., Aim[2] = {}, Shortest = 1.;
	int32 Steps = 0, Hits = 0, BodyHits = 0, SwingLost = 0;
	double Gained = -100.;
	for (int32 I = 0; I < 240 * 600; ++I)
	{
		const FBallState Start = Match.Ball;
		FBallState Free = Start;
		// One flight keeps one pace. A hit starts the next at its own.
		const double Step = FMatch::TickSeconds / Match.Real(1.), Pace = Match.Real(1.);
		const double Speed = Free.Velocity.Size();
		const bool bRally = Match.Phase == EPhase::Rally;
		const FMeeting Meetings[2] = { Match.Bodies[0].Meeting, Match.Bodies[1].Meeting };
		Match.Tick(Person.Step(Match), {});
		bool bBody = false;
		int32 Striker = INDEX_NONE;
		for (const FMatchEvent& E : Match.TakeEvents())
		{
			if (E.Kind == EMatchEvent::Body)
			{
				// A player in the way is physics too, and can only take speed from the ball beyond what their own walking gives it.
				bBody = true;
				++BodyHits;
				SwingLost += Meetings[E.Player].bValid && !Meetings[E.Player].bFreeSwing;
				Gained = FMath::Max(Gained, Match.Ball.Velocity.Size() - Speed - 1.4 * Match.Real(Match.Bodies[E.Player].Velocity.Size()));
			}
			if (E.Kind != EMatchEvent::Strike) continue;
			Striker = E.Player;
			if (!Meetings[E.Player].bValid) continue;
			++Hits;
			if (FVector::Distance(Meetings[E.Player].Position, E.Position) > 0.001)
			{
				const FPlayerBody& Body = Match.Bodies[E.Player];
				AddInfo(FString::Printf(TEXT("Unexpected contact tick %d player %d %+6.2f ms to go, target %s, actual %s, blade %s, face %s, body %s"),
					I, E.Player, 1000. * Meetings[E.Player].In, *Meetings[E.Player].Position.ToString(), *E.Position.ToString(),
					*Body.Path.Contact.Centre.ToString(), *Body.Path.Contact.Face(Body.bForehand).ToString(), *Body.Position.ToString()));
			}
			Aim[E.Player] = FMath::Max(Aim[E.Player], FVector::Dist(Meetings[E.Player].Position, E.Position));
		}
		if (!bRally || Match.Phase == EPhase::Serve) continue;
		++Steps;
		if (Speed < .2 && Speed < Shortest)
			AddInfo(FString::Printf(TEXT("Slow flight at %d, ball %s v %s after %d"), I,
				*Start.Position.ToString(), *Start.Velocity.ToString(), int32(Match.Bodies[Match.Hitter].Stroke)));
		Shortest = FMath::Min(Shortest, Speed);
		FBallContacts Bounces;
		Advance(Free, Step, &Bounces);
		if (Striker != INDEX_NONE)
		{
			// Independently follow both parts of a tick that includes a strike.
			// The ball must stay on the incoming chord right up to first touch.
			const FPlayerBody& Body = Match.Bodies[Striker];
			const double Left = Body.SinceStrike / Pace;
			if (!TestTrue(TEXT("Strike inside this tick"), Left >= 0. && Left <= Step + 1.e-10)) break;
			// A ball can bounce in the same tick, on either side of the hit. Stay on the part of the flight that was struck.
			FBallState From = Start;
			double Begin = 0., End = Step;
			for (const FBallContact& Bounce : Bounces)
			{
				if (Bounce.Time > Step - Left)
				{
					Free = Bounce.Before();
					End = Bounce.Time;
					break;
				}
				From = Bounce.After();
				Begin = Bounce.Time;
			}
			const double T = (Step - Left - Begin) / (End - Begin);
			Free = { FMath::Lerp(From.Position, Free.Position, T), FMath::Lerp(From.Velocity, Free.Velocity, T),
				FMath::Lerp(From.Spin, Free.Spin, T) };
			Worst = FMath::Max(Worst, FVector::Dist(Free.Position, Body.StrikePoint));
			if (!TestTrue(TEXT("Ball actually closed on rubber"), StrikeWithRubber(Free, Body.StrikeNormal, Body.StrikeVelocity))) break;
			FAssistTuning Help;
			Help.ContactError = Body.StrikeError;
			Free = AssistShot(Free, FMatch::Direction(Striker), Help);
			Advance(Free, Left);
		}
		if (!bBody) Worst = FMath::Max(Worst, FVector::Dist(Free.Position, Match.Ball.Position));
	}
	AddInfo(FString::Printf(TEXT("%d steps of rallies: slowest ball %.2f m/s, at most %.4f mm from where physics puts it. %d hits, at most %.2f and %.2f mm from where the bat was sent"), Steps, Shortest, 1000. * Worst, Hits, 1000. * Aim[0], 1000. * Aim[1]));
	AddInfo(FString::Printf(TEXT("%d balls ran into a player, %d of them while a good swing was on its way"), BodyHits, SwingLost));
	TestTrue(TEXT("a body never speeds the ball up"), Gained < 0.05);
	TestTrue(TEXT("the body does not get in the way of a swing"), SwingLost * 100 <= Hits);
	TestTrue(TEXT("the ball never stops in a rally"), Shortest > 0.2);
	TestTrue(TEXT("nothing but physics moves it"), Worst < 1e-6);
	TestTrue(TEXT("the bat is sent to where the ball will be"), Hits > 200 && Aim[0] < 0.001 && Aim[1] < 0.001);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyIdleTest, "Rally.Match.NoSwingNoHit", TestFlags)
bool FRallyIdleTest::RunTest(const FString&)
{
	FMatch Match(3);
	Match.Server = 1;
	int32 Own = 0, Points = 0;
	for (int32 I = 0; I < 240 * 60; ++I)
	{
		FPlayerInput Still;
		Match.Tick(Still, {});
		for (const FMatchEvent& E : Match.TakeEvents())
		{
			Own += E.Kind == EMatchEvent::Strike && E.Player == 0;
			Points += E.Kind == EMatchEvent::Point;
		}
		if (Match.Phase == EPhase::Serve && Match.Server == 0) break;
	}
	TestEqual(TEXT("The game never plays a shot for a still player"), Own, 0);
	TestTrue(TEXT("Points still end"), Points > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyEarlyTapTest, "Rally.Match.EarlyServeTap", TestFlags)
/** One quick tap in the first moment of a serve must not be lost. */
bool FRallyEarlyTapTest::RunTest(const FString&)
{
	FMatch Match(3);
	for (int32 I = 0; I < 240; ++I)
	{
		FPlayerInput Tap;
		Tap.bMainPressed = I == 4;
		Match.Tick(Tap, {});
		if (Match.Phase == EPhase::Toss) return true;
	}
	AddError(TEXT("The tap was ignored"));
	return false;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyCallsTest, "Rally.Match.PointCalls", TestFlags)
bool FRallyCallsTest::RunTest(const FString&)
{
	struct FCase { const TCHAR* Name; FVector At, Velocity; EPointReason Reason; bool bIn; };
	const FCase Cases[] = {
		{ TEXT("Return lands short"), {-.48, .14, .06}, {2., 0., -1.}, EPointReason::Short, false },
		{ TEXT("Net stops drive"), {-.12, .31, .075}, {6., .1, 0.}, EPointReason::Net, false },
		{ TEXT("Out over end"), {1.33, .1, .45}, {7., .1, -1.}, EPointReason::Long, false },
		{ TEXT("Out past side"), {.40, .88, .07}, {.8, .64, -.25}, EPointReason::Wide, false },
		{ TEXT("Double bounce"), {.37, .04, .084}, {1.1, .1, -.42}, EPointReason::DoubleBounce, true },
		{ TEXT("Body after bounce"), {1.16, 0., .072}, {4., 0., -1.7}, EPointReason::Body, true },
		{ TEXT("Unreturned ball"), {1.05, .66, .08}, {4., .30, -1.6}, EPointReason::Unreturned, true },
	};
	for (int32 Hitter : {0, 1})
	{
		const double Dir = FMatch::Direction(Hitter);
		for (const FCase& C : Cases)
		{
			FMatch Game(92, false);
			Game.Phase = EPhase::Rally;
			Game.RallyLength = 3;
			Game.Server = Game.Hitter = Hitter;
			Game.Bodies[1 - Hitter].Position = FVector2D(Dir * 1.99, 0.);
			Game.Ball = {C.At * FVector(Dir, Dir, 1.), C.Velocity * FVector(Dir, Dir, 1.)};
			for (int32 I = 0; I < 240 * 2 && Game.Phase == EPhase::Rally; ++I) Game.Tick({}, {});
			const int32 Winner = C.bIn ? Hitter : 1 - Hitter;
			TestEqual(FString::Printf(TEXT("%s P%d"), C.Name, Hitter + 1), int32(Game.PointReason), int32(C.Reason));
			TestEqual(TEXT("Correct winner"), Game.Score[Winner], 1);
			for (int32 I = 0; I < 120; ++I) Game.Tick({}, {});
			int32 Points = 0;
			for (const auto& Event : Game.TakeEvents()) Points += Event.Kind == EMatchEvent::Point;
			TestEqual(TEXT("Coasting ball cannot score again"), Points, 1);
			const auto& Record = Game.Records[Hitter];
			TestTrue(TEXT("Serve and winner counted once"), Record.Served == 1 &&
				Record.WonOnServe == int32(C.bIn) && Record.Unreturned == int32(C.bIn));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyGameStatsTest, "Rally.Match.GameRecord", TestFlags)
bool FRallyGameStatsTest::RunTest(const FString&)
{
	FMatch Game(35, false);
	FSimulatedPerson A(77, .127, 5., 1.5), B(65, .036, 5.2, .6);
	B.Me = 1;
	int32 Server = 0, Count = 0, Serves[2] = {}, OnServe[2] = {}, Winners[2] = {};
	double Launch = 0., Fastest[2] = {};
	for (int32 I = 0; I < 240 * 600 && Game.Phase != EPhase::GameOver; ++I)
	{
		Game.Tick(A.Step(Game), B.Step(Game));
		for (const FMatchEvent& E : Game.TakeEvents())
		{
			if (E.Kind == EMatchEvent::Toss) Server = E.Player;
			if (E.Kind == EMatchEvent::Strike) Launch = Game.Ball.Velocity.Size();
			if (E.Kind == EMatchEvent::TableBounce && Game.Phase == EPhase::Rally &&
				!Game.HasLet() && E.Position.X * Game.Direction(Game.Hitter) > 0.)
			{
				Fastest[Game.Hitter] = FMath::Max(Fastest[Game.Hitter], Launch);
			}
			if (E.Kind != EMatchEvent::Point) continue;
			++Count;
			++Serves[Server];
			OnServe[Server] += E.Player == Server;
			Winners[E.Player] += E.Player == Game.Hitter;
			TestTrue(TEXT("Every awarded point has an explanation"), Game.PointReason != EPointReason::None);
		}
	}
	TestTrue(TEXT("Completed a full game"), Game.Phase == EPhase::GameOver && Count == Game.Score[0] + Game.Score[1]);
	for (int32 P : {0, 1})
	{
		const FGameRecord& Record = Game.Records[P];
		TestEqual(TEXT("Only points played on own service"), Record.Served, Serves[P]);
		TestEqual(TEXT("Points won serving"), Record.WonOnServe, OnServe[P]);
		TestEqual(TEXT("Points won on own blade"), Record.Unreturned, Winners[P]);
		TestTrue(TEXT("Fastest legal shot"), Fastest[P] > 0. && FMath::IsNearlyEqual(Record.Fastest, Fastest[P]));
	}
	Game.Rematch(7);
	for (const auto& Record : Game.Records)
		TestTrue(TEXT("Rematch clears the record"), Record.Served == 0 && Record.WonOnServe == 0 && Record.Unreturned == 0 && Record.Fastest == 0.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyPhoneTossTest, "Rally.Match.PhoneTossReach", TestFlags)
bool FRallyPhoneTossTest::RunTest(const FString&)
{
	for (int32 Server : { 0, 1 })
	{
		FMatch Game(7, false);
		Game.Server = Server;
		if (Server == 1) Game.Bodies[1].Position = -Game.Bodies[0].Position;
		FPlayerInput Inputs[2];
		FPlayerInput& Phone = Inputs[Server];
		Phone.Pose.bTracked = true;
		// Draw back during setup and tap while the last step settles.
		FVector Palm = FVector::ZeroVector;
		double Drift = 0.;
		for (int32 I = 0; I < 200; ++I)
		{
			Phone.Pose.Draw = FMath::SmoothStep(.15, .30, I * FMatch::TickSeconds);
			Phone.Pose.Offset.X = -.15 * Phone.Pose.Draw;
			Phone.bMainPressed = I == 96;
			const FVector Last = Game.Ball.Position;
			Game.Tick(Inputs[0], Inputs[1]);
			if (I == 96)
			{
				Palm = Game.Ball.Position;
				TestTrue(TEXT("The hand can present the ball while the feet finish the step"),
					Game.Phase == EPhase::Toss && (Palm - Last).Size() < .005 &&
					-Palm.X * FMatch::Direction(Server) > Court::HalfLength + .18);
			}
			if (I > 96) Drift = FMath::Max(Drift, (Game.Ball.Position - Palm).Size2D());
		}
		TestTrue(TEXT("The settling step cannot drag the rising toss sideways"), Drift < .001);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyTossTest, "Rally.Match.Toss", TestFlags)
bool FRallyTossTest::RunTest(const FString&)
{
	for (double Speed : {.52, .62, .74})
	{
		for (int32 P : {0, 1})
		{
			FMatch Game(3, false);
			Game.SetBallSpeed(Speed);
			Game.Server = P;
			const double Dir = FMatch::Direction(P);
			FVector Release = FVector::ZeroVector;
			double Peak = 0., Fall = 0.;
			bool bLegal = true;
			FPlayerInput Inputs[2];
			for (int32 I = 0; I < 4 * 240 && Game.Phase != EPhase::Rally; ++I)
			{
				FPlayerInput& Player = Inputs[P];
				Player.bMainPressed = I == 120;
				if (Game.Phase == EPhase::Toss)
				{
					const auto& Ball = Game.Ball;
					if (Game.PhaseTime >= FMatch::TossLead - 1.e-6)
					{
						if (Release.IsZero()) Release = Ball.Position;
						bLegal &= Ball.Spin.IsZero() && (Ball.Position - Release).Size2D() < .001;
						Peak = FMath::Max(Peak, Ball.Position.Z);
						Fall = -Ball.Velocity.Z;
					}
					bLegal &= -Dir * Ball.Position.X > Court::HalfLength && Ball.Position.Z > Court::BallRadius;
					if (Game.PhaseTime > FMatch::TossLead + Game.Real(FMatch::TossFlight) - .12)
					{
						Player.Swing.Id = 1;
						Player.Swing.bFinished = true;
						Player.Swing.Velocity = FVector(2.6, .3, .5);
					}
				}
				Game.Tick(Inputs[0], Inputs[1]);
			}
			AddInfo(FString::Printf(TEXT("P%d at %.2fx toss rise %.1f cm, contact %.1f cm above court"),
				P + 1, Speed, 100. * (Peak - Release.Z), 100. * Game.Ball.Position.Z));
			TestTrue(TEXT("Stationary horizontal release, vertical unspun toss behind the line"),
				bLegal && !Release.IsZero() && Peak - Release.Z >= .16);
			TestTrue(TEXT("Strike a falling ball at a playable height"),
				Game.Phase == EPhase::Rally && Game.Hitter == P && Fall > 0. &&
				Game.Ball.Position.Z > .1 && Game.Ball.Position.Z < .3 && -Dir * Game.Ball.Position.X > Court::HalfLength);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyTwoPeopleTest, "Rally.Match.TwoPeople", TestFlags)
/** Two equal people must get an equal game from either end, and the computer must be able to step in and out. */
bool FRallyTwoPeopleTest::RunTest(const FString&)
{
	// Four matches side by side, 600 points in all.
	constexpr int32 Matches = 4;
	struct FCount { int32 Won[2] = {}, Strikes[2] = {}, Contacts = 0, Games = 0; bool bStuck = false; };
	FCount Counts[Matches];
	TArray<TUniquePtr<FMatch>> Played;
	TArray<FSimulatedPerson> Folk;
	for (int32 M = 0; M < Matches; ++M)
	{
		Played.Add(MakeUnique<FMatch>(12 + M, false));
		for (int32 P : { 0, 1 }) Folk.Emplace_GetRef(31 + P + 10 * M, 0.12, 5., 1.6).Me = P;
	}
	ParallelFor(Matches, [&](int32 M)
	{
		FMatch& Match = *Played[M];
		FCount& N = Counts[M];
		double Quiet = 0.;
		while (N.Won[0] + N.Won[1] < 600 / Matches)
		{
			const FPlayerInput First = Folk[2 * M].Step(Match);
			Match.Tick(First, Folk[2 * M + 1].Step(Match));
			if ((Quiet += FMatch::TickSeconds) > 12.) { N.bStuck = true; return; }
			for (const FMatchEvent& E : Match.TakeEvents())
			{
				Quiet = 0.;
				N.Contacts += E.Kind == EMatchEvent::Contact;
				N.Games += E.Kind == EMatchEvent::Game;
				if (E.Kind == EMatchEvent::Strike) ++N.Strikes[E.Player];
				if (E.Kind == EMatchEvent::Point) ++N.Won[E.Player];
			}
		}
	});
	int32 Won[2] = {}, Strikes = 0, Games = 0;
	for (const FCount& N : Counts)
	{
		if (N.bStuck) { AddError(TEXT("The match got stuck")); return false; }
		for (int32 P : { 0, 1 }) { Won[P] += N.Won[P]; Strikes += N.Strikes[P]; }
		Games += N.Games;
		TestTrue(TEXT("each contact becomes a strike"), FMath::Abs(N.Contacts - N.Strikes[0] - N.Strikes[1]) <= 1);
	}
	const double Share = double(Won[0]) / (Won[0] + Won[1]);
	AddInfo(FString::Printf(TEXT("Near end wins %.0f%% of points, %.1f strikes per point, %d games"), 100. * Share, double(Strikes) / (Won[0] + Won[1]), Games));
	TestTrue(TEXT("neither end has an advantage"), Share > 0.43 && Share < 0.57);
	TestTrue(TEXT("there are real rallies"), Strikes >= 4 * (Won[0] + Won[1]));
	FMatch& Match = *Played[0];
	FSimulatedPerson* People = &Folk[0];

	// The second person leaves. The far side must go on by itself.
	Match.SetComputer(true);
	int32 Far = 0;
	for (int32 I = 0; I < 240 * 60; ++I)
	{
		Match.Tick(People[0].Step(Match), {});
		for (const FMatchEvent& E : Match.TakeEvents()) Far += E.Kind == EMatchEvent::Strike && E.Player == 1;
	}
	TestTrue(TEXT("the computer takes over"), Far > 3);

	// The first phone drops out and comes back, counting its swings from one again. Every swing must still count.
	FSimulatedPerson Back(31, 0.03, 5.6, 0.5);
	Match.ChangeControls(0);
	int32 Returned = 0;
	for (int32 I = 0; I < 240 * 60; ++I)
	{
		Match.Tick(Back.Step(Match), {});
		for (const FMatchEvent& E : Match.TakeEvents()) Returned += E.Kind == EMatchEvent::Strike && E.Player == 0;
	}
	TestTrue(TEXT("a phone that comes back can play"), Returned > 10);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyChoiceTest, "Rally.Match.PoorChoiceCostsFeet", TestFlags)
/** Playing everything with the backhand still puts the ball on the table. What it costs is position, and it costs both ends the same. */
bool FRallyChoiceTest::RunTest(const FString&)
{
	struct FCount { int32 Easy = 0, Awkward = 0, In = 0, Out = 0; double EasyOff = 0., AwkwardOff = 0.; };
	FCount Counts[20];
	ParallelFor(20, [&](int32 M)
	{
		const int32 Me = M % 2;
		FMatch Match(70 + M / 2, false);
		FSimulatedPerson People[2] = { { 41 + M / 2, .04, 5., 1. }, { 61 + M / 2, .04, 5., 1. } };
		People[1].Me = 1;
		People[Me].Wing = -1;
		FCount& N = Counts[M];
		bool bAwkward = false, bOwn = false;
		for (int32 I = 0; I < 240 * 240; ++I)
		{
			const FPlayerInput First = People[0].Step(Match);
			Match.Tick(First, People[1].Step(Match));
			for (const FMatchEvent& E : Match.TakeEvents())
			{
				if (E.Kind == EMatchEvent::Strike && E.Player == Me && Match.RallyLength > 1)
				{
					bOwn = true;
					bAwkward = Match.Bodies[Me].Strain > .5;
					if (bAwkward)
					{
						const FShotProbe Probe = ProbeShot(Match.Ball, FMatch::Direction(Me));
						++(Probe.NetClearance > 0. && Probe.Depth > 0. && Probe.Depth < Court::HalfLength && FMath::Abs(Probe.Across) < Court::HalfWidth ? N.In : N.Out);
					}
				}
				else if (E.Kind == EMatchEvent::Strike && E.Player != Me && bOwn)
				{
					// Where the other one finds them.
					const double Off = FMath::Abs(Match.Bodies[Me].Position.Y * FMatch::Direction(Me) + .09);
					++(bAwkward ? N.Awkward : N.Easy);
					(bAwkward ? N.AwkwardOff : N.EasyOff) += Off;
					bOwn = false;
				}
				else if (E.Kind == EMatchEvent::Point) bOwn = false;
			}
		}
	});
	for (int32 Me : { 0, 1 })
	{
		FCount T;
		for (int32 M = Me; M < 20; M += 2)
		{
			const FCount& N = Counts[M];
			T.Easy += N.Easy; T.Awkward += N.Awkward; T.In += N.In; T.Out += N.Out; T.EasyOff += N.EasyOff; T.AwkwardOff += N.AwkwardOff;
		}
		const double Easy = T.EasyOff / FMath::Max(1, T.Easy), Awkward = T.AwkwardOff / FMath::Max(1, T.Awkward);
		AddInfo(FString::Printf(TEXT("%s end: %d of %d poor choices land. Off the middle %.2f m after one, %.2f m otherwise"),
			Me ? TEXT("Far") : TEXT("Near"), T.In, T.In + T.Out, Awkward, Easy));
		TestTrue(TEXT("There were poor choices to look at"), T.Awkward > 40);
		TestTrue(TEXT("A poor choice still goes over"), T.In > .93 * (T.In + T.Out));
		TestTrue(TEXT("It leaves the player out of position"), Awkward > Easy + .15);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyCameraTest, "Rally.View.Camera", TestFlags)
/** The camera drifts with its player, slowly, and never loses the ball, the opponent or the paddle while a point is on. Alone, and in each half of a shared screen. */
bool FRallyCameraTest::RunTest(const FString&)
{
	struct FView { const TCHAR* Name; int32 Player; double Aspect, Zoom; };
	for (const FView& Screen : { FView{ TEXT("whole screen"), 0, 16. / 10., 1. }, FView{ TEXT("left half"), 0, 8. / 10., FRallyCamera::HalfScreen }, FView{ TEXT("right half"), 1, 8. / 10., FRallyCamera::HalfScreen } })
	{
		const double Dir = FMatch::Direction(Screen.Player);
		constexpr int32 Every = 4;
		constexpr double Frame = Every * FMatch::TickSeconds;
		int32 Frames = 0, BallLost = 0, OtherLost = 0, PaddleLost = 0;
		double Left = 0., Right = 0., Fastest = 0., Turning = 0., Jolt = 0.;
		// One match can hold a rare run of high lobs, so judge three together.
		for (int32 Game = 0; Game < 3; ++Game)
		{
			FMatch Match(21 + Game, Screen.Zoom == 1.);
			FSimulatedPerson People[2] = { { 8 + Game, 0.05, 5.6, 1.5 }, { 9 + Game, 0.05, 5.6, 1.5 } };
			People[1].Me = 1;
			FRallyCamera Camera;
			Camera.Player = Screen.Player;
			Camera.Zoom = Screen.Zoom;
			Camera.Cut(Match);
			double LastRate = 0.;
			FVector LastEye = Camera.Eye;
			FRotator LastAim = (Camera.Look - Camera.Eye).Rotation();
			for (int32 I = 0; I < 240 * 300; ++I)
			{
				const FPlayerInput First = People[0].Step(Match);
				Match.Tick(First, People[1].Step(Match));
				Match.TakeEvents();
				if (I % Every) continue;
				Camera.Update(Match, Frame);
				const FRotator Aim = (Camera.Look - Camera.Eye).Rotation();
				const double Rate = FMath::RadiansToDegrees(Aim.Quaternion().AngularDistance(LastAim.Quaternion())) / Frame;
				const double Speed = FVector::Dist(Camera.Eye, LastEye) / Frame;
				LastEye = Camera.Eye;
				LastAim = Aim;
				if (Camera.JustCut() || Match.Phase != EPhase::Rally || I < 240) { LastRate = Rate; continue; }
				++Frames;
				Fastest = FMath::Max(Fastest, Speed);
				Turning = FMath::Max(Turning, Rate);
				Jolt = FMath::Max(Jolt, FMath::Abs(Rate - LastRate));
				LastRate = Rate;
				Left = FMath::Min(Left, Camera.Eye.Y);
				Right = FMath::Max(Right, Camera.Eye.Y);
				const double Wide = FMath::Tan(FMath::DegreesToRadians(0.5 * Camera.FieldOfView)), High = Wide / Screen.Aspect;
				const auto Inside = [&](double X, double Y, double Z)
				{
					const FVector V = Aim.UnrotateVector(FVector(X * Dir, Y * Dir, Z) - Camera.Eye);
					return V.X > 0. && FMath::Abs(V.Y) < Wide * V.X && FMath::Abs(V.Z) < High * V.X;
				};
				const FVector& Ball = Match.Ball.Position;
				BallLost += FMath::Abs(Ball.X) < 2.2 && FMath::Abs(Ball.Y) < 1.1 && !Inside(Ball.X, Ball.Y, Ball.Z);
				const FVector2D Other = Match.Bodies[1 - Screen.Player].Position, Own = Match.Bodies[Screen.Player].Position;
				OtherLost += FMath::Abs(Other.X) < 3. && !Inside(Other.X, Other.Y, 0.85);
				PaddleLost += FMath::Abs(Own.X) < 2.6 && !Inside(Own.X + .35 * Dir, Own.Y, 0.05);
			}
		}
		AddInfo(FString::Printf(TEXT("%s: drifts from %.2f to %.2f m, at most %.2f m/s and %.0f degrees a second, changing by %.1f a frame. Out of the picture: ball %.1f%%, opponent %.1f%%, paddle %.1f%%"),
			Screen.Name, Left, Right, Fastest, Turning, Jolt, 100. * BallLost / Frames, 100. * OtherLost / Frames, 100. * PaddleLost / Frames));
		TestTrue(TEXT("it moves with its player"), Right - Left > .25);
		TestTrue(TEXT("it drifts and never chases"), Fastest < 1.6 && Turning < 24.);
		TestTrue(TEXT("it never jerks"), Jolt < 3.);
		TestTrue(TEXT("the ball stays in the picture"), BallLost < 0.015 * Frames);
		TestTrue(TEXT("the opponent stays in the picture"), OtherLost < 0.02 * Frames);
		TestTrue(TEXT("the player sees their own paddle"), PaddleLost < 0.03 * Frames);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyCrowdTest, "Rally.View.Crowd", TestFlags)
/** The guests clap for every point, get up only for the good ones, and are quiet from the toss until the point ends. */
bool FRallyCrowdTest::RunTest(const FString&)
{
	FMatch Match(21, true);
	FSimulatedPerson Person{ 8, 0.05, 5.6, 1.5 };
	FCrowd Guests;
	int32 Points = 0, Cheers = 0, Claps = 0;
	double Calm = 1., Wild = 0.;
	for (int32 I = 0; I < 240 * 420 && Match.Phase != EPhase::GameOver; ++I)
	{
		Match.Tick(Person.Step(Match), {});
		for (const FMatchEvent& Event : Match.TakeEvents())
		{
			const FCrowd::ESound Sound = Guests.Hear(Match, Event);
			if (Event.Kind != EMatchEvent::Point) continue;
			++Points;
			const FHighlight Point = FHighlight::From(Match);
			TestTrue(TEXT("Thrill stays between 0 and 1"), Point.Thrill >= 0. && Point.Thrill <= 1.);
			TestTrue(TEXT("Every point is heard"), Sound == FCrowd::ESound::Clap || Sound == FCrowd::ESound::Cheer);
			TestTrue(TEXT("A long rally is always special"), Match.RallyLength < FHighlight::Long || Point.Kind != EHighlight::None);
			(Sound == FCrowd::ESound::Cheer ? Cheers : Claps)++;
			(Sound == FCrowd::ESound::Cheer ? Wild : Calm) = Sound == FCrowd::ESound::Cheer ? FMath::Max(Wild, Point.Thrill) : FMath::Min(Calm, Point.Thrill);
		}
		Guests.Update(Match, FMatch::TickSeconds);
		const bool bLive = Match.Phase == EPhase::Rally && Match.PhaseTime > .6 && Match.RallyLength > 1;
		if (bLive && (Guests.Clapping > .35 || Guests.Cheering > .2)) { AddError(TEXT("They clapped through a rally")); return false; }
	}
	TestTrue(TEXT("Most of a game was played"), Points >= 7);
	TestTrue(TEXT("Some points are ordinary"), Claps > 0);
	AddInfo(FString::Printf(TEXT("%d points, %d cheers, thrill %.2f to %.2f"), Points, Cheers, Calm, Wild));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyLobViewTest, "Rally.View.Lob", TestFlags)
bool FRallyLobViewTest::RunTest(const FString&)
{
	double Highest = 0., Edge = 0.;
	FString Worst;
	for (int32 Steps : { 2, 4, 8 })
	for (double Zoom : { 1., FRallyCamera::HalfScreen })
	for (double Direction : { 1., -1. })
	for (double Up : { 5.9, 7., 7.6 })
	{
		FMatch Match(42, false);
		Match.Phase = EPhase::Rally;
		Match.Ball = { FVector(-1.65 * Direction, .38, .22), FVector::ZeroVector, FVector(0., 70. * Direction, 0.) };
		FRallyCamera Camera;
		Camera.Zoom = Zoom;
		Camera.Cut(Match);
		Match.Ball.Velocity = FVector(3.3 * Direction, -.2, Up);
		const double Aspect = Zoom == 1. ? 1.6 : .8;
		for (int32 I = 0; I < 720; ++I)
		{
			Fly(Match.Ball, Match.BallSeconds(FMatch::TickSeconds));
			if (Match.Ball.Position.Z < Court::BallRadius || FMath::Abs(Match.Ball.Position.X) > 2.4) break;
			if ((I + 1) % Steps != 0) continue;
			Camera.Update(Match, Steps * FMatch::TickSeconds);
			const FVector V = (Camera.Look - Camera.Eye).Rotation().UnrotateVector(Match.Ball.Position - Camera.Eye);
			const double Half = V.X * FMath::Tan(FMath::DegreesToRadians(.5 * Camera.FieldOfView)) / Aspect;
			Highest = FMath::Max(Highest, Match.Ball.Position.Z);
			if ((FMath::Abs(V.Z) + .03) / Half > Edge)
			{
				Edge = (FMath::Abs(V.Z) + .03) / Half;
				Worst = FString::Printf(TEXT("zoom %.2f, direction %.0f, up %.1f, %.2f s in, ball %s, %s edge"), Zoom, Direction, Up, I / 240.,
					*Match.Ball.Position.ToCompactString(), V.Z > 0. ? TEXT("top") : TEXT("bottom"));
			}
		}
	}
	AddInfo(FString::Printf(TEXT("Lobs up to %.2f m above the net base use %.1f%% of the vertical half-frame. Tightest: %s"), Highest, Edge * 100., *Worst));
	TestTrue(TEXT("Full and split views keep the entire lob in frame"), Edge < .99 && Highest > 2.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyServeViewTest, "Rally.View.Serve", TestFlags)
bool FRallyServeViewTest::RunTest(const FString&)
{
	for (double Zoom : {1., FRallyCamera::HalfScreen})
	{
		for (int32 P : {0, 1})
		{
			FMatch Game(31, false);
			Game.Server = P;
			FRallyCamera Camera;
			Camera.Player = P;
			Camera.Zoom = Zoom;
			Camera.Cut(Game);
			const double Dir = FMatch::Direction(P);
			double Least = 100.;
			int32 Frames = 0;
			for (int32 I = 0; I < 240 * 4; ++I)
			{
				FPlayerInput Inputs[2];
				Inputs[P].bMainPressed = I == 300;
				Game.Tick(Inputs[0], Inputs[1]);
				if (I % 4) continue;
				Camera.Update(Game, 1. / 60.);
				if (Game.Phase != EPhase::Toss) continue;
				const FRotator Aim = (Camera.Look - Camera.Eye).Rotation();
				const FVector Ball = Aim.UnrotateVector(Game.Ball.Position * FVector(Dir, Dir, 1.) - Camera.Eye);
				const FVector Post = Aim.UnrotateVector(FVector(0., -Court::NetHalfWidth, Court::NetHeight) - Camera.Eye);
				const double Width = FMath::Abs(Ball.Y - Ball.X * Post.Y / Post.X);
				Least = FMath::Min(Least, Width / (2. * Court::BallRadius));
				++Frames;
			}
			AddInfo(FString::Printf(TEXT("P%d %.2fx: %.1f ball widths to post"), P + 1, Zoom, Least));
			TestTrue(TEXT("Toss clears the near post in the serving player's view"), Frames > 35 && Least > 1.25);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyCrossoverTest, "Rally.Match.Crossovers", TestFlags)
bool FRallyCrossoverTest::RunTest(const FString&)
{
	// At both ends, prepare on the wrong rubber, then roll over into the
	// opposite stroke just as the swing begins. Include a delayed first sample.
	for (const double Speed : { 0.62, 1. })
	{
		FMatchTuning Tuning;
		Tuning.BallTimeScale = Speed;
		FMatch Match(9, false, Tuning);
		FPlayerInput Pad[2];
		int32 Attempts[2] = {}, Hits[2] = {}, Backhands[2] = {};
		int32 Id[2] = {};
		bool bStarted[2] = {};
		for (int32 Frame = 0; Frame < 240 * 240; ++Frame)
		{
			for (int32 P = 0; P < 2; ++P)
			{
				FPlayerInput& Input = Pad[P];
				const FPlayerBody& Body = Match.Bodies[P];
				Input.bMainPressed = Match.Phase == EPhase::Serve || Match.Phase == EPhase::GameOver;
				const bool bServe = Match.Phase == EPhase::Toss && Match.Server == P;
				const bool bReturn = Match.Phase == EPhase::Rally && Match.Hitter != P && Body.Plan.bValid;
				if (!bServe && !bReturn) { bStarted[P] = false; continue; }
				if (bStarted[P]) continue;
				const bool bForehand = bServe || Attempts[P] % 2 == 0;
				Input.Pose.Face.X = bForehand ? -1. : 1.;
				if (bServe ? Match.PhaseTime < 0.56 : Match.Real(Body.Plan.Time) > 0.105) continue;
				bStarted[P] = true;
				Input.Pose.Face.X *= -1.;
				Input.Swing = {};
				Input.Swing.Id = ++Id[P];
				Input.Swing.bFinished = true;
				Input.SwingAgeAtRead = 0.025;
				Input.Swing.bForehand = bForehand;
				Input.Swing.Face = Input.Pose.Face;
				Input.Swing.Velocity = FVector(2.6, (Attempts[P] % 4 < 2 ? 0.52 : -0.52), 0.65);
				Attempts[P] += bReturn;
			}
			Match.Tick(Pad[0], Pad[1]);
			for (const FMatchEvent& E : Match.TakeEvents())
			{
				if (E.Kind != EMatchEvent::Strike || Match.RallyLength == 1) continue;
				++Hits[E.Player];
				Backhands[E.Player] += !Match.Bodies[E.Player].bForehand;
			}
		}
		for (int32 P = 0; P < 2; ++P)
		{
			AddInfo(FString::Printf(TEXT("Speed %.2f, end %d, crossovers %d/%d, %d backhands"), Speed, P, Hits[P], Attempts[P], Backhands[P]));
			TestTrue(TEXT("Timed changes of side register"), Attempts[P] > 45 && Hits[P] >= 0.94 * Attempts[P] && Hits[P] <= Attempts[P]);
			// Keep the quarter boundaries exact even when the number of shots is odd.
			TestTrue(TEXT("Both wings actually played"), 4 * Backhands[P] > Hits[P] && 4 * Backhands[P] < 3 * Hits[P]);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyReloadTest, "Rally.Match.PullbackAndReturn", TestFlags)
bool FRallyReloadTest::RunTest(const FString&)
{
	FMatch Match(7, false);
	FPlayerInput Server, Receiver;
	Receiver.Pose.bTracked = true;
	bool bBooked = false, bReleased = false, bReplaced = false;
	for (int32 Tick = 0; Tick < 240 * 5; ++Tick)
	{
		Server.bMainPressed = Tick == 90;
		if (Match.Phase == EPhase::Toss && Match.PhaseTime > 0.6)
		{
			Server.Swing.Id = 1;
			Server.Swing.Velocity = FVector(2.3, 0., 0.);
		}
		const FPlayerBody& Body = Match.Bodies[1];
		if (Body.Plan.bValid)
		{
			const double Until = Match.Real(Body.Plan.Time);
			if (Receiver.Swing.Id == 0 && Until < 0.30)
			{
				Receiver.Swing.Id = 1;
				Receiver.bSwinging = true;
				Receiver.Swing.Velocity = FVector(0.83, 0., 0.);
			}
			if (Until < 0.25 && Receiver.Swing.Id == 1)
			{
				Receiver.bSwinging = false;
				Receiver.Swing.bWithdrawn = true;
			}
			if (Until < 0.12 && Receiver.Swing.Id == 1)
			{
				Receiver.Swing = {};
				Receiver.Swing.Id = 2;
				Receiver.bSwinging = true;
				Receiver.Swing.bForehand = false;
				Receiver.Swing.Velocity = FVector(5., 0., 1.);
				// Fastest as it gets there. A swing that is already over would meet the ball with less.
				Receiver.Swing.PeakTime = Receiver.Swing.SampleTime = .10;
			}
		}
		Match.Tick(Server, Receiver);
		if (Receiver.Swing.Id == 1)
		{
			bBooked |= Body.Meeting.bValid;
			bReleased |= bBooked && Receiver.Swing.bWithdrawn && !Body.Meeting.bValid;
		}
		if (Match.RallyLength == 2)
		{
			bReplaced = Receiver.Swing.Id == 2 && Body.StrikeVelocity.Size() > 4.;
			break;
		}
	}
	TestTrue(TEXT("A pullback frees the booked intercept"), bBooked && bReleased);
	TestTrue(TEXT("Only the new forward stroke hits"), bReplaced);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyServeGatherTest, "Rally.Match.PhoneServeGather", TestFlags)
bool FRallyServeGatherTest::RunTest(const FString&)
{
	for (bool bBackhand : { false, true })
	{
		FMatch Game(17, false);
		FPlayerInput Phone;
		Phone.Pose.bTracked = true;
		bool bEarly = false, bContact = false, bOwn = false, bLegal = false;
		for (int32 I = 0; I < 4 * 240; ++I)
		{
			Phone.bMainPressed = I == 120;
			if (Game.Phase == EPhase::Toss)
			{
				// A forward gather on the rising toss must neither reserve
				// contact nor compete with a softer, deliberate cut.
				if (Game.PhaseTime > .37 && !Phone.Swing.Id)
				{
					Phone.Swing.Id = 1;
					Phone.Swing.Velocity = { 3.1, 0., .4 };
					Phone.bSwinging = true;
				}
				if (Game.PhaseTime > .46) Phone.bSwinging = false;
				if (Game.PhaseTime > .73 && Phone.Swing.Id == 1)
				{
					Phone.Swing.Id = 2;
					Phone.Swing.bForehand = !bBackhand;
					Phone.Swing.Face = FVector(.6, 0., .8) * (bBackhand ? -1. : 1.);
					Phone.Swing.Velocity = { 1.6, -.45, -1.2 };
					Phone.Swing.bBrush = true;
				}
			}
			Game.Tick(Phone, {});
			const auto& Body = Game.Bodies[0];
			bEarly |= Phone.Swing.Id == 1 && Body.Meeting.bValid;
			for (const auto& E : Game.TakeEvents())
			{
				if (E.Kind == EMatchEvent::Strike)
				{
					bContact = Body.bForehand != bBackhand && Body.Path.bForehand == Body.bForehand &&
						Game.Ball.Spin.Y < -100. && Body.StrikeNormal.Z > .9;
				}
				if (E.Kind == EMatchEvent::TableBounce && E.Position.X < 0.) bOwn = true;
				if (E.Kind == EMatchEvent::TableBounce && bOwn && E.Position.X > 0.) bLegal = true;
			}
			if (Game.Phase == EPhase::PointOver || bLegal) break;
		}
		TestFalse(TEXT("The early gather never books the toss"), bEarly);
		TestTrue(TEXT("The chosen rubber takes the falling toss"), bContact);
		TestTrue(TEXT("The cut bounces on both halves"), bLegal);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyServeRecordingTest, "Rally.Match.RecordedServes", TestFlags)
bool FRallyServeRecordingTest::RunTest(const FString&)
{
	TArray<FPaddleSample> Samples;
	if (!Replay::Load(Samples, true))
	{
		AddWarning(TEXT("NOT RUN: set RALLY_RECORDING to a recording"));
		return true;
	}
	// The recording contains motion, no taps. Tap 750 ms before each
	// labelled cut or pendulum sweep, then use only the live input path.
	FSwingReader Reader;
	int32 Index = 0;
	Replay::FServeStats Stats;
	for (const Replay::FBlock& Block : Replay::Blocks())
	for (const double Peak : Block.IsServe() ? Block.Peaks : TArray<double>())
	{
		++Stats.Serves;
		FMatch Match(7, false);
		FPlayerInput Input;
		bool bTapped = false, bOwn = false;
		for (double T = Peak - 1.15; T < Peak + 1.65; T += FMatch::TickSeconds)
		{
			if (T < Peak + 0.40)
			{
				while (Samples.IsValidIndex(Index) && Samples[Index].Time <= T)
				{
					const FPaddleSample& S = Samples[Index++];
					Reader.Add(S, S.Time, Match.Phase == EPhase::Toss);
					if (!Reader.IsReady() && Replay::CanCentre(S.Time)) Reader.Recentre();
				}
			}
			Input.Swing = Reader.Swing();
			Input.Pose = Reader.Pose(0.);
			Input.bSwinging = Reader.IsSwinging();
			Input.SwingAgeAtRead = Reader.SwingAge(T);
			Input.bMainPressed = !bTapped && T >= Peak - 0.75;
			bTapped |= Input.bMainPressed;
			Match.Tick(Input, {});
			for (const FMatchEvent& E : Match.TakeEvents())
			{
				if (E.Kind == EMatchEvent::Strike)
				{
					Stats.Strike(Block, Match.Ball.Spin, T - Peak);
					AddInfo(FString::Printf(TEXT("%s %.2f at %+.3f s, spin %.1f %.1f, %.1f cm high, hand %s, rubber %s"),
						Block.Name, Peak, T - Peak, Match.Ball.Spin.Y, Match.Ball.Spin.Z, 100. * Match.Ball.Position.Z,
						*Input.Swing.Velocity.ToCompactString(), *Match.Bodies[0].Path.Velocity.ToCompactString()));
				}
				if (E.Kind == EMatchEvent::TableBounce && E.Position.X < 0.) bOwn = true;
				else if (E.Kind == EMatchEvent::TableBounce && bOwn && E.Position.X > 0.) { ++Stats.Legal; bOwn = false; }
			}
			if (Match.Phase == EPhase::PointOver) break;
		}
	}
	Stats.Check(*this, TEXT("Recorded serves"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyRematchTest, "Rally.Match.RematchStance", TestFlags)
bool FRallyRematchTest::RunTest(const FString&)
{
	for (int32 Winner : { 0, 1 })
	{
		FMatch Match(113, false);
		Match.Phase = EPhase::PointOver;
		Match.PointWinner = Winner;
		Match.Score[Winner] = 7;
		Match.Ball.Position = FVector(-3., -1., 0.25);
		Match.Bodies[0].Position = { -2., 0.8 };
		Match.Bodies[1].Position = { 2.1, -1.1 };
		FPlayerInput First, Second;
		for (int32 Step = 0; Step < 650; ++Step) Match.Tick(First, Second);
		const int32 Server = 1 - Winner;
		TestTrue(TEXT("The loser is in the corner before a rematch"), Match.PreparingServe(Server));
		const FVector2D Feet = Match.Bodies[Server].Position;
		First.bMainPressed = true;
		Match.Tick(First, Second);
		TestTrue(TEXT("One tap resets scores and starts the next game"), Match.Phase == EPhase::Serve &&
			Match.Score[0] == 0 && Match.Score[1] == 0 && Match.Server == Server);
		TestTrue(TEXT("No teleport on rematch"), FVector2D::Distance(Feet, Match.Bodies[Server].Position) < .001);
		TestTrue(TEXT("Ball already presented above the end line"), -FMatch::Direction(Server) * Match.Ball.Position.X > Court::HalfLength &&
			FMath::Abs(Match.Ball.Position.Y + .525 * FMatch::Direction(Server)) < .025 && Match.Ball.Position.Z > .1);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyFreeContactTest, "Rally.Match.FreeSwingContact", TestFlags)
bool FRallyFreeContactTest::RunTest(const FString&)
{
	int32 Free = 0, Caught = 0, Strikes = 0;
	double WorstFree = 0., WorstAssisted = 0.;
	double WorstContact = 0., WorstFace = 0.;
	double WorstDraw = 0., WorstTime = 0.;
	int32 PastRubber = 0, PartialTicks = 0, Hurried = 0;
	// The usual 130 ms timing spread rarely leaves the full playable arc.
	// Also try genuinely early and late hands and check the very same
	// rubber and display errors, including the unassisted swings.
	for (double TimingSpread : {.13, .26})
	for (int32 Seed : {5, 13, 19, 35, 145})
	{
		FMatch Match(Seed);
		FSimulatedPerson Player(73 + Seed, TimingSpread, 4.6, 1.3);
		FBallFrame Frame;
		int32 LastId[2] = {};
		for (int32 I = 0; I < 240 * 300; ++I)
		{
			const double Step = Match.BallSeconds(FMatch::TickSeconds), Pace = Match.Real(1.);
			const FMeeting Before[2] = { Match.Bodies[0].Meeting, Match.Bodies[1].Meeting };
			for (int32 P : {0, 1})
			{
				if (Before[P].bValid && Before[P].bFreeSwing && Before[P].Id != LastId[P])
				{
					LastId[P] = Before[P].Id;
					++Free;
				}
			}
			Frame.Begin(Match.Ball, FQuat::Identity, Step);
			Match.Tick(Player.Step(Match), {});
			const TArray<FMatchEvent> Events = Match.TakeEvents();
			double LastTime = 0.;
			for (const FMatchEvent& E : Events)
			{
				if (E.FlightTime < 0.) continue;
				if (!(LastTime <= E.FlightTime && E.FlightTime <= Step + 1.e-10))
				{
					AddError(TEXT("Surface and blade contacts must be ordered within a single physics step"));
					return false;
				}
				LastTime = E.FlightTime;
				Frame.Impact(E.FlightTime, E.Position, E.SpinAfter);
			}
			for (const FMatchEvent& E : Events)
			{
				if (E.Kind == EMatchEvent::Strike && Before[E.Player].bValid && Before[E.Player].In > 1.5 * FMatch::TickSeconds) ++Hurried;
				if (E.Kind == EMatchEvent::Contact)
				{
					const FPlayerBody& Body = Match.Bodies[E.Player];
					const double Error = FVector::Dist(E.Position + Court::BallRadius * Body.StrikeNormal, Body.StrikePoint);
					WorstContact = FMath::Max(WorstContact, Error);
					PastRubber += Error > .001;
					PartialTicks += Body.SinceStrike > 0. && Body.SinceStrike < FMatch::TickSeconds;
					WorstFace = FMath::Max(WorstFace, FMath::Abs(BladeGap(Body.Path.Sample(0.), Body.StrikePoint)));
				}
				if (E.Kind == EMatchEvent::Strike || E.Kind == EMatchEvent::TableBounce)
				{
					FVector Display;
					FQuat Turn;
					Frame.Sample(E.FlightTime / Step, Match.Ball.Position, Display, Turn);
					WorstDraw = FMath::Max(WorstDraw, FVector::Dist(Display, E.Position));
					if (E.Kind == EMatchEvent::Strike)
						WorstTime = FMath::Max(WorstTime, FMath::Abs(E.FlightTime + Match.Bodies[E.Player].SinceStrike / Pace - Step));
				}
				// A swing can change its mind on the very last tick. Judge the ones that were due.
				if (E.Kind != EMatchEvent::Strike || !Before[E.Player].bValid || Before[E.Player].In > 1.5 * FMatch::TickSeconds) continue;
				const FMeeting& Aim = Before[E.Player];
				++Strikes;
				Caught += Aim.bFreeSwing;
				const double Error = FVector::Dist(Aim.Position, E.Position);
				double& Worst = Aim.bFreeSwing ? WorstFree : WorstAssisted;
				Worst = FMath::Max(Error, Worst);
			}
		}
	}
	AddInfo(FString::Printf(TEXT("%d hits. %d of %d unassisted attempts connected. Prediction error %.3f mm free, %.3f mm assisted."),
		Strikes, Caught, Free, WorstFree * 1000., WorstAssisted * 1000.));
	AddInfo(FString::Printf(TEXT("Ball centre at first rubber contact: maximum error %.3f mm, %d off by over 1 mm."),
		WorstContact * 1000., PastRubber));
	AddInfo(FString::Printf(TEXT("%d contacts between ticks. Maximum separation from the displayed stroke path %.3f mm."),
		PartialTicks, WorstFace * 1000.));
	TestTrue(TEXT("Exercise split flight steps"), PartialTicks > 0);
	TestTrue(TEXT("The visible ball follows each reversal to the surface"), WorstDraw < .0001);
	TestTrue(TEXT("The animation and outgoing flight share the impact clock"), WorstTime < 1.e-9);
	TestTrue(TEXT("Strike originates one ball radius from the contact patch"), WorstContact < .001);
	TestTrue(TEXT("Animation and collision use the same moment"), WorstFace < .001);
	AddInfo(FString::Printf(TEXT("%d hits came forward on their last tick"), Hurried));
	TestTrue(TEXT("Exercise plenty of hits"), Strikes > 1000);
	TestTrue(TEXT("A hit almost never arrives without warning"), Hurried * 50 < Strikes);
	TestTrue(TEXT("Contact tick prediction within a millimetre"), FMath::Max(WorstFree, WorstAssisted) < .001);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyDeadBallTest, "Rally.Match.DeadBallFalls", TestFlags)
/** The slow clock is for playing the ball. Once the point is over it drops like any other ball. */
bool FRallyDeadBallTest::RunTest(const FString&)
{
	FMatchTuning Tuning;
	Tuning.bExhibition = true;
	FMatch Match(5, true, Tuning);
	int32 Points = 0, Slow = 0;
	double Pace = 0.;
	for (int32 I = 0; I < 240 * 240 && Match.Phase != EPhase::GameOver; ++I)
	{
		const EPhase Before = Match.Phase;
		Match.Tick({}, {});
		if (Match.Phase == EPhase::PointOver && Before != Match.Phase) { ++Points; Pace = Match.BallSeconds(1.); }
		if (Match.Phase != EPhase::PointOver) continue;
		TestTrue(TEXT("It never slows down again"), Match.BallSeconds(1.) >= Pace - 1.e-9);
		Pace = Match.BallSeconds(1.);
		Slow += Match.PhaseTime > .5 && Pace < .97;
	}
	TestTrue(TEXT("Some points were played"), Points > 4);
	TestEqual(TEXT("Half a second later it falls in real time"), Slow, 0);
	return true;
}

#endif
