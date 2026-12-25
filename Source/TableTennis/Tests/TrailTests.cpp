#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "World/FlightTrail.h"

namespace Rally
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTrailTest, "Rally.Flight.Trail",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

	bool FTrailTest::RunTest(const FString&)
	{
		const auto Look = [](const FVector& Flight, const FVector& Spin)
		{
			return FFlightTrail::From({ FVector::ZeroVector, Flight, Spin });
		};
		for (double Dir : { 1., -1. })
		{
			const FVector V(9. * Dir, 0., 1.);
			const auto Top = Look(V, { 0., 350. * Dir, 0. }), Cut = Look(V, { 0., -350. * Dir, 0. }), Flat = Look(V, {});
			TestTrue(TEXT("Topspin, backspin and no spin read the same from both ends"), Top.Tint == SpinColour(ESpin::Top) &&
				Cut.Tint == SpinColour(ESpin::Back) && Flat.Tint == SpinColour(ESpin::Flat));
			for (double Turn : { 1., -1. })
			{
				TestTrue(TEXT("Sidespin has its own colour, whichever way it curls"), Look(V, { 0., 90. * Dir, 260. * Turn }).Tint == SpinColour(ESpin::Side));
				TestTrue(TEXT("A loop with some sidespin is still a loop"), Look(V, { 0., 260. * Dir, 90. * Turn }).Tint == SpinColour(ESpin::Top));
			}
			// One solid colour for each kind, however much it spins or how hard it was hit.
			TestTrue(TEXT("Heavier spin does not change the colour"), Look(V, { 0., 1.1 * LeastSpin * Dir, 0. }).Tint == Look(3. * V, { 0., 1100. * Dir, 0. }).Tint);
			TestTrue(TEXT("A touch of spin still counts as flat"), Look(V, { 0., .9 * LeastSpin * Dir, 0. }).Tint == Flat.Tint);
		}
		const auto Smash = Look({ 24., 0., -1. }, {}), Drive = Look({ 10., 0., 1. }, {}), Touch = Look({ 4., 0., 2. }, {});
		TestTrue(TEXT("A harder hit is wider"), Smash.Width > Drive.Width && Smash.Width <= 1.);
		TestTrue(TEXT("So is a ball with more spin at the same speed"), Look({ 10., 0., 1. }, { 0., 600., 0. }).Width > Drive.Width + .02);
		TestTrue(TEXT("Every colour is as see-through as the others at the ball"), Smash.Colour(1.).A == Drive.Colour(1.).A && FMath::Abs(Drive.Colour(1.).A / 255. - FFlightTrail::Cover) < .01);
		// Full width, then a round end. Only a soft touch breaks into dots.
		const auto Whole = Drive.Section(0., 0.);
		double LastRadius = Whole.Radius, LastFall = 0.;
		for (double T = .02; T < .995; T += .02)
		{
			const double Radius = Drive.Section(T, 0.).Radius, Fall = LastRadius - Radius;
			TestTrue(TEXT("The side only ever curves inward, like a capsule"), Fall >= LastFall - 1.e-9);
			LastRadius = Radius;
			LastFall = Fall;
		}
		TestTrue(TEXT("It closes"), Drive.Section(1., 0.).Radius < 1.e-6);
		TestTrue(TEXT("The first half is full width"), Drive.Section(.5, 0.).Radius == Whole.Radius && Drive.Section(.5, 0.).Opacity == Whole.Opacity);
		TestTrue(TEXT("A smash with backspin left over is flat, a chop is not"), Look({ 30., 0., -3. }, { 0., -214., 0. }).Tint == SpinColour(ESpin::Flat) &&
			Look({ 10., 0., 1. }, { 0., -214., 0. }).Tint == SpinColour(ESpin::Back));
		const double Gap = .5 * FFlightTrail::DotGap;
		TestTrue(TEXT("A real stroke is one unbroken ribbon"), Drive.Soft == 0. &&
			Drive.Section(.1, Gap).Radius == Drive.Section(.1, 0.).Radius && Drive.Section(.3, Gap).Opacity == Drive.Section(.3, 0.).Opacity);
		TestTrue(TEXT("A soft touch is a row of dots"), Touch.Soft == 1. &&
			Touch.Section(.3, Gap).Opacity < .01 && Touch.Section(.3, 2. * Gap).Opacity > .5);
		for (const FFlightTrail& Any : { Smash, Drive, Touch })
			TestTrue(TEXT("Every tail closes, with a little colour left so that its round end shows"), Any.Section(1., 0.).Radius == 0. &&
				Any.Section(1., 0.).Opacity > .1 && Any.Section(1., 0.).Opacity < .5 * Any.Section(0., 0.).Opacity);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTrailHistoryTest, "Rally.Flight.TrailHistory",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

	bool FTrailHistoryTest::RunTest(const FString&)
	{
		TestTrue(TEXT("The ring of positions covers the whole ribbon for all but the slowest ball"), 3. * FFlightHistory::Capacity / 240. > FFlightTrail::Length);
		FFlightHistory Trail;
		for (double Dir : { 1., -1. })
		{
			FBallState Ball{ { -Dir * .3, 0., .13 }, { Dir * 4., 0., -1. }, { 0., -Dir * 80., 0. } };
			Trail.Record(Ball);
			const FFlightTrail Launch = Trail.Look();
			bool bBounced = false;
			for (int32 I = 0; I < 3 * FFlightHistory::Capacity; ++I)
			{
				const FVector Last = Ball.Position;
				const double Fall = Ball.Velocity.Z;
				Advance(Ball, .62 / 240.);
				Trail.Record(Ball);
				bBounced |= Fall < 0. && Ball.Velocity.Z > 0.;
				if (Trail.At(0) != Ball.Position || Trail.At(1) != Last || Trail.Look().Tint != Launch.Tint || Trail.Look().Width != Launch.Width)
				{
					AddError(TEXT("The trail changed colour, width or order during a single flight"));
					return false;
				}
			}
			TestTrue(TEXT("Exercise a bounce and wrap the history"), bBounced && Trail.Num() == FFlightHistory::Capacity);
			Trail.Reset();
			Trail.Record({ {}, { -Dir * 19., 0., 0. }, { 0., -Dir * 280., 0. } });
			TestTrue(TEXT("The next hit starts a new ribbon with its own look"), Trail.Num() == 1 && Trail.Look().Tint != Launch.Tint);
			Trail.Reset();
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FContactRingTest, "Rally.Flight.ContactRing",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

	bool FContactRingTest::RunTest(const FString&)
	{
		const auto Hit = [](double Speed) { return FContactRing::From({}, FVector::ForwardVector, { {}, { Speed, 0., 0. }, {} }); };
		double Size = 0.;
		for (double Speed = 2.; Speed <= 30.; Speed += 2.)
		{
			FContactRing Ring = Hit(Speed);
			double Last = 0.;
			for (; Ring.IsLive(); Ring.Age += 1. / 120.)
			{
				const FVector Shape = Ring.Shape();
				TestTrue(TEXT("The ring only ever opens"), Shape.X >= Last && Shape.Y < Shape.X && Shape.Z >= 0. && Shape.Z <= 1.);
				Last = Shape.X;
			}
			TestTrue(TEXT("A harder hit never makes a smaller ring"), Last >= Size);
			Size = Last;
		}
		TestTrue(TEXT("A smash is several times a touch"), Size > 3. * .085);
		TestFalse(TEXT("Nothing is drawn before the first hit"), FContactRing().IsLive());
		TestTrue(TEXT("A bounce is quieter than the hit that sent it"), FContactRing::Bounce({}, 20.).Shape().X <= Hit(20.).Shape().X && FContactRing::Bounce({}, 20.).Power < Hit(20.).Power);
		return true;
	}
}

#endif
