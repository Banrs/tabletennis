#include "PaddleContact.h"
#include "BallPhysics.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace Rally::Tests
{
	using namespace Court;
	constexpr auto PaddleTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBladeSweepTest, "Rally.Physics.PaddleSweep", PaddleTestFlags)
	bool FBladeSweepTest::RunTest(const FString&)
	{
		const FBladePose Static;
		FBladeHit Hit;
		constexpr double Step = 1. / 240.;
		for (double Sign : { -1., 1. })
		{
			const FVector Normal(Sign, 0., 0.);
			const FVector Start = Normal * 0.09;
			TestTrue(TEXT("Crosses both faces in one step"), SweepBlade(Static, Static, Start, -Start, Step, Hit));
			TestTrue(TEXT("First face wins"), Hit.Normal.Equals(Normal, 1.e-6));
			TestEqual(TEXT("Exact impact time"), Hit.Fraction, (0.09 - ContactOffset) / 0.18, 1.e-6);
			TestFalse(TEXT("Already departing"), SweepBlade(Static, Static, ContactOffset * Normal, Start, Step, Hit));
			TestFalse(TEXT("New bat already overlapping cannot steal the ball"),
				SweepBlade(Static, Static, .5 * ContactOffset * Normal, FVector::ZeroVector, Step, Hit));
			TestTrue(TEXT("Closing at a shared tick boundary counts"),
				SweepBlade(Static, Static, ContactOffset * Normal, FVector::ZeroVector, Step, Hit));
			const FVector Miss(0., BladeRadius + BallRadius + 0.001, 0.);
			TestFalse(TEXT("No imaginary hit outside the rim"), SweepBlade(Static, Static, Start + Miss, -Start + Miss, Step, Hit));
			const FVector Edge = Miss - FVector(0., 0.002, 0.);
			TestTrue(TEXT("A one millimetre edge is playable"), SweepBlade(Static, Static, Start + Edge, -Start + Edge, Step, Hit));
			TestTrue(TEXT("Rim normal"), Hit.Normal.Y > 0.9);
			const FBladePose Moving{ Normal * 0.06 };
			TestTrue(TEXT("Paddle overtakes a ball"), SweepBlade(Static, Moving, 0.048 * Normal, 0.052 * Normal, Step, Hit));
			TestTrue(TEXT("Measure rubber speed"), Hit.Velocity.Equals(0.06 / Step * Normal, 1.e-5));
		}
		const FVector Tip(0.04, 0., 0.081);
		const FBladePose Turned{ FVector::ZeroVector, FQuat(FVector::YAxisVector, 0.45) };
		TestTrue(TEXT("Wrist brush with stationary centre"), SweepBlade(Static, Turned, Tip, Tip, Step, Hit));
		TestTrue(TEXT("Angular speed at the contact point"), Hit.Velocity.X > 5.);
		TestFalse(TEXT("Stationary overlap cannot strike"), SweepBlade(Static, Static, Tip * 0.6, Tip * 0.6, Step, Hit));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSurfaceRestTest, "Rally.Physics.RestAndEdges", PaddleTestFlags)
	bool FSurfaceRestTest::RunTest(const FString&)
	{
		FBallState Ball;
		Ball.Position = FVector(0.4, 0.1, BallRadius);
		FBallContacts Contacts;
		Advance(Ball, 10., &Contacts);
		TestEqual(TEXT("No chatter"), Contacts.Num(), 0);
		TestEqual(TEXT("Rest on the table"), Ball.Position.Z, BallRadius, 1.e-5);
		Ball.Position = FVector(0.4, HalfWidth + 0.5 * BallRadius, 0.11);
		Ball.Velocity.Z = -30.;
		Advance(Ball, 0.004, &Contacts);
		if (TestEqual(TEXT("One curved edge"), Contacts.Num(), 1))
		{
			TestEqual(TEXT("Contact normal follows the edge"), Contacts[0].Normal.Y, 0.5, 0.0001);
			TestTrue(TEXT("Fast ball clears the edge"), Ball.Velocity.Y > 1.);
		}
		Ball = {};
		Ball.Position = FVector(0.4, HalfWidth + 0.25, FloorZ + 1.);
		Advance(Ball, 12.);
		TestEqual(TEXT("Loose balls stay on the floor"), Ball.Position.Z, FloorZ + BallRadius, 0.0001);
		return true;
	}
}
#endif
