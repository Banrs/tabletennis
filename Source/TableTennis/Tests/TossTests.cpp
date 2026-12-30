#include "Tests/TestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Match/Match.h"

using namespace Rally;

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

#endif
