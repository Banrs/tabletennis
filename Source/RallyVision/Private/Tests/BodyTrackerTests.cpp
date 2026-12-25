#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BodyTracker.h"
#include "ScriptedBody.h"

using namespace Rally;

namespace
{
	constexpr auto TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;
	constexpr double Pi = UE_DOUBLE_PI;

	/** Runs a camera at its own rate, with its delay, and reads the tracker on the clock of the match. */
	struct FStudio
	{
		FScriptedView View;
		FBodyTracker Tracker;
		double Rate = 30., Delay = .085;
		double Now = 0., Next = 0.;
		TArray<FScriptedBody> People;
		/** Changes the people for this time. */
		TFunction<void(double, TArray<FScriptedBody>&)> Move;
		/** Pictures that never arrive. */
		TFunction<bool(double)> Lose;
		FBodyReading Read[2];
		TArray<FSeenFrame> Coming;

		FStudio(int32 Seed, int32 Players, TArray<FScriptedBody> Who) : View(Seed), People(MoveTemp(Who)) { Tracker.Begin(Players); }

		void Tick()
		{
			Now += 1. / 240.;
			if (Move) Move(Now, People);
			if (Now >= Next)
			{
				Next += 1. / Rate;
				if (!Lose || !Lose(Now)) Coming.Add(View.Take(Now, People, Delay));
			}
			while (Coming.Num() && Coming[0].Ready <= Now)
			{
				Tracker.See(Coming[0]);
				Coming.RemoveAt(0);
			}
			for (int32 P = 0; P < Tracker.NumPlayers(); ++P) Read[P] = Tracker.Read(P, Now);
		}

		void Run(double Seconds) { for (const double End = Now + Seconds; Now < End;) Tick(); }

		/** Stands still, steps right, stops at the middle on the way back, and steps left. */
		bool Check(FAutomationTestBase& Test)
		{
			Tracker.BeginSetup(true);
			TArray<double> Home;
			for (const FScriptedBody& P : People) Home.Add(P.Side);
			Run(2.);
			for (double Way : { 1., 0., -1., 0. })
			{
				for (double End = Now + .6; Now < End; Tick())
					for (int32 P = 0; P < People.Num(); ++P) People[P].Side = FMath::FInterpConstantTo(People[P].Side, Home[P] + .42 * Way, 1. / 240., 1.6);
				Run(.6);
				// A little past the start is still only the way back.
				if (Way == 0. && Tracker.Setup() == EBodySetup::Left)
				{
					for (FScriptedBody& P : People) P.Side -= .15;
					Run(1.);
					Test.TestFalse(TEXT("Coming back to the middle is not the step to the left"), Tracker.IsReady());
				}
			}
			Run(1.);
			return Test.TestTrue(FString::Printf(TEXT("The check ends, at %d, %.2f"), int32(Tracker.Setup()), Tracker.Progress()), Tracker.IsReady());
		}
	};

	/** A smooth step from 0 to 1 that takes this long. */
	double Went(double Time, double Start, double Long)
	{
		const double T = FMath::Clamp((Time - Start) / Long, 0., 1.);
		return T * T * T * (10. - 15. * T + 6. * T * T);
	}

	struct FErrors
	{
		TArray<double> All;
		void Add(double E) { All.Add(FMath::Abs(E)); }
		double At(double Share) { All.Sort(); return All.IsEmpty() ? 0. : All[FMath::Min(All.Num() - 1, int32(Share * All.Num()))]; }
		double Mean() const { double S = 0.; for (double E : All) S += E; return All.IsEmpty() ? 0. : S / All.Num(); }
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBodyAccuracyTest, "Rally.Camera.Accuracy", TestFlags)
bool FBodyAccuracyTest::RunTest(const FString&)
{
	// Steps, sways and swings at living room distances, compared with where the made-up person really was.
	for (const double Away : { 1.8, 2.3, 3.2 })
	for (const bool bMirrored : { false, true })
	{
		FErrors Side, Back, Resting;
		for (int32 Seed = 1; Seed <= 4; ++Seed)
		{
			FScriptedBody Person;
			Person.Away = Away;
			Person.Height = 1.58 + .08 * Seed;
			FStudio S(Seed, 1, { Person });
			S.View.Camera.bMirrored = bMirrored;
			if (!S.Check(*this)) return false;
			TestEqual(TEXT("The step to the right finds a mirror image"), S.Tracker.bMirrored, bMirrored);
			const double Start = S.Now;
			FRandomStream Random(Seed);
			double From = 0., To = 0., FromBack = 0., ToBack = 0., Left = Start;
			S.Move = [&](double Now, TArray<FScriptedBody>& People)
			{
				if (Now > Left + 1.1)
				{
					Left = Now;
					From = To;
					FromBack = ToBack;
					To = Random.FRandRange(-.5, .5);
					ToBack = Random.FRandRange(-.4, .5);
				}
				People[0].Side = FMath::Lerp(From, To, Went(Now, Left, .45));
				People[0].Away = Away + FMath::Lerp(FromBack, ToBack, Went(Now, Left, .5));
				People[0].Arm = .6 + .9 * FMath::Sin(5. * Now);
				People[0].Turn = .35 * FMath::Sin(5. * Now);
			};
			while (S.Now < Start + 40.)
			{
				S.Tick();
				Side.Add(S.Read[0].Metres.X - S.People[0].Side);
				Back.Add(S.Read[0].Metres.Y - (S.People[0].Away - Away));
				if (S.Now > Left + .75) Resting.Add(S.Read[0].Metres.X - S.People[0].Side);
			}
		}
		AddInfo(FString::Printf(TEXT("%.1f m away%s. Side: mean %.1f cm, 95%% under %.1f cm, standing %.1f cm. Front to back: mean %.1f cm, 95%% under %.1f cm"),
			Away, bMirrored ? TEXT(", mirrored") : TEXT(""), 100. * Side.Mean(), 100. * Side.At(.95), 100. * Resting.Mean(), 100. * Back.Mean(), 100. * Back.At(.95)));
		TestTrue(TEXT("Side to side is good to a few centimetres"), Side.Mean() < .045 && Resting.Mean() < .035);
		TestTrue(TEXT("Front to back is good enough to tell a step"), Back.Mean() < .12);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBodyOnTheSpotTest, "Rally.Camera.OnTheSpot", TestFlags)
bool FBodyOnTheSpotTest::RunTest(const FString&)
{
	// Nothing here is a step. The hips sway a little with a real swing.
	struct FCase { const TCHAR* Name; TFunction<void(double, FScriptedBody&)> Do; double Back; };
	const FCase Cases[] = {
		{ TEXT("Standing still"), [](double, FScriptedBody&) {}, .05 },
		{ TEXT("Arm swings"), [](double T, FScriptedBody& P) { P.Arm = .6 + 1.4 * FMath::Sin(9. * T); }, .05 },
		{ TEXT("Turning on the spot"), [](double T, FScriptedBody& P) { P.Turn = 1.1 * FMath::Sin(4. * T); }, .25 },
		{ TEXT("Bending down"), [](double T, FScriptedBody& P) { P.Bend = .25 + .35 * (1. - FMath::Cos(3. * T)); P.Low = .08 + .05 * (1. - FMath::Cos(3. * T)); }, .25 },
		{ TEXT("Leaning sideways"), [](double T, FScriptedBody& P) { P.Tip = .30 * FMath::Sin(4. * T); }, .25 },
		{ TEXT("Full forehands"), [](double T, FScriptedBody& P)
			{
				const double Swing = FMath::Sin(2. * Pi * T / 1.2);
				P.Turn = -.8 * Swing; P.Arm = .6 - 1.2 * Swing; P.Bend = .3 + .15 * FMath::Abs(Swing);
				P.Side = .055 * Swing; P.Low = .08 + .06 * FMath::Abs(Swing);
			}, .30 },
	};
	for (const FCase& C : Cases)
	{
		FStudio S(11, 1, { FScriptedBody() });
		if (!S.Check(*this)) return false;
		const double Start = S.Now;
		S.Move = [&](double Now, TArray<FScriptedBody>& People) { C.Do(Now - Start, People[0]); };
		double Side = 0., Back = 0., Travel = 0., Was = S.Read[0].Side, Seen = 0.;
		while (S.Now < Start + 20.)
		{
			S.Tick();
			// The phone knows when it is being swung.
			S.Tracker.SetSwing(0, C.Back > .28 ? 1. : 0.);
			Side = FMath::Max(Side, FMath::Abs(S.Read[0].Side));
			Back = FMath::Max(Back, FMath::Abs(S.Read[0].Back));
			Seen = FMath::Max(Seen, FMath::Abs(S.Read[0].Metres.Y));
			Travel += FMath::Abs(S.Read[0].Side - Was);
			Was = S.Read[0].Side;
		}
		AddInfo(FString::Printf(TEXT("%s: at most %.0f%% of a step sideways, %.0f%% front to back (%.0f cm)"), C.Name, 100. * Side, 100. * Back, 100. * Seen));
		TestTrue(FString::Printf(TEXT("%s is not a side step"), C.Name), Side < .14);
		TestTrue(FString::Printf(TEXT("%s is not a step back"), C.Name), Back < C.Back);
		if (C.Name == Cases[0].Name) TestTrue(TEXT("Noise never moves the feet of a player who stands still"), Travel < .02);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBodySetupTest, "Rally.Camera.Setup", TestFlags)
bool FBodySetupTest::RunTest(const FString&)
{
	const auto Walk = [](FStudio& S, double To)
	{
		while (FMath::Abs(S.People[0].Side - To) > 1.e-4)
		{
			S.People[0].Side = FMath::FInterpConstantTo(S.People[0].Side, To, 1. / 240., 1.2);
			S.Tick();
		}
	};
	for (const bool bMirrored : { false, true })
	{
		// Waiting at the edge or right at the Mac must not become the middle. There is no room for both steps there.
		FScriptedBody Person;
		Person.Side = 1.45;
		FStudio S(71, 1, { Person });
		S.View.Camera.bMirrored = bMirrored;
		S.Tracker.BeginSetup(true);
		S.Run(3.);
		TestTrue(TEXT("The edge is not the middle"), S.Tracker.Setup() == EBodySetup::Stand && S.Tracker.Progress() < .1);
		S.People[0].Side = .1;
		S.People[0].Away = 1.05;
		S.Run(3.);
		TestTrue(TEXT("Nor is a place too close"), S.Tracker.Setup() == EBodySetup::Stand && S.Tracker.Progress() < .1);
		S.People[0].Away = 2.3;
		S.Run(1.8);
		TestTrue(TEXT("A good place is, after a moment"), S.Tracker.Setup() == EBodySetup::Right);

		Walk(S, .1 + .12);
		S.Run(1.);
		TestTrue(TEXT("A shuffle is not a step"), S.Tracker.Setup() == EBodySetup::Right);
		TestTrue(TEXT("The dot goes right, also in a mirror"), S.Tracker.Offset(0) > .06 && S.Tracker.Offset(0) < S.Tracker.Goal(0));
		Walk(S, .1 + .45);
		S.Run(.8);
		TestTrue(TEXT("The step to the right counts"), S.Tracker.Setup() == EBodySetup::Left && S.Tracker.Offset(0) > .38);
		Walk(S, .1);
		S.Run(1.5);
		TestTrue(TEXT("Back in the middle is not left"), S.Tracker.Setup() == EBodySetup::Left && FMath::Abs(S.Tracker.Offset(0)) < .06);
		Walk(S, .1 + .45);
		S.Run(1.);
		TestTrue(TEXT("Nor is right again"), S.Tracker.Setup() == EBodySetup::Left);
		Walk(S, .1 - .40);
		S.Run(.8);
		TestTrue(TEXT("The step to the left ends it"), S.Tracker.IsReady());
		TestTrue(TEXT("A step is as long as the two on average"), FMath::Abs(S.Tracker.Step[0] - .425) < .05);
		S.Run(1.);
		TestTrue(TEXT("Left is a full step left"), S.Read[0].Side < -.85);
		Walk(S, .1);
		S.Run(1.);
		TestTrue(TEXT("The middle is where they first stood"), FMath::Abs(S.Read[0].Side) < .05);
		Walk(S, .1 + .45);
		S.Run(1.);
		TestTrue(TEXT("Right is a full step right"), S.Read[0].Side > .85);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBodyLossTest, "Rally.Camera.Loss", TestFlags)
bool FBodyLossTest::RunTest(const FString&)
{
	for (const double Gap : { .07, .2, .6, 2.5 })
	{
		FStudio S(21, 1, { FScriptedBody() });
		if (!S.Check(*this)) return false;
		const double Start = S.Now + .5;
		S.Lose = [&](double Now) { return Now > Start && Now < Start + Gap; };
		S.Move = [&](double Now, TArray<FScriptedBody>& People) { People[0].Side = .40 * Went(Now, Start, .5); };
		FBodyReading Was = S.Read[0];
		double Jump = 0., Drop = 0., Lowest = 1.;
		while (S.Now < Start + Gap + 2.)
		{
			S.Tick();
			// What the court feels is the reading times its weight.
			Jump = FMath::Max(Jump, FMath::Abs(S.Read[0].Side * S.Read[0].Weight - Was.Side * Was.Weight));
			Drop = FMath::Max(Drop, FMath::Abs(S.Read[0].Weight - Was.Weight));
			Lowest = FMath::Min(Lowest, S.Read[0].Weight);
			Was = S.Read[0];
		}
		AddInfo(FString::Printf(TEXT("%.2f s without a picture: weight falls to %.2f, largest change in a tick %.4f, back at %.2f with %.2f"),
			Gap, Lowest, Jump, S.Read[0].Side, S.Read[0].Weight));
		TestTrue(TEXT("Nothing jumps"), Jump < .042 && Drop < .013);
		TestTrue(TEXT("A short gap is not noticed"), Gap > .1 || Lowest > .95);
		TestTrue(TEXT("The feet go back to the game when the player is gone"), Gap < 1. || Lowest == 0.);
		TestTrue(TEXT("And the player gets them back"), S.Read[0].Weight > .95 && FMath::Abs(S.Read[0].Metres.X - .40) < .06);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBodySeatsTest, "Rally.Camera.TwoPlayers", TestFlags)
bool FBodySeatsTest::RunTest(const FString&)
{
	for (const bool bMirrored : { false, true })
	for (const bool bSameShirt : { false, true })
	{
		FScriptedBody One, Two;
		One.Side = -.55;
		Two.Side = .55;
		Two.Away = 2.6;
		One.Away = 2.6;
		Two.Height = 1.80;
		One.Shirt = FVector(.7, .42, .60);
		Two.Shirt = bSameShirt ? One.Shirt : FVector(.3, .58, .45);
		// The camera does not list people in any order.
		FStudio S(31, 2, { Two, One });
		S.View.Camera.bMirrored = bMirrored;
		if (!S.Check(*this)) return false;
		TestEqual(TEXT("Mirrored"), S.Tracker.bMirrored, bMirrored);
		const auto Where = [&](int32 P) { return FString::Printf(TEXT("%.2f at %.2f"), S.Read[P].Metres.X, S.Read[P].Weight); };
		// Each steps to their own right in turn.
		double Start = S.Now;
		S.Move = [&](double Now, TArray<FScriptedBody>& People) { People[1].Side = -.55 + .35 * Went(Now, Start, .4); };
		S.Run(1.2);
		TestTrue(FString::Printf(TEXT("Player one is on the left and steps right: %s, %s"), *Where(0), *Where(1)),
			FMath::Abs(S.Read[0].Metres.X - .35) < .06 && FMath::Abs(S.Read[1].Metres.X) < .06);
		Start = S.Now;
		S.Move = [&](double Now, TArray<FScriptedBody>& People)
		{
			People[1].Side = -.20 - .35 * Went(Now, Start, .4);
			People[0].Side = .55 + .35 * Went(Now, Start, .4);
		};
		S.Run(1.2);
		TestTrue(FString::Printf(TEXT("Then player two: %s, %s"), *Where(0), *Where(1)),
			FMath::Abs(S.Read[0].Metres.X) < .06 && FMath::Abs(S.Read[1].Metres.X - .35) < .07);
		S.Move = nullptr;
		S.People[0].Side = .55;
		S.Run(1.5);
		if (bSameShirt) continue;

		// Player one walks behind player two and out on the other side, hidden on the way.
		Start = S.Now;
		FScriptedBody Hidden;
		TArray<FScriptedBody> Both = S.People;
		S.People = { Both[0], Both[1] };
		S.Move = [&](double Now, TArray<FScriptedBody>& People)
		{
			FScriptedBody Walker = Both[1];
			Walker.Side = -.55 + 1.9 * Went(Now, Start, 1.8);
			Walker.Away = 2.6 + .5 * Went(Now, Start, .5);
			People.Reset();
			People.Add(Both[0]);
			if (FMath::Abs(Walker.Side - .55) > .22) People.Add(Walker);
		};
		S.Run(3.);
		TestTrue(FString::Printf(TEXT("Crossing keeps who is who: %s, %s"), *Where(0), *Where(1)),
			S.Read[0].Weight > .9 && S.Read[0].Metres.X > 1.6 && FMath::Abs(S.Read[1].Metres.X) < .08);
	}

	// Somebody walks past behind a player on their own.
	FScriptedBody Player, Passer;
	Passer.Away = 3.4;
	Passer.Shirt = FVector(.2, .6, .4);
	FStudio S(41, 1, { Player });
	if (!S.Check(*this)) return false;
	const double Start = S.Now;
	double Worst = 0.;
	S.Move = [&](double Now, TArray<FScriptedBody>& People)
	{
		People = { Player };
		Passer.Side = -2. + 1.3 * (Now - Start);
		// The player hides them for a moment, and once the pose of the player is lost instead.
		if (FMath::Abs(Passer.Side) > .25) People.Insert(Passer, 0);
	};
	S.Lose = [&](double Now) { return Now > Start + 1.3 && Now < Start + 1.5; };
	while (S.Now < Start + 3.5)
	{
		S.Tick();
		Worst = FMath::Max(Worst, FMath::Abs(S.Read[0].Metres.X));
	}
	AddInfo(FString::Printf(TEXT("A passer-by moves the player by %.1f cm at most"), 100. * Worst));
	TestTrue(TEXT("A passer-by is ignored"), Worst < .06);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBodyDelayTest, "Rally.Camera.Delay", TestFlags)
bool FBodyDelayTest::RunTest(const FString&)
{
	// How far behind a brisk half metre step the reading runs, and how far it overshoots.
	for (const double Rate : { 30., 60. })
	{
		FStudio S(51, 1, { FScriptedBody() });
		S.Rate = Rate;
		if (!S.Check(*this)) return false;
		S.Run(.5);
		const double Start = S.Now;
		S.Move = [&](double Now, TArray<FScriptedBody>& People) { People[0].Side = .5 * Went(Now, Start, .42); };
		double Real = 0., Seen = 0., Most = 0.;
		while (S.Now < Start + 2.)
		{
			S.Tick();
			if (!Real && S.People[0].Side >= .25) Real = S.Now;
			if (!Seen && S.Read[0].Metres.X >= .25) Seen = S.Now;
			Most = FMath::Max(Most, S.Read[0].Metres.X);
		}
		AddInfo(FString::Printf(TEXT("%.0f pictures a second, %.0f ms old when read: halfway %.0f ms after the player, %.1f cm past the end"),
			Rate, 1000. * S.Delay, 1000. * (Seen - Real), 100. * (Most - .5)));
		TestTrue(TEXT("Looking ahead makes up part of the delay"), Seen - Real < S.Delay - .010);
		TestTrue(TEXT("Without running past the end"), Most < .57);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBodyCostTest, "Rally.Camera.Cost", TestFlags)
bool FBodyCostTest::RunTest(const FString&)
{
	// What the tracker takes from a frame of the game with two people in view. Finding the poses is not part of it.
	FScriptedView View(9);
	FScriptedBody People[2];
	People[0].Side = -.6;
	People[1].Side = .6;
	TArray<FSeenFrame> Frames;
	for (int32 I = 0; I < 900; ++I) Frames.Add(View.Take(1. + I / 30., People));
	FBodyTracker Tracker;
	Tracker.Begin(2);
	double Sum = 0.;
	const double Start = FPlatformTime::Seconds();
	for (const FSeenFrame& Frame : Frames)
	{
		Tracker.See(Frame);
		for (int32 Step = 0; Step < 8; ++Step) for (int32 P = 0; P < 2; ++P) Sum += Tracker.Read(P, Frame.Taken + .08 + Step / 240.).Weight;
	}
	const double Each = (FPlatformTime::Seconds() - Start) / (2. * Frames.Num());
	AddInfo(FString::Printf(TEXT("%.1f microseconds in a frame at 60 a second. %d pictures and %d readings in %.2f ms, mean weight %.2f"),
		1.e6 * Each, Frames.Num(), 16 * Frames.Num(), 2.e3 * Each * Frames.Num(), Sum / (16. * Frames.Num())));
	TestTrue(TEXT("It was reading"), Sum > 1000.);
	TestTrue(TEXT("Next to nothing"), Each < .0002);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBodySightTest, "Rally.Camera.Sight", TestFlags)
bool FBodySightTest::RunTest(const FString&)
{
	const auto Look = [](TArray<FScriptedBody> People, int32 Players, double Light = .5)
	{
		FStudio S(61, Players, MoveTemp(People));
		S.View.Camera.Light = Light;
		S.Run(1.);
		return S.Tracker.Sight(S.Now);
	};
	FScriptedBody Person, Near, Far, Aside;
	Near.Away = 1.05;
	Far.Away = 7.;
	Aside.Side = 1.45;
	TestTrue(TEXT("Good"), Look({ Person }, 1) == EBodySight::Good);
	TestTrue(TEXT("Nobody"), Look({}, 1) == EBodySight::Nobody);
	TestTrue(TEXT("One of two"), Look({ Person }, 2) == EBodySight::Missing);
	TestTrue(TEXT("Dark"), Look({}, 1, .05) == EBodySight::Dark);
	TestTrue(TEXT("Too close"), Look({ Near }, 1) == EBodySight::Close);
	TestTrue(TEXT("Too far"), Look({ Far }, 1) == EBodySight::Far);
	TestTrue(TEXT("At the edge"), Look({ Aside }, 1) == EBodySight::Edge);
	FBodyTracker Idle;
	Idle.Begin(1);
	TestTrue(TEXT("No pictures"), Idle.Sight(5.) == EBodySight::Waiting);

	// Somebody who starts to play from the end of their step to the left still has both sides.
	{
		FStudio Side(63, 1, { Person });
		if (!Side.Check(*this)) return false;
		Side.People[0].Side = -.42;
		Side.Run(1.);
		Side.Tracker.Recentre(0);
		for (int32 I = 0; I < 240 * 14; ++I) { Side.Tick(); Side.Tracker.Rest(0, 1. / 240.); }
		TestTrue(TEXT("The left stays the left"), Side.Read[0].Side < -.4);
		Side.People[0].Side = .42;
		Side.Run(1.);
		TestTrue(TEXT("And the right is still there"), Side.Read[0].Side > .9);
	}

	// Without the steps, a player who drifts over a few points is met where they stand.
	FStudio S(62, 1, { Person });
	S.Run(2.);
	if (!TestTrue(TEXT("Standing still is enough"), S.Tracker.IsReady())) return false;
	S.People[0].Side = .2;
	S.Run(1.);
	TestTrue(TEXT("Off to the side"), S.Read[0].Side > .3);
	for (int32 I = 0; I < 240 * 14; ++I) { S.Tick(); S.Tracker.Rest(0, 1. / 240.); }
	TestTrue(TEXT("Settled there"), FMath::Abs(S.Read[0].Side) < .05);
	S.People[0].Side = -.2;
	S.Run(1.);
	S.Tracker.Recentre(0);
	S.Run(.5);
	TestTrue(TEXT("Setting the grip starts from here"), FMath::Abs(S.Read[0].Side) < .05);
	return true;
}

#endif
