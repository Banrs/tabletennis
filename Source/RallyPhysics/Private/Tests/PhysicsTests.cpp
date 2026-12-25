#include "Misc/AutomationTest.h"
#include "PhoneStroke.h"
#include "ShotAssist.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace Rally;
using namespace Rally::Court;

namespace
{
	constexpr auto TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;

	FBallState Drive(double Speed, double ElevationDegrees, double TopSpin = 0., double HeadingDegrees = 0.)
	{
		const double Up = FMath::DegreesToRadians(ElevationDegrees), Turn = FMath::DegreesToRadians(HeadingDegrees);
		FBallState Ball;
		Ball.Position = FVector(-1.6, 0., 0.22);
		Ball.Velocity = Speed * FVector(FMath::Cos(Up) * FMath::Cos(Turn), FMath::Cos(Up) * FMath::Sin(Turn), FMath::Sin(Up));
		// Topspin toward +X: the top of the ball moves forward.
		Ball.Spin = FVector(0., TopSpin, 0.);
		return Ball;
	}

	bool LandsIn(const FBallState& Ball)
	{
		const FShotProbe P = ProbeShot(Ball, 1.);
		return P.bReachesNet && P.NetClearance > 0. && P.Depth > 0. && P.Depth < HalfLength && FMath::Abs(P.Across) < HalfWidth;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyDropTest, "Rally.Physics.DropHeight", TestFlags)
bool FRallyDropTest::RunTest(const FString&)
{
	FBallState Ball;
	Ball.Position = FVector(0.6, 0., 0.30 + BallRadius);
	FBallContacts Contacts;
	double Peak = 0.;
	for (int32 I = 0; I < 240; ++I)
	{
		Advance(Ball, 1. / 240., &Contacts);
		if (Contacts.Num() == 1) Peak = FMath::Max(Peak, Ball.Position.Z - BallRadius);
	}
	AddInfo(FString::Printf(TEXT("30 cm drop rebounds %.1f cm"), Peak * 100.));
	TestTrue(TEXT("Rebound is 23 to 27 cm"), Peak > 0.23 && Peak < 0.27);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyFlightTest, "Rally.Physics.Flight", TestFlags)
bool FRallyFlightTest::RunTest(const FString&)
{
	FBallState Falling;
	Falling.Position.Z = 1000.;
	for (int32 I = 0; I < 2400; ++I) Fly(Falling, 1. / 240.);
	AddInfo(FString::Printf(TEXT("Terminal speed %.2f m/s"), -Falling.Velocity.Z));
	TestTrue(TEXT("Terminal speed is 8 to 9.5 m/s"), Falling.Velocity.Z < -8. && Falling.Velocity.Z > -9.5);

	const double Flat = ProbeShot(Drive(9., 8.), 1.).Depth;
	const double Top = ProbeShot(Drive(9., 8., 300.), 1.).Depth;
	const double Back = ProbeShot(Drive(9., 8., -300.), 1.).Depth;
	AddInfo(FString::Printf(TEXT("Depth topspin %.2f, flat %.2f, backspin %.2f m"), Top, Flat, Back));
	TestTrue(TEXT("Topspin dips and backspin floats"), Top < Flat - 0.1 && Back > Flat + 0.1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyCollisionTest, "Rally.Physics.Collision", TestFlags)
bool FRallyCollisionTest::RunTest(const FString&)
{
	for (const double Speed : { 3., 12., 30., 45. })
	{
		FBallState Ball;
		Ball.Position = FVector(-0.9, 0., 0.5);
		Ball.Velocity = FVector(0.5, 0., -1.).GetSafeNormal() * Speed;
		FBallContacts Contacts;
		Advance(Ball, 0.25, &Contacts);
		TestTrue(FString::Printf(TEXT("%.0f m/s ball hits the table first"), Speed), Contacts.Num() > 0 && Contacts[0].Surface == EBallSurface::Table);
		TestTrue(TEXT("Ball is never inside the table"), Ball.Position.Z > 0. || FMath::Abs(Ball.Position.X) > HalfLength);

		Ball = {};
		Ball.Position = FVector(-0.4, 0.1, 0.08);
		Ball.Velocity = FVector(Speed, 0., 0.3);
		Contacts.Reset();
		Advance(Ball, 0.4 / Speed + 0.01, &Contacts);
		TestTrue(FString::Printf(TEXT("%.0f m/s ball is stopped by the net"), Speed), Ball.Position.X < 0.);
	}

	const auto BounceSpeed = [](double TopSpin)
	{
		FBallState Ball;
		Ball.Position = FVector(0.4, 0., 0.1);
		Ball.Velocity = FVector(5., 0., -3.);
		Ball.Spin = FVector(0., TopSpin, 0.);
		Advance(Ball, 0.06);
		return Ball.Velocity.X;
	};
	TestTrue(TEXT("Topspin kicks forward, backspin bites"), BounceSpeed(400.) > BounceSpeed(0.) && BounceSpeed(0.) > BounceSpeed(-400.));

	FBallState Coarse = Drive(8., 9., 150.), Fine = Coarse;
	for (int32 I = 0; I < 60; ++I) Advance(Coarse, 1. / 60.);
	for (int32 I = 0; I < 97; ++I) Advance(Fine, 1. / 97.);
	const double Drift = FVector::Dist(Coarse.Position, Fine.Position);
	AddInfo(FString::Printf(TEXT("60 and 97 Hz callers differ by %.2f mm after 1 s"), Drift * 1000.));
	TestTrue(TEXT("Frame rate does not change the rally"), Drift < 0.01);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallySpinFlightTest, "Rally.Physics.SpinInFlight", TestFlags)
bool FRallySpinFlightTest::RunTest(const FString&)
{
	// Keep both a short assist prediction and the high-rate solver honest.
	auto Flight = [](double Spin, int32 Hz)
	{
		FBallState Ball;
		Ball.Velocity = FVector(7., 0., .7);
		Ball.Spin = FVector(0., 0., Spin);
		for (int32 I = 0; I < Hz / 2; ++I) Fly(Ball, 1. / Hz);
		return Ball;
	};
	const double Light = 34. * 2. * UE_DOUBLE_PI;
	const double Heavy = 72. * 2. * UE_DOUBLE_PI;
	const FBallState Block = Flight(Light, 480), Brush = Flight(Heavy, 480);
	const FBallState Reverse = Flight(-Heavy, 480), Probe = Flight(Heavy, 120);
	const double LightLoss = 1. - Block.Spin.Z / Light, HeavyLoss = 1. - Brush.Spin.Z / Heavy;
	AddInfo(FString::Printf(TEXT("Half second spin losses %.2f%% and %.2f%%, sidespin bends %.1f cm"),
		100. * LightLoss, 100. * HeavyLoss, 100. * Brush.Position.Y));
	TestTrue(TEXT("A light stroke retains nearly all of its spin"), LightLoss > 0. && LightLoss < .04);
	TestTrue(TEXT("Heavy spin decays faster"), HeavyLoss > LightLoss && HeavyLoss > .04 && HeavyLoss < .08);
	TestTrue(TEXT("Spin axis persists"), Brush.Spin.X == 0. && Brush.Spin.Y == 0.);
	TestTrue(TEXT("No spin invented"), Flight(0., 120).Spin.IsZero());
	TestTrue(TEXT("Reverse brush mirrors the curve"), Brush.Position.Y > .05 &&
		Reverse.Position.Equals(Brush.Position * FVector(1., -1., 1.), 1.e-6));
	TestTrue(TEXT("Flight probe agrees with match"), Probe.Spin.Equals(Brush.Spin, 1.e-5) &&
		Probe.Position.Equals(Brush.Position, .001));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyPlasticTest, "Rally.Physics.PlasticRebounds", TestFlags)
bool FRallyPlasticTest::RunTest(const FString&)
{
	// Post-collision examples from Inaba et al., J Hum Kinet 55 (2017)
	// pp.32–33. Paper units: km/h and revolutions/second. Test the bounce
	// in isolation, before flight or any subsequent paddle assistance.
	constexpr double Turn = 2. * UE_DOUBLE_PI;
	const auto Rebound = [](FVector V, FVector W)
	{
		FBallState Ball { FVector(.55, .08, BallRadius), V, W };
		Advance(Ball, 1.e-6);
		return Ball;
	};
	struct FCase
	{
		const TCHAR* Name;
		double Across, Down, Spin, Exit, Rise;
	};
	const FCase Shots[] = {
		{ TEXT("Serve"), 21., 8., -60., 16.3, 7.7 },
		{ TEXT("Smash"), 77., 28., 60., 61.2, 23.5 },
		{ TEXT("Drive"), 42., 24., 100., 43.4, 20.7 },
		{ TEXT("Heavy drive"), 42., 24., 170., 51.9, 20.7 },
	};
	for (const FCase& Shot : Shots)
	{
		const FVector In(Shot.Across / 3.6, 0., -Shot.Down / 3.6), Spin(0., Shot.Spin * Turn, 0.);
		const FBallState Out = Rebound(In, Spin);
		const FVector Exit = Out.Velocity * 3.6;
		AddInfo(FString::Printf(TEXT("%s exits %.2f horizontal, %.2f vertical km/h and %.1f rev/s"),
			Shot.Name, Exit.X, Exit.Z, Out.Spin.Y / Turn));
		TestTrue(FString::Printf(TEXT("%s rebound within 0.6 km/h"), Shot.Name),
			FMath::Abs(Exit.X - Shot.Exit) < .6 && FMath::Abs(Exit.Z - Shot.Rise) < .6);
		if (Shot.Spin < 0.) TestTrue(TEXT("Serve retains backspin"), FMath::Abs(Out.Spin.Y / Turn + 44.) < 1.5);
		const FQuat Q(FVector::UpVector, 2.11);
		const FBallState Side = Rebound(Q.RotateVector(In), Q.RotateVector(Spin));
		TestTrue(TEXT("Changing lanes does not change friction"), Q.RotateVector(Out.Velocity).Equals(Side.Velocity, 1.e-5)
			&& Q.RotateVector(Out.Spin).Equals(Side.Spin, 1.e-4));
	}

	const auto Energy = [](const FVector& V, const FVector& W)
	{
		return V.SizeSquared() + (2. / 3.) * FMath::Square(FlightRadius) * W.SizeSquared();
	};
	FRandomStream Random(273);
	int32 Violations = 0;
	for (int32 I = 0; I < 4096; ++I)
	{
		const FVector V(Random.FRandRange(-30., 30.), Random.FRandRange(-15., 15.), -Random.FRandRange(.1, 11.));
		const FVector W = Random.GetUnitVector() * Random.FRandRange(0., 1200.);
		const FBallState Out = Rebound(V, W);
		Violations += Out.Velocity.Z <= 0. || Energy(Out.Velocity, Out.Spin) > Energy(V, W);
	}
	TestEqual(TEXT("Table never adds kinetic energy"), Violations, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyCornerTest, "Rally.Physics.Corners", TestFlags)
bool FRallyCornerTest::RunTest(const FString&)
{
	// Aim at the places where surfaces meet: the foot of the net, the table's edges and the posts.
	FRandomStream Random(44);
	const double Start = FPlatformTime::Seconds();
	int32 Bad = 0;
	double Fastest = 0.;
	for (int32 I = 0; I < 20000; ++I)
	{
		const FVector Corners[] = { { 0., Random.FRandRange(-0.9, 0.9), 0. }, { -HalfLength, Random.FRandRange(-0.76, 0.76), 0. },
			{ Random.FRandRange(-1.37, 1.37), HalfWidth, -TableThickness }, { 0., NetHalfWidth, NetHeight }, { HalfLength, -HalfWidth, 0. } };
		const FVector Target = Corners[I % 5] + Random.GetUnitVector() * Random.FRandRange(0., 0.03);
		FBallState Ball;
		Ball.Position = Target + Random.GetUnitVector() * Random.FRandRange(0.06, 0.5);
		Ball.Velocity = (Target - Ball.Position).GetSafeNormal() * Random.FRandRange(0.2, 30.);
		Ball.Spin = Random.GetUnitVector() * Random.FRandRange(0., 600.);
		for (int32 Step = 0; Step < 30; ++Step) Advance(Ball, 1. / 60.);
		Fastest = FMath::Max(Fastest, Ball.Velocity.Size());
		Bad += Ball.Position.ContainsNaN() || Ball.Position.Z < FloorZ - 0.05 || Ball.Velocity.Size() > 40.;
	}
	const double Seconds = FPlatformTime::Seconds() - Start;
	AddInfo(FString::Printf(TEXT("20000 corner shots in %.2f s, %d bad, fastest exit %.1f m/s"), Seconds, Bad, Fastest));
	TestEqual(TEXT("Every ball stays in the world"), Bad, 0);
	TestTrue(TEXT("No shot stalls the solver"), Seconds < 20.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyRubberTest, "Rally.Physics.Rubber", TestFlags)
bool FRallyRubberTest::RunTest(const FString&)
{
	FBallState Ball;
	Ball.Velocity = FVector(-4., 0., 0.);
	TestTrue(TEXT("Contact"), StrikeWithRubber(Ball, FVector(1., 0., 0.), FVector(6., 0., 5.)));
	TestTrue(TEXT("Brushing up gives topspin"), Ball.Spin.Y > 100.);
	TestTrue(TEXT("The ball leaves forward and up"), Ball.Velocity.X > 6. && Ball.Velocity.Z > 0.);
	FBallState Leaving;
	Leaving.Velocity = FVector(9., 0., 0.);
	TestFalse(TEXT("No contact when the blade is slower than a departing ball"), StrikeWithRubber(Leaving, FVector(1., 0., 0.), FVector(2., 0., 0.)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyAssistTest, "Rally.Assist.NoCliff", TestFlags)
bool FRallyAssistTest::RunTest(const FString&)
{
	// Overhit in 1% steps from a comfortable drive to five times the pace.
	double Previous = -1., WorstStep = 0., WorstAt = 0.;
	bool bMonotonic = true;
	double FirstOut = 0.;
	for (double Power = 1.; Power <= 5.; Power *= 1.01)
	{
		const double Depth = ProbeShot(AssistShot(Drive(7. * Power, 12., 120.), 1.), 1.).Depth;
		if (Previous >= 0.)
		{
			if (Depth - Previous > WorstStep) { WorstStep = Depth - Previous; WorstAt = Power; }
			if (Depth < Previous - 0.03) bMonotonic = false;
		}
		if (FirstOut == 0. && Depth > HalfLength) FirstOut = Power;
		Previous = Depth;
	}
	AddInfo(FString::Printf(TEXT("Largest change from 1%% more power: %.1f cm at %.2fx. First lands out at %.2fx. At 5x it lands %.1f m past the table"),
		WorstStep * 100., WorstAt, FirstOut, Previous - HalfLength));
	TestTrue(TEXT("1% more power never moves the shot more than 25 cm"), WorstStep < 0.25);
	const double RawDepth = ProbeShot(Drive(35., 12., 120.), 1.).Depth;
	AddInfo(FString::Printf(TEXT("Without any help the 5x shot would land %.1f m past the table"), RawDepth - HalfLength));
	TestTrue(TEXT("Hitting harder never brings the ball back"), bMonotonic);
	TestTrue(TEXT("A huge overhit still misses"), Previous > HalfLength);

	// The same for a face that opens too far, in one degree steps.
	Previous = -1.; WorstStep = 0.;
	for (double Angle = 0.; Angle <= 45.; Angle += 1.)
	{
		const double Depth = ProbeShot(AssistShot(Drive(10., Angle, 80.), 1.), 1.).Depth;
		if (Previous >= 0.) WorstStep = FMath::Max(WorstStep, FMath::Abs(Depth - Previous));
		Previous = Depth;
	}
	AddInfo(FString::Printf(TEXT("Largest change from one degree: %.1f cm. At 45 degrees it lands %.1f m past the table"), WorstStep * 100., Previous - HalfLength));
	TestTrue(TEXT("One degree never moves the shot more than 40 cm"), WorstStep < 0.40);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyLobTest, "Rally.Assist.LobTransition", TestFlags)
bool FRallyLobTest::RunTest(const FString&)
{
	double Step = 0., SpeedStep = 0., WorstPace = 0., WorstAngle = 0.;
	for (double Speed : { 4., 5.8, 7., 8.5, 10., 12. })
	for (double Spin : { -100., 80., 320. })
	{
		FBallState Prev;
		double Last = 0.;
		for (int32 I = 0; I <= 134; ++I)
		{
			const double Elevation = 14. + .5 * I;
			const FBallState Before = Drive(Speed, Elevation, Spin);
			const FBallState After = AssistShot(Before, 1.);
			const FShotProbe P = ProbeShot(After, 1.);
			const FVector Added = After.Spin - Before.Spin;
			TestTrue(TEXT("Help may only dip the ball with a little topspin"),
				Added.Y >= -1.e-6 && Added.Y <= FAssistTuning().DipLimit && FMath::Abs(Added.X) + FMath::Abs(Added.Z) < 1.e-6);
			if (I > 0)
			{
				const double Delta = FMath::Abs(P.Depth - Last);
				if (Delta > Step) { Step = Delta; WorstPace = Speed; WorstAngle = Elevation; }
				const double Change = FVector::Dist(Prev.Velocity, After.Velocity);
				if (Change >= .50 && Change > SpeedStep)
					AddInfo(FString::Printf(TEXT("Lob jump %.2f m/s at %.1f degrees for %.1f m/s and %.0f rad/s, %.2f/%.2f to %.2f/%.2f"),
						Change, Elevation, Speed, Spin, Prev.Velocity.X, Prev.Velocity.Z, After.Velocity.X, After.Velocity.Z));
				SpeedStep = FMath::Max(SpeedStep, Change);
			}
			Prev = After;
			Last = P.Depth;
		}
	}
	AddInfo(FString::Printf(TEXT("Largest half-degree change %.1f cm at %.1f m/s, %.1f degrees. Largest velocity change %.2f m/s"),
		100. * Step, WorstPace, WorstAngle, SpeedStep));
	TestTrue(TEXT("Lifting the racket into a lob keeps the arc continuous"), Step < .25 && SpeedStep < .50);
	FBallState Short = Drive(1.4, 40.);
	Short.Position.Z = -.12;
	const FShotProbe P = ProbeShot(Short, 1.);
	TestTrue(TEXT("A lift that peaks below the playing surface falls short"), !P.bReachesNet && P.Depth < -1.3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyTypicalTest, "Rally.Assist.TypicalSwingsLand", TestFlags)
bool FRallyTypicalTest::RunTest(const FString&)
{
	FRandomStream Random(1712);
	int32 In = 0, Raw = 0, Net = 0, Long = 0, Wide = 0;
	constexpr int32 Count = 400;
	const double Start = FPlatformTime::Seconds();
	for (int32 I = 0; I < Count; ++I)
	{
		FBallState Ball = Drive(Random.FRandRange(4., 12.), Random.FRandRange(-8., 32.), Random.FRandRange(-120., 260.), Random.FRandRange(-28., 28.));
		Ball.Position = FVector(Random.FRandRange(-2.4, -1.4), Random.FRandRange(-0.7, 0.7), Random.FRandRange(0.05, 0.45));
		Raw += LandsIn(Ball);
		const FBallState Helped = AssistShot(Ball, 1.);
		const FShotProbe P = ProbeShot(Helped, 1.);
		if (LandsIn(Helped)) ++In;
		else if (P.NetClearance <= 0.) ++Net;
		else if (P.Depth >= HalfLength) ++Long;
		else ++Wide;
	}
	AddInfo(FString::Printf(TEXT("Rough swings landing in: %d%% without help, %d%% with help. Misses: %d net, %d long, %d wide. %.2f ms per shot"),
		100 * Raw / Count, 100 * In / Count, Net, Long, Wide, 1000. * (FPlatformTime::Seconds() - Start) / Count));
	// These launches ignore the planner that aims every real swing, so they are far worse than anyone's.
	TestTrue(TEXT("At least 70% of careless launches land in"), In >= Count * 70 / 100);

	// The same through the whole model: rough hands on easy balls.
	int32 Hands = 0;
	for (int32 I = 0; I < Count; ++I)
	{
		FSwing Swing;
		Swing.bForehand = Random.FRand() < .5;
		const double Yaw = Random.FRandRange(-.5, .5), Rise = Random.FRandRange(-.3, 1.2), Tilt = Random.FRandRange(-.7, .8);
		Swing.Velocity = FVector(FMath::Cos(Yaw), FMath::Sin(Yaw), Rise).GetSafeNormal() * Random.FRandRange(1.5, 7.);
		Swing.Face = FVector(FMath::Cos(Tilt) * FMath::Cos(Yaw), FMath::Cos(Tilt) * FMath::Sin(Yaw), FMath::Sin(Tilt)) * (Swing.bForehand ? 1. : -1.);
		const FBallState Feed{ FVector(Random.FRandRange(-2.2, -1.4), Random.FRandRange(-.6, .6), Random.FRandRange(.10, .45)),
			FVector(Random.FRandRange(-7., -4.), 0., Random.FRandRange(-1., 1.)), FVector(0., Random.FRandRange(-250., 100.), 0.) };
		const FStrokePath Path = Phone::Plan(Feed, Swing, 1., 0.);
		FBallState Out = Feed;
		Hands += StrikeWithRubber(Out, Path.Contact.Face(Swing.bForehand), Path.Velocity) && LandsIn(AssistShot(Out, 1.));
	}
	AddInfo(FString::Printf(TEXT("Rough hands on easy balls landing in: %d%%"), 100 * Hands / Count));
	TestTrue(TEXT("At least nine in ten easy balls come back, whatever the hand does"), Hands >= Count * 9 / 10);

	// With unlimited help every shot should land, or the solver is choosing bad targets.
	FAssistTuning Full;
	Full.ElevationLimit = Full.HeadingLimit = Full.SpeedLimit = Full.FloorLimit = 100.;
	int32 Solved = 0;
	Random.Initialize(1712);
	for (int32 I = 0; I < Count; ++I)
	{
		FBallState Ball = Drive(Random.FRandRange(4., 12.), Random.FRandRange(-8., 32.), Random.FRandRange(-120., 260.), Random.FRandRange(-28., 28.));
		Ball.Position = FVector(Random.FRandRange(-2.4, -1.4), Random.FRandRange(-0.7, 0.7), Random.FRandRange(0.05, 0.45));
		const FBallState Helped = AssistShot(Ball, 1., Full);
		const FShotProbe P = ProbeShot(Helped, 1.);
		if (LandsIn(Helped)) { ++Solved; continue; }
		if (I - Solved < 6) AddInfo(FString::Printf(TEXT("Unsolved: from %s at %.1f m/s, spin %.0f, net %.2f depth %.2f across %.2f"),
			*Ball.Position.ToCompactString(), Ball.Velocity.Size(), Ball.Spin.Y, P.NetClearance, P.Depth, P.Across));
	}
	AddInfo(FString::Printf(TEXT("Targets that are good shots: %d of %d"), Solved, Count));
	TestTrue(TEXT("At least 97% of chosen targets are good shots"), Solved >= Count * 97 / 100);

	const FBallState Good = Drive(7., 16., 80.);
	const FShotProbe Landing = ProbeShot(Good, 1.);
	AddInfo(FString::Printf(TEXT("Reference drive clears the net by %.0f cm and lands %.2f m deep"), Landing.NetClearance * 100., Landing.Depth));
	if (TestTrue(TEXT("The reference drive is good"), LandsIn(Good)))
	{
		TestTrue(TEXT("A good shot is left alone"), AssistShot(Good, 1.).Velocity.Equals(Good.Velocity, 0.01));
	}
	return true;
}

#endif
