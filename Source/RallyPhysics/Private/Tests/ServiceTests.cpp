#include "Misc/AutomationTest.h"
#include "StrokePath.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace Rally
{
	namespace
	{
		struct FServeTrial
		{
			FBallState Launch;
			FVector Bounce[3] = {};
			int32 Count = 0;
			double Clearance = -1.;
			bool bNet = false;
		};

		FServeTrial PlayService(const FVector& Motion, double Open, double Height, double Dir)
		{
			FSwing Hand;
			Hand.Face = FVector(FMath::Sqrt(1. - Open * Open), 0., Open);
			Hand.Velocity = Motion;
			Hand.bForehand = true;
			const FBallState Drop{ FVector(-1.505 * Dir, -.525 * Dir, Height), FVector(0., 0., -2.25) };
			const FStrokePath Stroke = PlanServe(Drop, Hand, Dir, false);
			FServeTrial Result;
			FBallState Ball = Result.Launch = AssistServe(Drop, Hand, Stroke, Dir);
			for (int32 I = 0; I < 960 && Ball.Position.Z > 0. && Result.Count < 3; ++I)
			{
				FBallContacts Contacts;
				const FVector Prev = Ball.Position;
				Advance(Ball, 1. / 480., &Contacts);
				if (Prev.X * Dir < 0. && Ball.Position.X * Dir >= 0.)
				{
					const double T = -Prev.X / (Ball.Position.X - Prev.X);
					Result.Clearance = FMath::Lerp(Prev.Z, Ball.Position.Z, T) - Court::NetHeight - Court::BallRadius;
				}
				for (const FBallContact& C : Contacts)
				{
					if (C.Surface == EBallSurface::Net) Result.bNet = true;
					if (C.Surface == EBallSurface::Table && C.Normal.Z > .99 && Result.Count < 3)
						Result.Bounce[Result.Count++] = C.Position * FVector(Dir, Dir, 1.);
				}
			}
			return Result;
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPhoneServiceTest, "Rally.Physics.PhoneService",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
	bool FPhoneServiceTest::RunTest(const FString&)
	{
		for (double Dir : { -1., 1. })
		for (double Wing : { -1., 1. })
		{
			const FBallState Toss{ FVector(-1.505 * Dir, -.525 * Dir, .26), FVector(0., 0., -2.2) };
			const auto Serve = [&](double Open, FVector Motion)
			{
				FSwing S;
				S.bForehand = Wing > 0.;
				S.Face = Wing * FVector(FMath::Sqrt(1. - Open * Open), 0., Open);
				S.Velocity = Motion;
				const FStrokePath Path = PlanServe(Toss, S, Dir, true);
				const FVector N = Path.Contact.Face(S.bForehand);
				TestTrue(TEXT("The measured rubber closes on the toss"),
					Path.bForehand == S.bForehand && Dir * N.X > 0. && ((Path.Velocity - Toss.Velocity) | N) > 0.);
				TestTrue(TEXT("Both service sweeps turn through contact"), Wing * Path.RotationRate.Z < 0.);
				return AssistServe(Toss, S, Path, Dir);
			};
			const auto Top = [](const FBallState& Shot)
			{
				return TopSpin(Shot.Velocity, Shot.Spin) / UE_DOUBLE_TWO_PI;
			};
			const FBallState Flat = Serve(-.2, { 3.5, 0., -1.8 });
			const FBallState Cut = Serve(.8, { 3.5, 0., -1.8 });
			TestTrue(TEXT("Opening under the same stroke adds cut"), FMath::Abs(Top(Flat)) < 10. && Top(Cut) < -25.);
			const FBallState Push = Serve(0., { 2.1, 0., 0. });
			TestTrue(TEXT("A compact straight service drive carries past a short touch"),
				Push.Velocity.Size() > 5. && Push.Velocity.Size() > Serve(0., { .9, 0., 0. }).Velocity.Size() + .7);
			TestTrue(TEXT("Pressure can still produce a fast serve"), Serve(-.1, { 7., 0., .4 }).Velocity.Size() > Flat.Velocity.Size() + 1.);
			const FBallState Left = Serve(.05, { 2.8, -3.5, .1 });
			const FBallState Right = Serve(.05, { 2.8, 3.5, .1 });
			TestTrue(TEXT("A lateral brush can turn either way on either rubber"), Left.Spin.Z > 100. && Right.Spin.Z < -100.);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FServiceChoiceTest, "Rally.Physics.ServiceChoice",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
	bool FServiceChoiceTest::RunTest(const FString&)
	{
		// The same swing has to give the same serve. A player cannot feel where in a
		// few centimetres of the toss the racket met the ball.
		double Widest = 1., Softer = 1.;
		for (double Open : { -.2, 0., .3, .7 })
		for (double Lift : { -1.8, 0., .8 })
		for (double Height = .12; Height < .325; Height += .025)
		{
			double Fastest = 0.;
			for (double Hand = 1.; Hand < 7.6; Hand += .5)
			{
				FSwing S;
				S.bForehand = true;
				S.Face = FVector(FMath::Sqrt(1. - Open * Open), 0., Open);
				S.Velocity = FVector(Hand, 0., Lift);
				const auto Speed = [&](double Up)
				{
					const FBallState Toss{ FVector(-1.505, -.525, Up), FVector(0., 0., -2.2) };
					return AssistServe(Toss, S, PlanServe(Toss, S, 1., true), 1.).Velocity.Size();
				};
				const double Here = Speed(Height), Near = Speed(Height + .005);
				Widest = FMath::Max(Widest, FMath::Max(Here, Near) / FMath::Min(Here, Near));
				if (Lift == 0. && Open < .5) Softer = FMath::Min(Softer, Here / FMath::Max(Here, Fastest));
				Fastest = FMath::Max(Fastest, Here);
			}
		}
		AddInfo(FString::Printf(TEXT("5 mm of toss changes a serve by at most %.0f%%. A harder swing keeps at least %.0f%% of the speed."),
			100. * (Widest - 1.), 100. * Softer));
		TestTrue(TEXT("The height of the toss never picks another serve"), Widest < 1.15);
		TestTrue(TEXT("Swinging harder never gives a softer serve"), Softer > .95);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FServiceSmoothTest, "Rally.Physics.ServeSpeedRisesEvenly",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
	bool FServiceSmoothTest::RunTest(const FString&)
	{
		// Met low, no legal serve is left between a soft one and a driven one. From about 26 cm up there is one at every speed.
		double Step = 0.;
		for (double Height : { .26, .30 })
		{
			double Last = 0.;
			for (double Hand = 1.2; Hand < 4.05; Hand += .1)
			{
				FSwing S;
				S.bForehand = true;
				S.Face = FVector::ForwardVector;
				S.Velocity = FVector(Hand, 0., 0.);
				const FBallState Toss{ FVector(-1.505, -.525, Height), FVector(0., 0., -2.2) };
				const double Speed = AssistServe(Toss, S, PlanServe(Toss, S, 1., true), 1.).Velocity.Size();
				if (Last > 0.) Step = FMath::Max(Step, Speed - Last);
				Last = Speed;
			}
		}
		AddInfo(FString::Printf(TEXT("A tenth of a metre a second more in the hand adds at most %.2f m/s"), Step));
		TestTrue(TEXT("There is no jump between a soft serve and a driven one"), Step < .6);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FServiceBrushTest, "Rally.Physics.ServeBrush",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
	bool FServiceBrushTest::RunTest(const FString&)
	{
		for (double Dir : { 1., -1. })
		{
			for (double Open : { 0., .84 })
			{
				FSwing Cut;
				Cut.Velocity = FVector(2., .15, -1.);
				Cut.Face = FVector(FMath::Sqrt(1. - Open * Open), 0., Open);
				const FBallState Drop{ FVector(-1.505 * Dir, -.525 * Dir, .21), FVector(0., 0., -2.25) };
				const FStrokePath Sweep = PlanServe(Drop, Cut, Dir, false);
				const FVector Face = Sweep.Sample(0.).Face(true);
				const FVector CutTip = Sweep.Sample(0.).Rotation.GetAxisZ();
				TestTrue(TEXT("The tip points across the end line, a little below the hand"),
					Dir * CutTip.Y > .75 && CutTip.Z > -.45 && CutTip.Z < .14 && FMath::Abs(Face | CutTip) < 1.e-6);
				const FBallState Shot = AssistServe(Drop, Cut, Sweep, Dir);
				const double Spin = TopSpin(Shot.Velocity, Shot.Spin);
				// As open as this much backspin at this pace takes on real rubber.
				TestTrue(TEXT("The open face brushes beneath the ball"), Face.Z > .5 &&
					(Drop.Position - Sweep.Sample(0.).Centre).Equals(Face * Court::ContactOffset, .0001));
				TestTrue(TEXT("The brush closes on the descending toss"), ((Sweep.Velocity - Drop.Velocity) | Face) > 0.);
				TestTrue(TEXT("The brush and the spin agree from both ends"), Spin < -135.);
				Cut.Velocity.Z = .28;
				Cut.Face = FVector::ForwardVector;
				const FStrokePath Fast = PlanServe(Drop, Cut, Dir, false);
				const FVector FastTip = Fast.Sample(0.).Rotation.GetAxisZ();
				TestTrue(TEXT("On the faster serve the head drops outside the hand"),
					Dir * FastTip.Y > .40 && FastTip.Z < -.26 && FastTip.Z < CutTip.Z);
				TestTrue(TEXT("A forward serve keeps a steeper blade and forward roll"), Fast.Sample(0.).Face(true).Z < .72 &&
					Dir * AssistServe(Drop, Cut, Fast, Dir).Spin.Y > 0.);
				for (const FStrokePath* Action : { &Sweep, &Fast })
				{
					const FBladePose Before = Action->Sample(-.006), At = Action->Sample(0.), After = Action->Sample(.006);
					const FVector Arrive = At.Centre - Action->Sample(-.03).Centre, Leave = Action->Sample(.03).Centre - At.Centre;
					TestTrue(TEXT("The forearm goes through the ball and curls inwards as it does"),
						Dir * Arrive.X > 0. && Dir * Leave.X > 0. && (Arrive.GetSafeNormal() ^ Leave.GetSafeNormal()).Z < -.05);
					TestTrue(TEXT("The shaft keeps turning through the brush"),
						Before.Rotation.AngularDistance(At.Rotation) > .025 &&
						At.Rotation.AngularDistance(After.Rotation) > .025);
				}
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FServiceRacketTest, "Rally.Physics.ServeComesOffTheRacket",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
	bool FServiceRacketTest::RunTest(const FString&)
	{
		// Whatever the help decides, the racket on the screen has to be one that would really have served that ball.
		FRandomStream Random(11);
		double Off = 0., Worst = 0., Spin = 0.;
		constexpr int32 Serves = 300;
		for (int32 I = 0; I < Serves; ++I)
		{
			const double Dir = I % 4 < 2 ? 1. : -1., Wing = I % 2 ? 1. : -1.;
			const double Hand = Random.FRandRange(.8, 8.), Rise = Random.FRandRange(-1., .3), Turn = Random.FRandRange(-.9, .9), Open = Random.FRandRange(-.3, 1.);
			FSwing S;
			S.bForehand = Wing > 0.;
			S.Velocity = Hand * DirectionAt(Turn, Rise, 1.);
			S.Face = Wing * DirectionAt(0., Open, 1.);
			const FBallState Toss{ FVector(-1.5 * Dir, -.5 * Dir, Random.FRandRange(.13, .3)), FVector(0., 0., -Random.FRandRange(1.6, 2.3)) };
			const FStrokePath Path = PlanServe(Toss, S, Dir, true);
			const FBallState Served = AssistServe(Toss, S, Path, Dir);
			FBallState Struck = Toss;
			TestTrue(TEXT("The racket meets the ball"), StrikeWithRubber(Struck, Path.Contact.Face(S.bForehand), Path.Velocity));
			const double Error = (Struck.Velocity - Served.Velocity).Size();
			Off += Error / Serves;
			Worst = FMath::Max(Worst, Error);
			Spin += (Struck.Spin - Served.Spin).Size() / UE_DOUBLE_TWO_PI / Serves;
		}
		AddInfo(FString::Printf(TEXT("The drawn racket gives the served ball to within %.2f m/s on average, %.2f at worst, and %.1f rev/s"), Off, Worst, Spin));
		TestTrue(TEXT("The racket and the ball agree"), Off < .25 && Worst < 1.6 && Spin < 8.);
		double Last = 0.;
		for (double Hand : { 1., 2., 3.5, 6. })
		{
			FSwing S;
			S.bForehand = true;
			S.Velocity = FVector(Hand, 0., 0.);
			const double Bat = PlanServe({ FVector(-1.5, -.5, .2), FVector(0., 0., -2.) }, S, 1., true).Velocity.Size();
			TestTrue(TEXT("A faster hand shows a faster racket"), Bat > Last + .1);
			Last = Bat;
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FServicePlacementTest, "Rally.Physics.ServePlacement",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
	bool FServicePlacementTest::RunTest(const FString&)
	{
		enum class ETestServe { Short, Flat, Long, Cut, Pendulum, Reverse };
		struct FCase { ETestServe Kind; const TCHAR* Name; FVector Motion; double Face; };
		const FCase Cases[] = {
			{ ETestServe::Short, TEXT("Short brush"), {1.2, .1, -1.}, .71 },
			{ ETestServe::Flat, TEXT("Flat"), {2.6, 0., .8}, 0. },
			{ ETestServe::Long, TEXT("Long"), {4.9, .01, .2}, 0. },
			{ ETestServe::Cut, TEXT("Cut"), {2.2, 0., -1.}, .8 },
			{ ETestServe::Pendulum, TEXT("Pendulum"), {1., 2.4, -.1}, .25 },
			{ ETestServe::Reverse, TEXT("Reverse"), {1., -2.4, -.1}, .25 },
		};
		for (const double Z : {.16, .27, .41})
		{
			double Short = 0., Long = 0., First = 0., Flat = 0.;
			for (const FCase& C : Cases)
			{
				const FServeTrial A = PlayService(C.Motion, C.Face, Z, 1.);
				const FServeTrial B = PlayService(C.Motion, C.Face, Z, -1.);
				AddInfo(FString::Printf(TEXT("%s %.0f cm: %.2f m/s spin %.1f, %.1f rad/s, x %.2f %.2f %.2f y %.2f clears %.1f cm"),
					C.Name, Z * 100., A.Launch.Velocity.Size(), A.Launch.Spin.Y, A.Launch.Spin.Z, A.Bounce[0].X,
					A.Bounce[1].X, A.Bounce[2].X, A.Bounce[1].Y, 100. * A.Clearance));
				TestTrue(TEXT("Own side then receiver"), A.Count >= 2 && A.Bounce[0].X < 0. && A.Bounce[1].X > 0. &&
					!A.bNet && A.Clearance > .01);
				TestTrue(TEXT("Fair from either end"), A.Count == B.Count && A.Bounce[1].Equals(B.Bounce[1], .001));
				if (C.Kind == ETestServe::Short)
				{
					Short = A.Bounce[1].X;
					First = A.Bounce[0].X;
					TestTrue(TEXT("A short brush stays on the table for a second bounce"),
						A.Count == 3 && A.Bounce[2].X > 0. && A.Bounce[2].X < Court::HalfLength);
					TestTrue(TEXT("A soft brush still spins"), A.Launch.Spin.Y < -120.);
				}
				if (C.Kind == ETestServe::Flat) Flat = A.Bounce[1].X;
				if (C.Kind == ETestServe::Long)
				{
					Long = A.Bounce[1].X;
					TestTrue(TEXT("Deep serve carries past the receiver's end line"), A.Count == 2 && Long > 1.);
					if (Z < .3) TestTrue(TEXT("Hard serve first bounces closer to the server"), A.Bounce[0].X < First - .2);
				}
				if (C.Kind == ETestServe::Pendulum || C.Kind == ETestServe::Reverse)
				{
					TestTrue(TEXT("Reversing the brush reverses spin and placement"),
						A.Launch.Spin.Z * C.Motion.Y < -200. && A.Bounce[1].Y * C.Motion.Y > .5);
				}
			}
			TestTrue(TEXT("Power controls depth"), Flat > Short + .2 && Long > Flat + .12);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FServiceControlTest, "Rally.Physics.ServeControl",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
	bool FServiceControlTest::RunTest(const FString&)
	{
		int32 Missed = 0;
		for (double Z : {.16, .23, .33})
		{
			for (bool bCut : {false, true})
			{
				double Worst = 0., Power = 0., Last = 0., Previous = 0., BiggestFirst = 0.;
				for (int32 I = 0; I <= 80; ++I)
				{
					const double Pace = 1. + .032 * I;
					const FServeTrial T = PlayService(FVector(Pace, .3, bCut ? -1. : .16), bCut ? .8 : 0., Z, 1.);
					if (T.Count < 2 || T.bNet) ++Missed;
					if (I > 0)
					{
						const double Step = FMath::Abs(T.Bounce[1].X - Last);
						if (Step > Worst) { Worst = Step; Power = Pace; }
						BiggestFirst = FMath::Max(BiggestFirst, FMath::Abs(T.Bounce[0].X - Previous));
					}
					Last = T.Bounce[1].X;
					Previous = T.Bounce[0].X;
				}
				AddInfo(FString::Printf(TEXT("%s %.0f cm, largest depth step %.1f cm at %.2f m/s, first bounce step %.1f cm"),
					bCut ? TEXT("Cut") : TEXT("Flat"), 100. * Z, 100. * Worst, Power, 100. * BiggestFirst));
				TestTrue(TEXT("A small speed change keeps the intended length"), Worst < .18);
			}
		}
		TestEqual(TEXT("No missed serves in the placement sweep"), Missed, 0);
		return true;
	}
}

#endif
