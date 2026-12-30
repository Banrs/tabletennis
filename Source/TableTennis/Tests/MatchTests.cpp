#include "Tests/TestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/SimulatedPerson.h"

using namespace Rally;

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
	FSimulatedPerson A(77, .127, 5., 1.5), B(65, .036, 5.2, .6, 1);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyRivalSettingsTest, "Rally.Match.RivalSettings", TestFlags)
bool FRallyRivalSettingsTest::RunTest(const FString&)
{
	FMatch Left(337, false), Right(337, false);
	Left.SetRival(ERivalLevel::Expert);
	Right.SetRival(ERivalLevel::Casual);
	FSimulatedPerson Near(242, .08, 4.7, 1.), Far(229, .07, 4.5, .9, 1);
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

#endif
