#include "Misc/AutomationTest.h"
#include "PhoneStroke.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace Rally
{
	namespace
	{
		constexpr EAutomationTestFlags ReturnFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
			EAutomationTestFlags::EngineFilter;

		FSwing MakeSwing(const FVector& Velocity, double Tilt, bool bForehand = true)
		{
			FSwing Swing;
			Swing.Id = 1;
			Swing.bForehand = bForehand;
			Swing.Velocity = Velocity;
			Swing.Face = (bForehand ? 1. : -1.) * FVector(FMath::Cos(Tilt), 0., FMath::Sin(Tilt));
			return Swing;
		}

		/** One return from the racket plan to the ball that leaves, before and after the help. */
		struct FShot
		{
			FStrokePath Path;
			FBallState Raw, Out;
			FShotProbe Probe;
			bool bTouched = false;
			bool In() const
			{
				return bTouched && Probe.NetClearance > 0. && Probe.Depth > 0. && Probe.Depth < Court::HalfLength &&
					FMath::Abs(Probe.Across) < Court::HalfWidth;
			}
			double Speed() const { return Out.Velocity.Size(); }
			/** Rev/s, positive for topspin. */
			double Top() const { return TopSpin(Out.Velocity, Out.Spin) / UE_DOUBLE_TWO_PI; }
		};

		FShot Play(const FBallState& Feed, const FSwing& Swing, double Dir = 1., double Timing = 0.)
		{
			FShot Shot;
			Shot.Path = Phone::Plan(Feed, Swing, Dir, Timing);
			Shot.Raw = Feed;
			Shot.bTouched = StrikeWithRubber(Shot.Raw, Shot.Path.Contact.Face(Swing.bForehand), Shot.Path.Velocity);
			Shot.Out = AssistShot(Shot.Raw, Dir);
			Shot.Probe = ProbeShot(Shot.Out, Dir);
			return Shot;
		}

		FBallState Feed(double Height, double Dir = 1., double Depth = 1.55, double Pace = 5.5, double Top = 120., double Across = 0.)
		{
			return { FVector(-Depth * Dir, Across * Dir, Height), FVector(-Pace * Dir, 0., -.2), FVector(0., -Top * Dir, 0.) };
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReturnPowerTest, "Rally.Return.HarderIsFaster", ReturnFlags)
	bool FReturnPowerTest::RunTest(const FString&)
	{
		for (double Height : { .22, .35, .55 })
		{
			double Last = 0.;
			FString Line;
			for (double Hand = 1.5; Hand <= 12.; Hand += .5)
			{
				const FShot Shot = Play(Feed(Height), MakeSwing(FVector(1., 0., Height > .5 ? -.05 : .25).GetSafeNormal() * Hand, -.15));
				// A low ball cannot be hit flat at any speed. Past that the extra goes into spin.
				const double Allowed = Hand > 9. && Height < .5 ? .85 : .96;
				TestTrue(FString::Printf(TEXT("A %.1f m/s swing at a ball %.2f m up is no slower than a softer one: %.1f after %.1f m/s"),
					Hand, Height, Shot.Speed(), Last), Shot.Speed() > Allowed * Last);
				TestTrue(FString::Printf(TEXT("A tidy %.1f m/s swing at %.2f m lands"), Hand, Height), Shot.In());
				Last = FMath::Max(Last, Shot.Speed());
				if (FMath::Frac(Hand) == 0.) Line += FString::Printf(TEXT(" %.0f:%.0f"), Hand, 3.6 * Shot.Speed());
			}
			AddInfo(FString::Printf(TEXT("Ball %.2f m up, hand m/s to km/h:%s"), Height, *Line));
			if (Height > .5) TestTrue(TEXT("A full smash leaves at more than 100 km/h"), 3.6 * Last > 100.);
		}
		TestTrue(TEXT("The hand curve never flattens on a real arm"), Phone::RacketSpeed(16.) > 1.25 * Phone::RacketSpeed(12.));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReturnSmoothTest, "Rally.Return.NoJumps", ReturnFlags)
	bool FReturnSmoothTest::RunTest(const FString&)
	{
		// From a cut to a lob, changing only the slope of the swing by under half a degree. The name
		// of the stroke changes on the way. The ball must not.
		constexpr double Step = .008;
		double Velocity = 0., Spin = 0., WorstSlope = 0.;
		int32 Names = 0;
		for (bool bForehand : { false, true })
		for (double Height : { .22, .32 })
		for (double Tilt : { -.34, .36 })
		for (double Forward : { 3., 6. })
		{
			FShot Last;
			for (double Slope = -.6; Slope <= 1.6; Slope += Step)
			{
				const FShot Shot = Play(Feed(Height), MakeSwing(FVector(Forward, 0., Forward * Slope), Tilt, bForehand));
				if (!Shot.bTouched)
				{
					AddError(FString::Printf(TEXT("A swing at slope %.3f missed the ball it was aimed at"), Slope));
					return false;
				}
				if (Last.bTouched)
				{
					Names += Shot.Path.Kind != Last.Path.Kind;
					const double Change = (Shot.Raw.Velocity - Last.Raw.Velocity).Size();
					if (Change > Velocity) { Velocity = Change; WorstSlope = Slope; }
					Spin = FMath::Max(Spin, (Shot.Raw.Spin - Last.Raw.Spin).Size() / UE_DOUBLE_TWO_PI);
				}
				Last = Shot;
			}
		}
		AddInfo(FString::Printf(TEXT("%d changes of name, largest step %.2f m/s at slope %.2f, %.1f rev/s"), Names, Velocity, WorstSlope, Spin));
		TestTrue(TEXT("The sweep crosses several strokes"), Names > 16);
		TestTrue(TEXT("Neighbouring swings leave at neighbouring speeds"), Velocity < 1.4);
		TestTrue(TEXT("Neighbouring swings leave with neighbouring spin"), Spin < 8.);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReturnOddTest, "Rally.Return.AwkwardStrokesLand", ReturnFlags)
	/** Slices that mostly go across, soft touches on a short ball, and hard swings at a low one: none of them is a tidy drive, all of them are played. */
	bool FReturnOddTest::RunTest(const FString&)
	{
		struct FCase { const TCHAR* Name; double Forward[2], Side[2], Up[2], Tilt[2], Hand[2]; double Height, Depth, Pace, Top, Least; };
		// Shares of the hand's speed: forward, toward the outside of the wing, and up. Then the opening of the face, and the speed.
		const FCase Cases[] = {
			{ TEXT("slice across a plain ball"), { .10, .45 }, { .2, .8 }, { -1., -.4 }, { .2, .9 }, { 2., 9. }, .20, 1.70, 5., 60., .97 },
			{ TEXT("slice across a low cut ball"), { .10, .45 }, { .2, .8 }, { -1., -.4 }, { .2, .9 }, { 2., 9. }, .06, 1.72, 4.6, -190., .92 },
			{ TEXT("slice at a short cut ball"), { .15, .60 }, { .1, .7 }, { -1., -.3 }, { .3, .9 }, { 2.5, 6. }, .12, 1.10, 3., -190., .90 },
			{ TEXT("gentle push at a short cut ball"), { .7, 1. }, { -.1, .4 }, { -.4, 0. }, { .3, .8 }, { 1., 2.8 }, .12, 1.10, 3., -190., .85 },
			{ TEXT("soft flick at a short cut ball"), { .7, 1. }, { -.2, .3 }, { .1, .6 }, { 0., .5 }, { .8, 4.5 }, .12, 1.10, 3., -190., .95 },
			{ TEXT("hard loop at a low cut ball"), { .5, .9 }, { -.1, .4 }, { .5, 1. }, { -.6, -.1 }, { 4., 9. }, .04, 1.75, 4.8, -190., .95 },
		};
		FRandomStream Random(4);
		const auto Any = [&Random](const double (&Range)[2]) { return FMath::Lerp(Range[0], Range[1], Random.FRand()); };
		for (const FCase& C : Cases)
		for (bool bForehand : { true, false })
		{
			int32 In = 0, Total = 0;
			double Across = 0.;
			for (int32 I = 0; I < 160; ++I)
			{
				const double Dir = I % 2 ? 1. : -1., Side = bForehand ? 1. : -1.;
				const FVector Way = FVector(Any(C.Forward), Side * Any(C.Side), Any(C.Up)).GetSafeNormal();
				FSwing Swing = MakeSwing(Way * Any(C.Hand), Any(C.Tilt), bForehand);
				// As a phone reads it: the grip faces a little across the body on either wing.
				Swing.Line = Way;
				Swing.LineFace = Swing.Face = FRotator(0., -20. * Side, 0.).RotateVector(Swing.Face);
				const FShot Shot = Play(Feed(C.Height, Dir, C.Depth, C.Pace, C.Top, Random.FRandRange(-.5, .5)), Swing, Dir);
				++Total;
				In += Shot.In();
				Across += Dir * Side * Shot.Probe.Across / 160.;
			}
			AddInfo(FString::Printf(TEXT("%s %s: %d of %d land, %.2f m to the outside on average"), bForehand ? TEXT("FH") : TEXT("BH"), C.Name, In, Total, Across));
			TestTrue(FString::Printf(TEXT("A %s goes over"), C.Name), In >= C.Least * Total);
			TestTrue(FString::Printf(TEXT("A %s goes to the side it was swung at, well inside the line"), C.Name), Across > 0. && Across < .6);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReturnAimTest, "Rally.Return.AimFollowsTheSwing", ReturnFlags)
	bool FReturnAimTest::RunTest(const FString&)
	{
		for (double Dir : { 1., -1. })
		for (bool bForehand : { true, false })
		for (double Width : { -.58, 0., .58 })
		{
			double Last = -2.;
			for (double Across : { -2., 0., 2. })
			{
				const FShot Shot = Play(Feed(.32, Dir, 1.5, 5., 0., Width), MakeSwing(FVector(3.8, Across, 1.2), -.15, bForehand), Dir);
				const double Y = Dir * Shot.Probe.Across;
				TestTrue(FString::Printf(TEXT("Swinging right sends it right: %.2f after %.2f"), Y, Last), Y > Last + .12);
				TestTrue(TEXT("And it stays inside the sidelines"), Shot.In());
				if (Across == 0. && Width == 0.) TestTrue(TEXT("A straight swing at a central ball goes down the middle"), FMath::Abs(Y) < .15);
				Last = Y;
			}
		}
		for (double Across : { -.6, -.2, 0., .5 })
		for (double From : { -.5, 0., .5 })
		{
			const double Yaw = Phone::YawFor(Across, From);
			FSwing Swing = MakeSwing(FVector(4. * FMath::Cos(Yaw), 4. * FMath::Sin(Yaw), .8), 0.);
			Swing.Face = FVector(FMath::Cos(Yaw), FMath::Sin(Yaw), 0.);
			TestTrue(TEXT("The computer can aim where it means to"), FMath::Abs(Phone::AimAcross(Swing, From, 0.) - Across) < .06);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReturnFaceTest, "Rally.Return.OwnFaceMatters", ReturnFlags)
	bool FReturnFaceTest::RunTest(const FString&)
	{
		const auto Climb = [](const FShot& Shot) { return FMath::Atan2(Shot.Raw.Velocity.Z, Shot.Raw.Velocity.Size2D()); };
		double Easy = 0., Hard = 0.;
		for (bool bForehand : { true, false })
		for (double Pace : { 5., 15. })
		{
			double Last = -1.;
			for (double Tilt : { -.8, -.4, 0., .4, .8 })
			{
				const FShot Shot = Play(Feed(.25, 1., 1.55, Pace), MakeSwing(FVector(5., 0., 1.4), Tilt, bForehand));
				TestTrue(TEXT("Opening the racket lifts the ball"), Climb(Shot) > Last);
				if (Tilt == -.8) (Pace < 10. ? Easy : Hard) = -Climb(Shot);
				if (Tilt == .8) (Pace < 10. ? Easy : Hard) += Climb(Shot);
				if (Pace < 10.) TestTrue(TEXT("An easy ball forgives any face"), Shot.In());
				Last = Climb(Shot);
			}
		}
		AddInfo(FString::Printf(TEXT("From closed to open: %.1f degrees on an easy ball, %.1f on a hard one"),
			FMath::RadiansToDegrees(Easy), FMath::RadiansToDegrees(Hard)));
		TestTrue(TEXT("A fast ball asks more of the racket angle than an easy one"), Hard > 1.5 * Easy);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReturnShapeTest, "Rally.Return.EveryStrokePlays", ReturnFlags)
	bool FReturnShapeTest::RunTest(const FString&)
	{
		struct FCase { EStroke Kind; const TCHAR* Name; FVector Action; double Tilt; double Depth, Height; };
		const FCase Cases[] = {
			{ EStroke::Drive, TEXT("drive"), { 4.5, 0., 1. }, -.12, 1.55, .19 },
			{ EStroke::Loop, TEXT("loop"), { 4.4, 0., 3.5 }, -.42, 1.55, .19 },
			{ EStroke::Block, TEXT("block"), { 1.4, 0., .1 }, -.05, 1.55, .19 },
			{ EStroke::Push, TEXT("push"), { 2.3, 0., -.9 }, .38, 1.18, .15 },
			{ EStroke::Chop, TEXT("chop"), { 3.8, 0., -3. }, .62, 1.88, .19 },
			{ EStroke::Flick, TEXT("flick"), { 3.6, 0., 1.6 }, 0., 1.18, .15 },
			{ EStroke::Lob, TEXT("lob"), { 1.6, 0., 2.2 }, .85, 1.88, .19 },
			{ EStroke::Smash, TEXT("smash"), { 8.6, 0., -.4 }, -.25, 1.55, .67 }
		};
		for (double Roll : { 60., 300., 455. })
		for (const FCase& C : Cases)
		for (double Dir : { 1., -1. })
		{
			const FBallState Ball = Feed(C.Height, Dir, C.Depth, 3.85 + Roll * .009, Roll);
			const FSwing Swing = MakeSwing(C.Action, C.Tilt, Dir > 0.);
			const FShot Shot = Play(Ball, Swing, Dir);
			if (Dir > 0.) AddInfo(FString::Printf(TEXT("%3.0f %-6s %5.1f km/h, %5.1f rev/s, clears %.2f, lands %.2f"),
				Roll, C.Name, 3.6 * Shot.Speed(), Shot.Top(), Shot.Probe.NetClearance, Shot.Probe.Depth));
			TestTrue(FString::Printf(TEXT("The motion reads as a %s"), C.Name), Shot.Path.Kind == C.Kind);
			TestTrue(TEXT("The rubber is on the ball"), FMath::Abs(BladeGap(Shot.Path.Sample(0.), Ball.Position)) < .0001);
			TestTrue(FString::Printf(TEXT("A tidy %s lands against %.0f rad/s"), C.Name, Roll), Shot.In());
			if (C.Kind == EStroke::Push || C.Kind == EStroke::Chop)
			{
				// Heavy topspin fights back. Cutting under it always takes spin off, and turns an ordinary ball to backspin.
				const FShot Held = Play(Ball, MakeSwing(FVector(1.4, 0., .1), -.05, Dir > 0.), Dir);
				TestTrue(TEXT("Cutting under it takes the topspin off"), Shot.Top() < Held.Top() - 4.);
				if (Roll < 100.) TestTrue(TEXT("Cutting under an ordinary ball gives backspin"), Shot.Top() < -5.);
			}
			if (C.Kind == EStroke::Loop) TestTrue(TEXT("Brushing up it gives heavy topspin"), Shot.Top() > 30.);
			if (C.Kind == EStroke::Lob) TestTrue(TEXT("A lob goes high"), Shot.Probe.NetClearance > .50);
			if (C.Kind == EStroke::Smash) TestTrue(TEXT("A smash is fast and flat"), 3.6 * Shot.Speed() > 65. && Shot.Out.Velocity.Z < .5);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReturnCutTest, "Rally.Return.CutsKeepTheirSpin", ReturnFlags)
	/** Help may move a cut, but only the rubber spins it. */
	bool FReturnCutTest::RunTest(const FString&)
	{
		FRandomStream Random(3);
		for (double Roll : { -80., 130., 320., 470. })
		{
			constexpr int32 Cuts = 400;
			int32 In = 0, Turned = 0;
			double Raw = 0., Out = 0.;
			for (int32 I = 0; I < Cuts; ++I)
			{
				const double Hand = Random.FRandRange(2.5, 8.), Down = Random.FRandRange(-1.1, -.55);
				const FBallState Ball = Feed(Random.FRandRange(.05, .3), 1., Random.FRandRange(1.5, 2.8), Random.FRandRange(5., 9.), Roll);
				const FShot Shot = Play(Ball, MakeSwing(Hand * DirectionAt(0., Down, 1.), Random.FRandRange(.2, .8)));
				const double Before = TopSpin(Shot.Raw.Velocity, Shot.Raw.Spin) / UE_DOUBLE_TWO_PI;
				Raw += Before / Cuts;
				Out += Shot.Top() / Cuts;
				Turned += Before < 0. && Shot.Top() > 0.;
				In += Shot.In();
			}
			AddInfo(FString::Printf(TEXT("Cutting %.0f rad/s: %.0f rev/s off the rubber, %.0f after help, %d of %d land"), Roll, Raw, Out, In, Cuts));
			TestEqual(TEXT("Help never turns backspin into topspin"), Turned, 0);
			TestTrue(TEXT("Help leaves the spin alone"), FMath::Abs(Raw - Out) < 1.);
			TestTrue(TEXT("Cuts still go over"), In >= .92 * Cuts);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReturnLiftTest, "Rally.Return.LiftMakesTheSpin", ReturnFlags)
	/** The same hand speed at the same ball. Swinging level has to give a flatter, less spun shot than swinging up. */
	bool FReturnLiftTest::RunTest(const FString&)
	{
		for (double Hand : { 6., 7., 8. })
		{
			const FShot Level = Play(Feed(.25), MakeSwing(FVector(Hand, 0., 0.), 0.));
			const FShot Rising = Play(Feed(.25), MakeSwing(Hand * DirectionAt(0., .6, 1.), -.2));
			AddInfo(FString::Printf(TEXT("Hand %.0f m/s: level %.0f km/h and %.0f rev/s, rising %.0f km/h and %.0f rev/s"), Hand,
				3.6 * Level.Speed(), Level.Top(), 3.6 * Rising.Speed(), Rising.Top()));
			TestTrue(TEXT("Both land"), Level.In() && Rising.In());
			TestTrue(TEXT("The level one is flatter and faster"), Level.Speed() > Rising.Speed() + 1. && Level.Top() < Rising.Top() - 12.);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReturnOrdinaryTest, "Rally.Return.OrdinarySwing", ReturnFlags)
	/** An ordinary phone swing has to do what an ordinary racket swing does. Amateurs looped at 9.8 m/s with 60 turns a second. */
	bool FReturnOrdinaryTest::RunTest(const FString&)
	{
		double Speed = 0., Spin = 0.;
		const double Rolls[] = { -120., 60., 200. };
		for (double Roll : Rolls)
		{
			const FShot Loop = Play(Feed(.24, 1., 1.6, 6.5, Roll), MakeSwing(4.5 * DirectionAt(0., .78, 1.), -.35));
			TestTrue(TEXT("It lands"), Loop.In());
			Speed += Loop.Speed() / 3.;
			Spin += Loop.Top() / 3.;
		}
		AddInfo(FString::Printf(TEXT("A 4.5 m/s phone loops at %.1f m/s with %.0f turns a second"), Speed, Spin));
		TestTrue(TEXT("As fast as an amateur's loop"), Speed > 9. && Speed < 11.);
		TestTrue(TEXT("With as much spin"), Spin > 50. && Spin < 70.);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReturnHardLowTest, "Rally.Return.HardOnALowBall", ReturnFlags)
	/** Below the tape there is little room, but swinging harder still must not send back a softer ball. */
	bool FReturnHardLowTest::RunTest(const FString&)
	{
		double Kept = 1.;
		for (double Rise : { 0., .2, .6 })
		for (double Tilt : { -.2, .1 })
		{
			double Fastest = 0.;
			for (double Hand = 7.; Hand < 12.1; Hand += .5)
			{
				const FShot Shot = Play(Feed(.12, 1., 1.55, 5.5, 120.), MakeSwing(Hand * DirectionAt(0., Rise, 1.), Tilt));
				TestTrue(TEXT("It lands"), Shot.In());
				Fastest = FMath::Max(Fastest, Shot.Speed());
				Kept = FMath::Min(Kept, Shot.Speed() / Fastest);
			}
		}
		AddInfo(FString::Printf(TEXT("A harder swing keeps at least %.0f%% of the speed"), 100. * Kept));
		TestTrue(TEXT("Harder is never much slower"), Kept > .9);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReturnOpenerTest, "Rally.Return.LoopingACut", ReturnFlags)
	bool FReturnOpenerTest::RunTest(const FString&)
	{
		double Least = 1000., Most = 0.;
		for (double Dir : { 1., -1. })
		for (bool bForehand : { true, false })
		for (double Roll : { 55., 180., 320., 455. })
		for (double Z : { -.015, .10, .18 })
		for (double Rise : { 1.5, 3.8 })
		{
			const FBallState Ball{ FVector(-1.71 * Dir, .23 * Dir, Z), FVector(-4.9 * Dir, -.35 * Dir, -1.17), FVector(0., Dir * Roll, -31.) };
			const FShot Shot = Play(Ball, MakeSwing(FVector(5.4, .2, Rise), -.35, bForehand), Dir);
			Least = FMath::Min(Least, Shot.Top());
			Most = FMath::Max(Most, Shot.Top());
			TestTrue(FString::Printf(TEXT("Looping %.0f rad/s of cut from %.2f m lands: net %.2f, depth %.2f"),
				Roll, Z, Shot.Probe.NetClearance, Shot.Probe.Depth), Shot.In());
			TestTrue(TEXT("And turns the spin round"), Shot.Top() > 8.);
		}
		AddInfo(FString::Printf(TEXT("%.0f to %.0f rev/s of topspin"), Least, Most));
		return true;
	}
}

#endif
