#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "World/Footwork.h"
#include "World/StrokeTiming.h"

using namespace Rally;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStrokeReleaseTest, "Rally.Body.StrokeRelease",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FStrokeReleaseTest::RunTest(const FString&)
{
	// Compare equally fast shots. A short contact must not borrow the
	// trajectory or finish of a full forehand.
	const auto Reach = [](EStroke Kind, double Speed, bool bForehand = true)
	{
		return FStrokeTiming::FollowDistance(Kind, bForehand, Speed, .18);
	};
	TestTrue(TEXT("A touch stays compact"), Reach(EStroke::Block, 500.) < Reach(EStroke::Push, 500.)
		&& Reach(EStroke::Flick, 500.) < Reach(EStroke::Drive, 500.));
	TestTrue(TEXT("Power lengthens a drive"), Reach(EStroke::Drive, 300.) < Reach(EStroke::Drive, 500.));
	TestTrue(TEXT("Backhand opens forward and forehand wraps farther"),
		Reach(EStroke::Loop, 600., false) < Reach(EStroke::Loop, 600.));
	TestTrue(TEXT("Keep room to lift slow balls"), Reach(EStroke::Lob, 200.) > Reach(EStroke::Drive, 200.));
	const FVector Contact(40., 61., 91.), Velocity(217., 48., 426.);
	const FVector Finish(49., -8., 143.), Exit(21., -38., -52.);
	const auto Blade = [&](double T) { return FStrokeTiming::Arc(Contact, Velocity, Finish, Exit, .21, T); };
	constexpr double Step = 1.e-5;
	TestTrue(TEXT("Keep the velocity of the brush"), ((Blade(Step) - Contact) / (.21 * Step)).Equals(Velocity, .05));
	TestTrue(TEXT("Carry the racket into recovery"), ((Finish - Blade(1. - Step)) / (.21 * Step)).Equals(Exit, .05));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStrokePreparationTest, "Rally.Body.ShotPreparation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FStrokePreparationTest::RunTest(const FString&)
{
	// Authored timing marks at 60 Hz. Compare at the same ball deadlines.
	const FStrokeTiming Block{ 10./60., 16./60., 21./60., .60, EStroke::Block };
	const FStrokeTiming Flick{ 13./60., 20./60., 27./60., .73, EStroke::Flick };
	const FStrokeTiming Drive{ 17./60., 25./60., 37./60., .97, EStroke::Drive };
	const FStrokeTiming Smash{ 19./60., 27./60., 39./60., 1.05, EStroke::Smash };
	const FStrokeTiming Loop{ 22./60., 31./60., 44./60., 1.12, EStroke::Loop };
	const FStrokeTiming Opening{ 24./60., 34./60., 48./60., 1.18, EStroke::Loop, true };
	TestTrue(TEXT("A compact counter waits while an opener loads"),
		Block.Windup() < Flick.Windup() && Flick.Windup() < Drive.Windup() &&
		Drive.Windup() < Smash.Windup() && Smash.Windup() < Opening.Windup() && Loop.Windup() < Opening.Windup());
	TestTrue(TEXT("Active body load well before the gold cue"),
		Opening.Cover(.50) > .55 && Opening.Prepare(.50) > .5 * Opening.Back && Block.Cover(.50) == 0.);
	TestTrue(TEXT("Time for a low swing to climb before contact"),
		Opening.Prepare(.22) > .95 * Opening.Back && Opening.ForwardTime() > 2. * Block.ForwardTime());
	for (const FStrokeTiming& Timing : { Block, Flick, Drive, Smash, Loop, Opening })
	{
		for (const double Fps : { 30., 60., 120. })
		{
			double Last = 0.;
			for (int32 Frame = int32(Fps); Frame >= 0; --Frame)
			{
				const double At = Timing.Prepare(Frame / Fps);
				TestTrue(TEXT("Preparation never rewinds or plays a hit by itself"), At >= Last && At < Timing.Contact);
				Last = At;
			}
			for (int32 Frames : { 2, 4, 8, 12 })
			{
				double At = Timing.Prepare(Frames / Fps);
				for (int32 I = Frames - 1; I >= 0; --I)
				{
					const double Next = Timing.Advance(At, I / Fps, 1. / Fps, false);
					TestTrue(TEXT("Accelerate continuously once a swing is committed"), Next > At);
					At = Next;
				}
				TestEqual(TEXT("Changing the load never shifts the hit"), At, Timing.Contact, 1.e-6);
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FServiceTimingTest, "Rally.Body.ServiceTiming", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FServiceTimingTest::RunTest(const FString&)
{
	const FStrokeTiming Motion{ 66. / 60., 75. / 60., 86. / 60., 123. / 60. };
	const double Release = 32. / 60.;
	for (double Flight : { .42, .47 / .74, .47 / .62, .47 / .52 })
	{
		TestEqual(TEXT("Release begins on the toss mark"), Motion.Serve(Release, 0., Flight, false), Release);
		const double Waiting = Motion.Serve(Release, Flight, Flight, false);
		TestTrue(TEXT("Without input the elbow gathers but the player never strikes"),
			Waiting > Motion.Back && Waiting < Motion.Contact - .05);
		TestEqual(TEXT("An unplayed toss stays clear of the rubber"),
			Motion.Serve(Release, Flight + .1, Flight, false), Waiting);
		TestEqual(TEXT("A swing meets its booked time"), Motion.Serve(Release, Flight, Flight, true), Motion.Contact, 1.e-6);
		for (double Ahead : { 0., Flight * (.47 - .428) / .47 })
		{
			const double Turn = Flight - Motion.DriveTime(Flight) - Ahead;
			FStrokeTiming::FServiceWrist Wrist;
			const auto PoseAt = [&](double Air) { return Motion.Serve(Release, Air, Flight, false, &Wrist, Ahead); };
			const auto BladeAt = [&](double Air)
			{
				const double At = PoseAt(Air);
				return Motion.Pendulum(At + Wrist.Lead, Wrist);
			};
			const double Pivot = PoseAt(Turn);
			TestEqual(TEXT("The wrist reaches its loaded position without the trunk stopping"),
				Pivot + Wrist.Lead, Motion.Back, 1.e-6);
			constexpr double Step = 1.e-5;
			const double InRate = (Pivot - PoseAt(Turn - Step)) / Step;
			const double OutRate = (PoseAt(Turn + Step) - Pivot) / Step;
			TestEqual(TEXT("The shoulder rate carries across the turn"), InRate, OutRate, .003);
			constexpr double Dt = 1.e-6;
			const FVector Outer = BladeAt(Turn);
			const FVector Enter = (Outer - BladeAt(Turn - Dt)) / Dt;
			const FVector Leave = (BladeAt(Turn + Dt) - Outer) / Dt;
			TestTrue(TEXT("The moving blade rounds the backswing at matching speed and direction"),
				Enter.Size() > 80. && Enter.Equals(Leave, .1));
			// Sample either side separately so a symmetric difference
			// cannot hide a hitch on the way out of the turn.
			const auto Acceleration = [&](double H)
			{
				return (2. * Outer - 5. * BladeAt(Turn + H) + 4. * BladeAt(Turn + 2. * H)
					- BladeAt(Turn + 3. * H)) / (H * H);
			};
			TestTrue(TEXT("The blade accelerates continuously through full draw"),
				Acceleration(-.0001).Equals(Acceleration(.0001), 1.));
			if (Ahead > 0.)
			{
				TestTrue(TEXT("The phone grip is already coming forward before the earliest recognised swing"),
					BladeAt(Flight - Ahead - .080).X > 18.);
				const FVector Early = BladeAt(Flight - .105);
				const FVector Late = BladeAt(Flight - .075);
				TestTrue(TEXT("The wrist keeps sweeping toward a later phone gesture"),
					Late.X > Early.X + 3. && Late.Y < Early.Y);
				TestTrue(TEXT("The forecast alone stays behind the toss"), BladeAt(Flight).X < 53.);
				TestTrue(TEXT("Waiting on the phone never produces a stroke"), PoseAt(Flight + .05) < Motion.Contact - .05);
			}
		}
		// A serve can be recognised late in the drop. A fixed pose while
		// waiting for input makes the hand stop, then jump into the brush.
		double Gathering = Motion.Serve(Release, Flight - .12, Flight, false);
		for (int32 Ms = 110; Ms >= 30; Ms -= 10)
		{
			const double Next = Motion.Serve(Release, Flight - Ms * .001, Flight, false);
			TestTrue(TEXT("A falling toss keeps the arm moving until late input"), Next > Gathering + 1.e-5);
			Gathering = Next;
		}
		for (double Frame : { 1. / 30., 1. / 60., 1. / 120. })
		{
			double Last = Release;
			for (double Air = Frame; Air < Flight; Air += Frame)
			{
				const double Pose = Motion.Serve(Release, Air, Flight, true);
				if (!TestTrue(TEXT("A falling toss never reverses the playing arm"), Pose >= Last && Pose <= Motion.Contact)) break;
				Last = Pose;
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStrokeTimingTest, "Rally.Body.StrokeTiming", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FStrokeTimingTest::RunTest(const FString&)
{
	double Last = FStrokeTiming::Travel(-.201);
	for (int32 Ms = -200; Ms <= 200; ++Ms)
	{
		const double Travel = FStrokeTiming::Travel(.001 * Ms);
		TestTrue(TEXT("The wrist accelerates into impact without reversing or overspeed"), Travel >= Last && Travel - Last <= .00100001);
		if (Ms >= -12 && Ms <= 9) TestEqual(TEXT("Unwarped path through the swept hit"), Travel, .001 * Ms, 1.e-7);
		Last = Travel;
	}
	for (double Frame : {1. / 30., 1. / 60., 1. / 120.})
	{
		for (double Left : {.006, 0., -.008, -.017, -.020})
		{
			const double Before = FStrokeTiming::Travel(-Left);
			const double After = FStrokeTiming::Travel(FStrokeTiming::ThroughAfterMiss(Left, Frame));
			TestTrue(TEXT("A late whiff never rewinds the racket"), After >= Before && After <= Before + Frame + 1.e-7);
		}
	}
	// Check both halves of the stroke against the velocity of the
	// actual swept face, including the acceleration out of a chamber.
	const FVector Contact(41., 49., 97.);
	for (const double Side : { -1., 1. })
	{
		const FVector Velocity = Side * FVector(485., -130., 180.);
		const FVector Tip = Contact + Side * FVector(36., -24., 15.);
		const double Time = .137;
		auto At = [&](double T)
		{
			return FStrokeTiming::Arc(Contact, Velocity, Tip, FVector::ZeroVector, Time, T);
		};
		TestTrue(TEXT("Continuous at impact"), At(0.).Equals(Contact, 1.e-6));
		TestTrue(TEXT("Matches rubber velocity at the join"), ((At(1.e-5) - Contact) / (Time * 1.e-5)).Equals(Velocity, .02));
		TestTrue(TEXT("Completes the whole swing"), At(1.).Equals(Tip, 1.e-6));
		TestTrue(TEXT("Settles at the end of the swing"), (Tip - At(.99999)).Size() < 1.e-6);
		for (int32 Step = 1; Step <= 100; ++Step)
		{
			TestTrue(TEXT("No brake and reversal before the ball"), ((At(Step * .01) - At((Step - 1) * .01)) | (Tip - Contact)) >= 0.);
		}
	}
	for (const FStrokeTiming Motion : { FStrokeTiming{0.3, 0.4, 0.6, 1.}, FStrokeTiming{0.25, 22. / 60., 32. / 60., 52. / 60.}, FStrokeTiming{0.4, 32. / 60., 0.8, 80. / 60.} })
	{
		TestEqual(TEXT("Stay in guard during a long flight"), Motion.Prepare(0.75), 0.);
		TestTrue(TEXT("Move out of the backswing before a late block"), Motion.Prepare(0.) > Motion.Back);
		TestTrue(TEXT("No contact without input"), Motion.Prepare(0.) < Motion.Contact);
		TestTrue(TEXT("Keep moving as the ball closes"), Motion.Prepare(0.1) > Motion.Prepare(0.25));
		TestEqual(TEXT("Keep the follow-through"), Motion.Recovery(Motion.Follow), 1.);
		TestEqual(TEXT("Back in guard before stopping"), Motion.Recovery(Motion.Length), 0.);
		for (const int32 Fps : { 30, 60, 120 })
		{
			const double Delta = 1. / Fps;
			for (const double Lead : { 0.1, 0.2, 0.5 })
			{
				double At = Motion.Prepare(Lead);
				for (int32 Frame = FMath::RoundToInt(Lead * Fps) - 1; Frame >= 0; --Frame)
				{
					const double Next = Motion.Advance(At, Frame * Delta, Delta, false);
					TestTrue(TEXT("No hold or rewind during a committed stroke"), Next > At);
					At = Next;
				}
				TestEqual(TEXT("Contact on time"), At, Motion.Contact, 1.e-6);
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFootworkTest, "Rally.Body.Footwork", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** Runs a player around at match speeds, opening up for forehands on the way, and checks that planted feet stay put and the body stays over them. */
bool FFootworkTest::RunTest(const FString&)
{
	FRandomStream Random(11);
	for (const double Frame : { 1. / 30., 1. / 60., 1. / 120. })
	{
		for (const double Stance : { 38., 60., 72. })
		{
			FFootwork Work;
			FVector Position = FVector::ZeroVector, Velocity = FVector::ZeroVector, Goal = FVector::ZeroVector;
			FFootwork::FStance Ready, Open;
			for (int32 F = 0; F < 2; ++F)
			{
				const double Side = F == 0 ? -0.5 : 0.5;
				Ready.Place[F] = FVector2D((F == 0 ? 0.1 : -0.15) * Stance, Side * Stance);
				// Side-on for a forehand, the right foot well back.
				Open.Place[F] = FVector2D((F == 0 ? 0.25 : -0.4) * Stance, Side * 0.8 * Stance);
				Open.Yaw[F] = Ready.Yaw[F] + (F == 0 ? 15. : 40.);
			}
			Work.Reset(FTransform(Position), Ready);
			double Slide = 0., WorstGap = 1.e9, WorstOffset = 0., Wait = 0.;
			int32 Steps = 0, StillSteps = 0, Airborne = 0, Frames = 0;
			for (double Time = 0.; Time < 120.; Time += Frame, ++Frames)
			{
				if ((Wait -= Frame) < 0.)
				{
					Goal = FVector(Random.FRandRange(-60., 60.), Random.FRandRange(-110., 110.), 0.);
					Wait = Random.FRandRange(0.7, 1.6);
				}
				const FVector Wanted = ((Goal - Position) * 8.).GetClampedToMaxSize(360.);
				Velocity += (Wanted - Velocity).GetClampedToMaxSize(1600. * Frame);
				Position += Velocity * Frame;
				const FFootwork::FFoot Before[2] = { Work.Feet[0], Work.Feet[1] };
				Work.Update(FTransform(Position), Velocity, FMath::Fmod(Time, 3.1) < 0.7 ? Open : Ready, Frame);
				for (int32 F = 0; F < 2; ++F)
				{
					if (!Before[F].IsStepping()) Slide = FMath::Max(Slide, FVector::Dist2D(Before[F].Position, Work.Feet[F].Position));
					if (!Before[F].IsStepping() && Work.Feet[F].IsStepping()) { ++Steps; if (Velocity.Size() < 1.) ++StillSteps; }
				}
				Airborne += Work.Feet[0].IsStepping() && Work.Feet[1].IsStepping();
				WorstGap = FMath::Min(WorstGap, Work.Feet[1].Position.Y - Work.Feet[0].Position.Y);
				WorstOffset = FMath::Max(WorstOffset, FVector::Dist2D(Position, 0.5 * (Work.Feet[0].Position + Work.Feet[1].Position)));
			}
			AddInfo(FString::Printf(TEXT("%.0f fps, stance %.0f cm: %.1f steps a second, %d while still, both feet up %.0f%% of the time, feet never closer than %.0f cm, body at most %.0f cm from between the feet"),
				1. / Frame, Stance, Steps / 120., StillSteps, 100. * Airborne / Frames, WorstGap, WorstOffset));
			TestTrue(TEXT("planted feet do not slide"), Slide < 0.01);
			TestTrue(TEXT("feet do not cross"), WorstGap > 0.2 * Stance);
			TestTrue(TEXT("body stays over the feet"), WorstOffset < 0.9 * Stance);
			TestTrue(TEXT("steps are not frantic"), Steps / 120. < 7.);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWidePlantTest, "Rally.Body.WidePlant", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWidePlantTest::RunTest(const FString&)
{
	for (const double Frame : { 1. / 30., 1. / 60., 1. / 120. })
	{
		for (int32 Trail : { 0, 1 })
		{
			FFootwork Work;
			FFootwork::FStance Ready;
			const FTransform Body = FTransform::Identity;
			Work.Reset(Body, Ready);
			// The lead shoe just landed on a deep receive. The other foot
			// is still at its old mark, about 50 cm outside the ready pose.
			const FVector Plant = Work.Feet[1 - Trail].Position;
			const FVector Home = Work.Feet[Trail].Position;
			Work.Feet[Trail].Position.Y += Trail ? 50. : -50.;
			Work.Feet[Trail].Rested = .5;
			for (double T = 0.; T <= .14; T += Frame)
			{
				Ready.UntilContact = .10 - T;
				const FVector Previous = Work.Feet[Trail].Position;
				Work.Update(Body, FVector::ZeroVector, Ready, Frame);
				TestTrue(TEXT("Lead foot remains on its mark"), Work.Feet[1 - Trail].Position.Equals(Plant, .01));
				TestTrue(TEXT("Closing step stays continuous"), FVector::Dist2D(Work.Feet[Trail].Position, Previous) < 810. * Frame);
				if (T >= .10)
				{
					TestTrue(TEXT("Trail foot lands before the brush"), !Work.Feet[Trail].IsStepping() &&
						FVector::Dist2D(Work.Feet[Trail].Position, Home) < 15.);
				}
			}
			TestEqual(TEXT("Only one closing step"), Work.Landed, 1);
			// Reproduce a new deadline partway through a long chase.
			// The player should plant short and reach the rest of the way.
			Work.Reset(Body, Ready);
			const FVector Wide = Home + FVector(-72., Trail ? 28. : -28., 0.);
			Work.Feet[Trail].Position = Wide;
			Ready.UntilContact = .25;
			Work.Update(Body, FVector::ZeroVector, Ready, Frame);
			TestTrue(TEXT("Long recovery starts"), Work.Feet[Trail].IsStepping());
			Ready.UntilContact = 0.;
			Work.Update(Body, FVector::ZeroVector, Ready, Frame);
			TestTrue(TEXT("An earlier strike shortens the step"), !Work.Feet[Trail].IsStepping() &&
				FVector::Dist2D(Wide, Work.Feet[Trail].Position) <= 805. * Frame);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FServiceFootworkTest, "Rally.Body.ServiceFootwork", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FServiceFootworkTest::RunTest(const FString&)
{
	for (const double Frame : { 1. / 30., 1. / 60., 1. / 120. })
	{
		for (const double Facing : { 0., 180. })
		{
			FFootwork Work;
			const FTransform Body(FRotator(0., Facing, 0.), FVector(-189., -103., 0.));
			FFootwork::FStance Guard, Serve;
			Guard.Place[0] = FVector2D(17., -36.);
			Guard.Place[1] = FVector2D(4., 35.);
			Serve.Place[0] = FVector2D(26., 25.);
			Serve.Place[1] = FVector2D(-27., -2.);
			Serve.Yaw[0] = 52.;
			Serve.Yaw[1] = 102.;
			Serve.Service = FFootwork::EService::Set;
			Work.Reset(Body, Guard);
			for (double Time = 0.; Time < 1.; Time += Frame) Work.Update(Body, FVector::ZeroVector, Serve, Frame);
			const FVector Left = Body.TransformPosition(FVector(Serve.Place[0], 0.));
			const FVector Right = Body.TransformPosition(FVector(Serve.Place[1], 0.));
			// A late adjustment may still be easing into its plant on
			// the first frame of a toss, especially at 30 Hz.
			Work.Feet[1].From = Right - FVector(5., 0., 0.);
			Work.Feet[1].To = Right;
			Work.Feet[1].Duration = .12;
			Work.Feet[1].Progress = .7;
			Work.Feet[1].Position = Right - FVector(1., 0., 0.);
			Work.Feet[1].Raised = .8;
			Serve.Service = FFootwork::EService::Hold;
			for (double Time = .9; Time > 0.; Time -= Frame)
			{
				Serve.UntilContact = Time;
				Work.Update(Body, FVector::ZeroVector, Serve, Frame);
				TestTrue(TEXT("The left toe stays at the corner"), Work.Feet[0].Position.Equals(Left, .01));
				TestTrue(TEXT("The right toe stays outside the left"), Work.Feet[1].Position.Equals(Right, .01));
				TestEqual(TEXT("Both shoes stay planted on the toss"), Work.Feet[0].Raised + Work.Feet[1].Raised, 0.);
			}
			const int32 Before = Work.Landed;
			Guard.Service = FFootwork::EService::Open;
			Guard.Travel = Body.TransformVector(FVector(-6.5, 65., 0.));
			// A missed presentation can span a landing. Both steps must
			// still fit before the serve blends back to the ready stance.
			FFootwork Delayed = Work;
			double Elapsed = 0.;
			for (const double Tick : { .072, .104, .085, .085, .092, .076, .072 })
			{
				Elapsed += Tick;
				Guard.UntilContact = -Elapsed;
				Delayed.Update(Body, FVector::ZeroVector, Guard, Tick);
				TestFalse(TEXT("A long frame keeps one supporting leg"),
					Delayed.Feet[0].Raised > 0. && Delayed.Feet[1].Raised > 0.);
			}
			TestEqual(TEXT("Both feet settle by 586 ms despite uneven frames"), Delayed.Landed - Before, 2);
			double WorstSpeed = 0.;
			for (double Time = 0.; Time < .63; Time += Frame)
			{
				const FVector Last = Work.Feet[1].Position;
				Guard.UntilContact = -Time;
				Work.Update(Body, FVector::ZeroVector, Guard, Frame);
				if (Time < .06) TestTrue(TEXT("The rear toe holds through contact"), Work.Feet[1].Position.Equals(Right, .01));
				if (Work.Landed == Before) TestTrue(TEXT("Left foot supports the first step"), Work.Feet[0].Position.Equals(Left, .01));
				TestFalse(TEXT("Both shoes never leave the court together on recovery"), Work.Feet[0].Raised > 0. && Work.Feet[1].Raised > 0.);
				WorstSpeed = FMath::Max(WorstSpeed, FVector::Distance(Work.Feet[1].Position, Last) / Frame);
			}
			TestEqual(TEXT("Two steps from service to guard"), Work.Landed - Before, 2);
			TestTrue(TEXT("Rear shoe travels continuously"), WorstSpeed < 650.);
			for (int32 F = 0; F < 2; ++F)
			{
				const FVector Home = Body.TransformPosition(FVector(Guard.Place[F], 0.)) + Guard.Travel;
				TestTrue(TEXT("Land in guard"), Work.Feet[F].Position.Equals(Home, .01));
			}
		}
	}
	return true;
}

#endif
