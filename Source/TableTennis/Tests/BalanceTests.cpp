#include "Tests/TestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ShotAssist.h"
#include "Tests/SimulatedPerson.h"

using namespace Rally;

namespace
{
	struct FSkill
	{
		const TCHAR* Name;
		double Timing, Power, Spread;
		FSimulatedPerson With(int32 Seed) const { return { Seed, Timing, Power, Spread }; }
	};
	/** From a first-timer to somebody good, and one who hits everything as hard as they can. */
	constexpr FSkill Skills[] = { { TEXT("Novice"), .16, 4., 1.4 }, { TEXT("Regular"), .08, 4.6, .9 }, { TEXT("Skilled"), .03, 5.6, .5 }, { TEXT("Wild swinger"), .12, 9., 2. } };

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
	FSeries Results[4];
	SideBySide(4, [&](int32 I) { Results[I] = Play(Skills[I].With(99 + I), 300, 7 + I); });
	for (int32 I = 0; I < 4; ++I)
	{
		const FSeries& S = Results[I];
		AddInfo(FString::Printf(TEXT("%-13s wins %d%% of points, %.1f strikes per point, longest %d, %d%% lost on own serve or its return, %d games"),
			Skills[I].Name, 100 * S.Won / S.Points, double(S.Strikes) / S.Points, S.Longest, 100 * S.Faults / S.Points, S.Games));
		TestFalse(FString::Printf(TEXT("%s never gets stuck"), Skills[I].Name), S.bStuck);
	}
	TestTrue(TEXT("A novice has real rallies"), double(Results[0].Strikes) / Results[0].Points >= 4.);
	TestTrue(TEXT("Skill pays"), Results[2].Won > Results[1].Won && Results[1].Won > Results[0].Won);
	TestTrue(TEXT("Swinging wildly does worse than playing normally"), Results[3].Won < Results[1].Won);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyRivalTest, "Rally.Match.Rival", TestFlags)
bool FRallyRivalTest::RunTest(const FString&)
{
	constexpr int32 Points = 150;
	const TCHAR* Names[] = { TEXT("Casual"), TEXT("Club"), TEXT("Expert") };
	FSeries All[9];
	SideBySide(9, [&](int32 I) { All[I] = Play(Skills[I / 3].With(199 + I / 3), Points, 57 + I / 3, ERivalLevel(I % 3)); });
	int32 Won[3] = {};
	for (int32 Skill = 0; Skill < 3; ++Skill)
	{
		const FSeries* Series = All + 3 * Skill;
		for (int32 I = 0; I < 3; ++I)
		{
			const FSeries& S = Series[I];
			AddInfo(FString::Printf(TEXT("%s vs %s wins %d/%d, %.1f hits/point, %d serve faults"), Skills[Skill].Name,
				Names[I], S.Won, S.Points, S.Strikes / double(Points), S.Faults));
			AddInfo(FString::Printf(TEXT("Winners %d vs %d, CPU returns %.1f m/s, %d%% wide"), S.Winners[0], S.Winners[1],
				S.Pace / FMath::Max(1, S.Feeds), 100 * S.Wide / FMath::Max(1, S.Feeds)));
			TestFalse(TEXT("Matches flow"), S.bStuck);
			TestTrue(TEXT("First return is playable"), S.Strikes > 3 * Points && S.Faults < Points / 20);
			Won[Skill] += S.Won;
		}
		// The most skilled win nearly everything below Expert, so the levels are judged by the other two.
		if (Skill == 2) break;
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
	// People of different skill should have a good game together. The gap is about 42 percentage points over the three
	// levels, and can stray about 5 by luck here.
	const double Gap = 100. * (Won[2] - Won[0]) / (3. * Points);
	AddInfo(FString::Printf(TEXT("A skilled player wins %.0f percentage points more than a novice"), Gap));
	TestTrue(TEXT("Skill counts"), Gap > 25.);
	TestTrue(TEXT("Skill does not decide everything"), Gap < 49.);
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
		for (int32 P : { 0, 1 }) Folk.Emplace(31 + P + 10 * M, 0.12, 5., 1.6, P);
	}
	SideBySide(Matches, [&](int32 M)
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyBlockTest, "Rally.Match.SoftBlock", TestFlags)
bool FRallyBlockTest::RunTest(const FString&)
{
	// How often each way of playing gets the ball back, out of the balls the player had a chance at.
	struct FCount { int32 Chances = 0, Hits = 0, Misses = 0; double Share() const { return double(Hits) / FMath::Max(1, Chances); } };
	FCount Counts[2];
	SideBySide(2, [&](int32 Way)
	{
		FSimulatedPerson Person(31, 0.06, 4.3, 0.5);
		Person.Push = .5 * Way;
		FMatch Match(31);
		FCount& N = Counts[Way];
		bool bChance = false;
		for (int32 I = 0; I < 240 * 900; ++I)
		{
			Match.Tick(Person.Step(Match), {});
			const bool bNow = Match.Phase == EPhase::Rally && Match.Hitter == 1 && Match.Bodies[0].Plan.bValid;
			if (bNow && !bChance) ++N.Chances;
			bChance = bNow;
			for (const FMatchEvent& E : Match.TakeEvents())
			{
				if (E.Kind == EMatchEvent::Strike && E.Player == 0 && Match.RallyLength > 1) ++N.Hits;
				if (E.Kind == EMatchEvent::Whiff && E.Player == 0) ++N.Misses;
			}
		}
	});
	for (const FCount& N : Counts)
		AddInfo(FString::Printf(TEXT("%s: met %d of %d balls, %d misses called"), &N == Counts ? TEXT("swinging") : TEXT("pushing at 0.5 m/s"), N.Hits, N.Chances, N.Misses));
	TestTrue(TEXT("A small push meets the ball nearly as often as a swing"), Counts[1].Share() > 0.9 * Counts[0].Share());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyChoiceTest, "Rally.Match.PoorChoiceCostsFeet", TestFlags)
/** Playing everything with the backhand still puts the ball on the table. What it costs is position, and it costs both ends the same. */
bool FRallyChoiceTest::RunTest(const FString&)
{
	struct FCount { int32 Easy = 0, Awkward = 0, In = 0, Out = 0; double EasyOff = 0., AwkwardOff = 0.; };
	FCount Counts[20];
	SideBySide(20, [&](int32 M)
	{
		const int32 Me = M % 2;
		FMatch Match(70 + M / 2, false);
		FSimulatedPerson People[2] = { { 41 + M / 2, .04, 5., 1. }, { 61 + M / 2, .04, 5., 1., 1 } };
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

#endif
