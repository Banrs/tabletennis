#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Match/Match.h"
#include "Match/Positioning.h"
#include "World/PaddleInput.h"

namespace Rally
{
	namespace
	{
		struct FReceipt
		{
			FVector Toss, Serve, Strike, Launch, Spin;
			FVector2D Feet;
			double Retreat = 0., Time = 0., ArrivingZ = 0., SpinIn = 0.;
			bool bIn = false, bCut = false, bOpening = false, bLeaves = false;
			EStroke Kind = EStroke::Auto;
		};

		// Run on the real input envelope and match clock. Do not move a
		// bat, reposition an athlete or alter a ball within a live point.
		FReceipt Receive(const FVector& Service, double Drop, double Set, EStroke Kind, double When,
			double Depth = 0., double Draw = 0., bool bForehand = true, double Pace = .62, int32 Steps = 4)
		{
			FMatch Game(641, false);
			Game.SetBallSpeed(Pace);
			FPracticePaddle Keys;
			FPlayerInput A, B;
			FReceipt R{};
			bool bTriggered = false;
			for (int32 I = 0; I < 240 * 6; ++I)
			{
				A.Depth = Set;
				A.bMainPressed = I == 120;
				if (Game.Phase == EPhase::Toss && Game.PhaseTime >= FMatch::TossLead + Game.Real(Drop) - .112)
				{
					A.Swing.Id = 1;
					A.Swing.Velocity = Service;
					A.Swing.bFinished = true;
				}
				const FPlayerBody& Body = Game.Bodies[1];
				const FIntercept& Plan = Body.Plan;
				if (I % Steps == 0)
				{
					FPracticeKeys Action;
					Action.bBackhand = !bForehand;
					Action.Depth = Depth;
					if (Plan.bValid && !bTriggered && Game.Real(Plan.Time) <= When)
					{
						Action.Stroke = StrokeMotion(Kind, 0., 1.);
						Action.Intent = Kind;
						bTriggered = true;
					}
					Keys.Request(Action, B);
					if (Plan.bValid && Draw > 0.)
					{
						B.Pose.bTracked = true;
						B.Pose.Draw = .75;
						B.Pose.Offset.X = Game.PhaseTime < Draw ? -.08 : 0.;
					}
				}
				if (Plan.bValid)
				{
					R.bLeaves = Plan.bLeavesTable;
					R.bCut = Plan.bUnderspin;
					R.Retreat = FMath::Max(R.Retreat, Body.SetBack);
				}
				Keys.Advance(B);
				const FBallState Before = Game.Ball;
				Game.Tick(A, B);
				for (const FMatchEvent& E : Game.TakeEvents())
				{
					if (E.Kind == EMatchEvent::Toss) R.Toss = E.Position;
					if (E.Kind == EMatchEvent::Strike && E.Player == 0) R.Serve = E.Position;
					if (E.Kind == EMatchEvent::Strike && E.Player == 1)
					{
						R.Feet = Body.Position;
						R.Strike = E.Position;
						R.Kind = Body.Stroke;
						R.bOpening = Body.bOpening;
						R.Launch = Game.Ball.Velocity;
						R.Spin = Game.Ball.Spin;
						R.SpinIn = Before.Spin.Y;
						R.ArrivingZ = Before.Velocity.Z;
						R.Time = I * FMatch::TickSeconds;
					}
					if (E.Kind == EMatchEvent::TableBounce && Game.Hitter == 1 && E.Position.X < 0.) R.bIn = true;
				}
				if (Game.Phase == EPhase::PointOver || R.bIn) break;
			}
			return R;
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSideBounceTest, "Rally.Match.ShortLob",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

	bool FSideBounceTest::RunTest(const FString&)
	{
		// This lob rebounds toward the net and spins over the sideline.
		// A hit from behind the baseline would require a 1.2 m reach.
		for (double Dir : { -1., 1. })
		{
			const FBallState Lob{ FVector(2.0596 * Dir, -.50844 * Dir, .35642),
				FVector(-3.318 * Dir, .018 * Dir, 5.934), FVector(-256.44 * Dir, 199.40 * Dir, -106.72) };
			const FIntercept Plan = ForecastReturn(Lob, Dir, false, false, .2);
			TestTrue(TEXT("Read the kick and move around the corner"), Plan.bValid && Plan.bFromSide &&
				Plan.Position.Y * Dir > Court::HalfWidth + .15 && Plan.Position.X * Dir < 0.);
			TestTrue(TEXT("The corner approach leaves enough time to plant"), Plan.Time > 1. &&
				Plan.Opens < Plan.Time && Plan.Closes >= Plan.Time);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReturnWindowTest, "Rally.Match.ReturnWindow",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

	bool FReturnWindowTest::RunTest(const FString&)
	{
		const FVector Fast(2.87, 0., .23);
		for (double Dir : { -1., 1. })
		{
			TestTrue(TEXT("Both sides allow a step around a wide bounce only with clearance"),
				NearestStance(Dir * Court::HalfWidth) >= Court::HalfLength + .24 &&
				NearestStance(Dir * 1.65) <= .95);
		}
		const auto Report = [&](const TCHAR* Name, const FReceipt& R)
		{
			AddInfo(FString::Printf(TEXT("%s service x%.2f z%.2f, meeting at %.3fs x%.2f z%.2f, vz%.2f feet x%.2f load %.2f, spin %.1f -> %.1f rps, out %.2f/%.2f, in %d"),
				Name, R.Serve.X, R.Serve.Z, R.Time, R.Strike.X, R.Strike.Z, R.ArrivingZ, R.Feet.X, R.Retreat,
				R.SpinIn / UE_DOUBLE_TWO_PI, -R.Spin.Y / UE_DOUBLE_TWO_PI, -R.Launch.X, R.Launch.Z, R.bIn));
		};
		for (const double Rate : { .52, .62, .74 })
		{
			for (int32 Step : { 8, 4, 2 })
			{
				const auto Early = Receive(Fast, .492, 0., EStroke::Drive, .219, 0., 0., true, Rate, Step);
				const auto Late = Receive(Fast, .492, 0., EStroke::Drive, .012, 0., 0., true, Rate, Step);
				Report(TEXT("early"), Early);
				Report(TEXT("late"), Late);
				TestTrue(TEXT("The same feed can be taken early and late"), Early.Time > 0. && Late.Time > Early.Time + .072);
				TestTrue(TEXT("Waiting changes contact depth and stance"), Late.Strike.X > Early.Strike.X + .20 && Late.Feet.X > Early.Feet.X + .08);
				TestTrue(TEXT("Contact follows the bounce"), Early.ArrivingZ > Late.ArrivingZ + .20);
			}
		}
		const auto Quiet = Receive(Fast, .492, 0., EStroke::Drive, .130, 0., .025);
		const auto Loaded = Receive(Fast, .492, 0., EStroke::Drive, .130, 0., .54);
		Report(TEXT("wrist"), Quiet);
		Report(TEXT("loaded"), Loaded);
		TestTrue(TEXT("Brief motion cannot start a retreat"), Quiet.Retreat == 0.);
		TestTrue(TEXT("A sustained backswing creates space"), Loaded.Retreat > .65 && Loaded.Feet.X > Quiet.Feet.X + .06);

		const auto Quick = Receive({3.5, 0., .18}, .522, 1., EStroke::Drive, .12);
		const auto Short = Receive({1.86, 0., -1.08}, .463, -1., EStroke::Loop, .128);
		Report(TEXT("fast"), Quick);
		Report(TEXT("short"), Short);
		TestTrue(TEXT("A fast setup contacts lower and farther behind the end"), Quick.Serve.Z > .03 && Quick.Serve.Z + .045 < Short.Serve.Z &&
			Short.Serve.X < -Court::HalfLength && Quick.Serve.X < Short.Serve.X - .12);
		TestTrue(TEXT("Both tosses remain vertical"), (Quick.Toss - Quick.Serve).Size2D() < .001 && (Short.Toss - Short.Serve).Size2D() < .001);
		TestTrue(TEXT("A short cut accepts a lifting receive"), Short.bCut && !Short.bLeaves && Short.bIn && Short.Spin.Y < -95.);
		for (const bool bFH : { true, false })
		{
			for (double Power : { 2.85, 3.44, 4.1 })
			{
				const auto Open = Receive({Power, .10, -1.12}, .494, .53, EStroke::Loop, .042, .65, 0., bFH);
				Report(TEXT("open"), Open);
				TestTrue(TEXT("Loop a long backspin serve from both wings"), Open.bCut && Open.bLeaves && Open.bOpening && Open.bIn &&
					Open.Kind == EStroke::Loop && Open.Strike.X > Court::HalfLength && Open.Spin.Y < -235. && Open.Launch.Z > 1.2);
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOpenTimingTest, "Rally.Match.OpeningTiming",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

	bool FOpenTimingTest::RunTest(const FString&)
	{
		// Same long cut on both wings, varying the point in the cue when
		// the key goes down. The feet must also follow a late receive.
		for (bool bFH : { false, true })
		for (double Depth : { 0., .88 })
		{
			FReceipt First{}, Last{};
			for (double When : { .245, .180, .115, .055, .0, -.046 })
			{
				const auto R = Receive({3.44, .1, -1.12}, .494, .53, EStroke::Loop, When, Depth, 0., bFH);
				if (First.Time == 0.) First = R;
				Last = R;
				AddInfo(FString::Printf(TEXT("Loop %s %.1f at %+.3f, x%.2f z%.3f feet %.2f spin %.1f landed %d"),
					bFH ? TEXT("FH") : TEXT("BH"), Depth, When, R.Strike.X, R.Strike.Z, R.Feet.X, -R.Spin.Y / UE_DOUBLE_TWO_PI, R.bIn));
				TestTrue(TEXT("The low opener remains available through the cue"), R.bOpening && R.bIn && R.Spin.Y < -230.);
			}
			TestTrue(TEXT("Waiting for the falling cut changes the contact"),
				Last.Time > First.Time + .11 && Last.Strike.X > First.Strike.X + .28 &&
				Last.Feet.X > First.Feet.X + .08 && Last.ArrivingZ < First.ArrivingZ);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPhoneOpenTest, "Rally.Match.PhoneOpening",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

	bool FPhoneOpenTest::RunTest(const FString&)
	{
		// Replay a drop, pause and steep brush as unprocessed 100 Hz packets.
		// No key commands, prescribed shot, modified ball or forced depth.
		for (const int32 Steps : { 8, 4, 2 })
		for (const bool bForehand : { true, false })
		for (const double Start : { .36, .31, .27 })
		{
			FMatchTuning Settings;
			Settings.bBackspinPractice = true;
			FMatch Game(452 + Steps, true, Settings);
			FPhoneInput Phone;
			Phone.Attach(1);
			FPaddleMotionEvent Packet;
			Packet.Session = 1;
			const float H = FMath::Sqrt(.5f);
			Packet.Sample.Attitude = FVector4f(H, 0.f, 0.f, H);
			auto Sample = [&](float Forward, float Up)
			{
				Packet.Sample.UserAcceleration = FVector3f(0.f, -Up, Forward);
				Packet.Sample.Time += .01;
				Packet.ArrivalTime = 32. + Packet.Sample.Time;
				Phone.Sample(Packet, false);
			};
			for (int I = 0; I < 30; ++I) Sample(0.f, 0.f);
			FPhoneButtons Buttons;
			FPaddleButtonEvent Centre;
			Centre.Session = 1;
			Centre.ArrivalTime = Packet.ArrivalTime;
			Phone.Button(Centre, Buttons);
			TestTrue(TEXT("Phone calibrated in ready stance"), Phone.IsReady());
			// Roll over to the opposing rubber about a vertical axis.
			if (bForehand) Packet.Sample.Attitude = FVector4f(0.f, H, H, 0.f);
			const float Wing = bForehand ? -1.f : 1.f;
			FPlayerInput Hand;
			double Begin = -1., SetBack = 0., Contact = 0., Height = 0.;
			bool bLift = false, bEarly = false;
			for (int32 Tick = 0; Tick < 6 * 240 && Game.Phase != EPhase::PointOver; ++Tick)
			{
				const FPlayerBody& Body = Game.Bodies[0];
				const double Time = .30 + Tick * FMatch::TickSeconds;
				if (Tick % Steps == 0)
				{
					if (Begin < 0. && Body.Plan.bValid && Game.Real(Body.Plan.Time) <= Start) Begin = Time;
					while (Packet.Sample.Time + .01 <= Time + 1.e-7)
					{
						const double Phase = Begin < 0. ? -1. : Packet.Sample.Time + .01 - Begin;
						if (Phase < 0. || Phase >= .38) Sample(0.f, 0.f);
						else if (Phase < .14) Sample(-1.14f * Wing, -1.57f);
						else if (Phase < .22) Sample(0.f, 0.f);
						else Sample(1.33f * Wing, 3.28f);
					}
					Hand = Phone.Read(32. + Time, Steps * FMatch::TickSeconds);
					bEarly |= Hand.Swing.Id && (Begin < 0. || Time - Begin < .22);
				}
				Game.Tick(Hand, {});
				SetBack = FMath::Max(SetBack, Body.SetBack);
				for (const auto& E : Game.TakeEvents())
				{
					if (E.Kind != EMatchEvent::Strike || E.Player != 0) continue;
					bLift = Body.bOpening && Body.Stroke == EStroke::Loop && Body.bForehand == bForehand;
					Contact = -E.Position.X;
					Height = E.Position.Z;
				}
			}
			AddInfo(FString::Printf(TEXT("Phone %dHz %s start %.2f step %.2f x%.2f z%.2f peak %.2f %.2f lift %d %.1f rps result %d"),
				240 / Steps, bForehand ? TEXT("FH") : TEXT("BH"), Start, SetBack, Contact, Height, Hand.Swing.Velocity.X,
				Hand.Swing.Velocity.Z, bLift, Game.ReturnSpin, Game.Score[0]));
			TestTrue(TEXT("A low draw creates space without triggering a return"), !bEarly && SetBack > .18);
			TestTrue(TEXT("The upward phone swing opens off the end"), bLift && Contact > Court::HalfLength);
			TestTrue(TEXT("A gentle brush still turns the cut round and lands"), Hand.Swing.Id == 1 && Game.Score[0] == 1 && Game.ReturnSpin > 15.);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBackspinPracticeTest, "Rally.Match.BackspinPractice",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

	bool FBackspinPracticeTest::RunTest(const FString&)
	{
		for (const int32 Steps : { 8, 4, 2 })
		{
			FMatchTuning Settings;
			Settings.bBackspinPractice = true;
			Settings.BallTimeScale = Steps == 8 ? .52 : Steps == 4 ? .62 : .74;
			FMatch Game(930 + Steps, true, Settings);
			FPlayerInput Hand;
			FPracticePaddle Keys;
			int32 Fed = 0, Long = 0, Lifted = 0, Heavy = 0, Forehands = 0;
			bool bPlayed = false;
			for (int32 Tick = 0; Tick < 240 * 130 && Game.Score[0] + Game.Score[1] < 20; ++Tick)
			{
				const auto& Plan = Game.Bodies[0].Plan;
				if (Tick % Steps == 0)
				{
					FPracticeKeys Action;
					Action.bBackhand = Fed % 2 == 0;
					Action.Depth = .90;
					if (Plan.bValid && Game.Real(Plan.Time) < .065 && !bPlayed)
					{
						Action.Intent = EStroke::Loop;
						Action.Stroke = StrokeMotion(EStroke::Loop, 0., 1.);
						bPlayed = true;
					}
					Keys.Request(Action, Hand);
				}
				Keys.Advance(Hand);
				Game.Tick(Hand, {});
				for (const auto& Event : Game.TakeEvents())
				{
					if (Event.Kind != EMatchEvent::Strike) continue;
					if (Event.Player == 1)
					{
						bPlayed = false;
						++Fed;
						Long += Plan.bUnderspin && Plan.bLeavesTable;
					}
					else
					{
						const auto& Body = Game.Bodies[0];
						Forehands += Body.bForehand;
						Lifted += Body.bOpening && Body.StrikePoint.X < -Court::HalfLength;
						Heavy += Game.ReturnSpin > 40.;
					}
				}
			}
			AddInfo(FString::Printf(TEXT("%d Hz practice, %d cuts, %d long, %d openings (%d FH), %d heavy, %d landed"),
				240 / Steps, Fed, Long, Lifted, Forehands, Heavy, Game.Score[0]));
			TestTrue(TEXT("Training keeps feeding long cuts beyond a normal game"), Fed == 20 && Long == Fed && Game.Server == 1);
			TestTrue(TEXT("Load both wings and brush through the end line"), Lifted == 20 && Forehands == 10);
			TestTrue(TEXT("The keyboard opener lifts each feed in"), Heavy == 20 && Game.Score[0] == 20 && !Game.IsGamePointWon());
		}
		return true;
	}
}
#endif
