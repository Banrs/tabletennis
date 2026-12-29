#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Match/Positioning.h"
#include "World/PaddleInput.h"

namespace Rally
{
	namespace
	{
		struct FHandMotion
		{
			FVector GripSpeed;
			double Pitch, WristRate, HalfDuration;
		};

		// The two short touches every test below plays.
		const FHandMotion PushMotion{ { 1.7, 0., -1.3 }, .53, 1.1, .083 };
		const FHandMotion FlickMotion{ { 2.4, 0., 2.6 }, -.11, 10., .069 };

		// Both the hand and wrist start and finish at rest. Differentiate
		// the velocity pulse and integrate its angular velocity. The phone
		// reports acceleration at the grip, never the velocity of the tip.
		void MovePhone(FPaddleMotionEvent& Packet, const FHandMotion& Motion, bool bForehand, double FromPeak)
		{
			const FQuat Home(FVector::XAxisVector, UE_DOUBLE_HALF_PI);
			const double Phase = FMath::Clamp(FromPeak / Motion.HalfDuration, -1., 1.) * UE_DOUBLE_PI;
			const double Rate = -.5 * Motion.WristRate * (1. + FMath::Cos(Phase));
			const double Turn = .5 * Motion.WristRate * Motion.HalfDuration * (Phase + FMath::Sin(Phase)) / UE_DOUBLE_PI;
			const FQuat Rotation = FQuat(FVector::XAxisVector, Motion.Pitch - Turn) *
				FQuat(FVector::ZAxisVector, bForehand ? UE_DOUBLE_PI : 0.) * Home;
			const FVector Accel = Motion.GripSpeed * (-.5 * UE_DOUBLE_PI * FMath::Sin(Phase) / Motion.HalfDuration);
			// At home, reference Y points towards the net and X to the player's right.
			const FVector Device = Rotation.UnrotateVector(FVector(Accel.Y, Accel.X, Accel.Z));
			Packet.Sample.Attitude = FVector4f(Rotation.X, Rotation.Y, Rotation.Z, Rotation.W);
			Packet.Sample.RotationRate = FVector3f(Rotation.UnrotateVector(FVector(Rate, 0., 0.)));
			Packet.Sample.UserAcceleration = FVector3f(-Device / Court::Gravity);
		}

		struct FReturnResult
		{
			bool bIn = false, bForehand = false;
			int32 Swings = 0;
			EStroke Kind = EStroke::Auto;
			double Speed = 0., Spin = 0., FromPeak = 0., Spent = 0.;
		};

		// Set up just the incoming flight. No target stroke, swing event, position
		// override or correction is supplied to the receiver during play.
		FReturnResult PlayFeed(const FBallState& Feed, const FHandMotion& Motion, int32 Player, bool bForehand,
			int32 Steps, double Pace, double Lead, bool bFromDeadline)
		{
			FMatchTuning Rules;
			Rules.BallTimeScale = Pace;
			FMatch Game(113, false, Rules);
			Game.Phase = EPhase::Rally;
			Game.Hitter = 1 - Player;
			Game.RallyLength = 3;
			const double Dir = FMatch::Direction(Player);
			const FVector Frame(Dir, Dir, 1.);
			FPlayerBody& Body = Game.Bodies[Player];
			Body.Position = Body.Destination = Body.Plant = FVector2D(-1.99, -.10) * Dir;
			Game.Ball = { Feed.Position * Frame, Feed.Velocity * Frame, Feed.Spin * Frame };
			Body.Plan = ForecastReturn(Game.Ball, Dir, false, false, Rules.TimingWindow, Pace * FMatch::TickSeconds);
			const double Peak = Game.Real(bFromDeadline ? Body.Plan.Closes : Body.Plan.Time) - Lead;

			FPhoneInput Phone;
			Phone.Attach(1);
			FPaddleMotionEvent Packet;
			Packet.Session = 1;
			MovePhone(Packet, { FVector::ZeroVector, 0., 0., .1 }, false, -1.);
			constexpr double Delay = .015;
			auto Send = [&](int32 N)
			{
				Packet.Sample.Time = 10. + N * .01;
				Packet.ArrivalTime = 40. + N * .01 + Delay;
				Phone.Sample(Packet, false);
			};
			for (int32 I = -65; I < -30; ++I) Send(I);
			FPaddleButtonEvent Centre;
			Centre.Session = 1;
			Centre.Button = EPaddleButton::Recentre;
			Centre.ArrivalTime = Packet.ArrivalTime;
			FPhoneButtons Edges;
			Phone.Button(Centre, Edges);

			FReturnResult Result;
			FPlayerInput Input[2];
			FPlayerInput Latest;
			double Now = 0.;
			int32 Sent = -31;
			for (int32 I = 0; I < 240 * 5 && Game.Phase == EPhase::Rally && !Result.bIn; ++I)
			{
				if (I % Steps == 0)
				{
					Phone.BeginFrame();
					Now = (I + Steps - 1) * FMatch::TickSeconds;
					while ((Sent + 1) * .01 + Delay <= Now)
					{
						++Sent;
						MovePhone(Packet, Motion, bForehand, Sent * .01 - Peak);
						Send(Sent);
					}
					Latest = Phone.Read(40. + Now, Steps * FMatch::TickSeconds);
				}
				Input[Player] = Phone.AtStep(Latest, 40. + Now, Now - I * FMatch::TickSeconds);
				Game.Tick(Input[0], Input[1]);
				for (const auto& Event : Game.TakeEvents())
				{
					if (Event.Kind == EMatchEvent::Strike && Event.Player == Player)
					{
						Result.bForehand = Body.bForehand;
						Result.Kind = Body.Stroke;
						Result.Speed = Game.Ball.Velocity.Size();
						const FVector Axis = FVector::UpVector ^ Game.Ball.Velocity.GetSafeNormal2D();
						Result.Spin = (Game.Ball.Spin | Axis) / UE_DOUBLE_TWO_PI;
						Result.FromPeak = I * FMatch::TickSeconds - Peak;
						Result.Spent = Body.Spent;
					}
					if (Event.Kind == EMatchEvent::TableBounce && Game.Hitter == Player && Dir * Event.Position.X > 0.)
						Result.bIn = true;
				}
			}
			Result.Swings = Input[Player].Swing.Id;
			return Result;
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMotionRangeTest, "Rally.Match.MotionRange",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

	bool FMotionRangeTest::RunTest(const FString&)
	{
		const FHandMotion Smash{ { 8.8, 0., -1.5 }, -.18, 13., .123 };
		const FHandMotion Chop{ { 1.1, 0., -5.3 }, .54, 3., .13 };
		const FHandMotion Block{ { 1.02, 0., .12 }, -.31, .4, .066 };
		for (const double Pace : { .52, .62, .74 })
		for (const int32 Steps : { 2, 4, 8 })
		for (const bool bForehand : { false, true })
		for (const int32 P : { 0, 1 })
		{
			const FVector Start(1.55, bForehand ? .25 : -.17, .20);
			const FBallState High{ Start, { -3., 0., 4.5 }, FVector::ZeroVector };
			const FBallState Short{ Start, { -5., 0., 1.5 }, { 0., 230., 0. } };
			const FBallState Deep{ Start, { -8., 0., 1.5 }, FVector::ZeroVector };
			const FBallState Fast{ Start, { -12., 0., 2. }, { 0., -200., 0. } };
			auto Return = [&](const FBallState& Feed, const FHandMotion& Motion, double Lead, bool bLast = false)
			{
				const FReturnResult R = PlayFeed(Feed, Motion, P, bForehand, Steps, Pace, Lead, bLast);
				// A soft touch waits for the ball. Everything else goes with the hand.
				const double Wait = R.Kind == EStroke::Block || R.Kind == EStroke::Push ? Lead + .11 : 0.;
				if (!R.bIn || R.Swings != 1 || R.bForehand != bForehand || FMath::Abs(R.FromPeak) > FMath::Max(.11, Wait))
					AddError(FString::Printf(TEXT("P%d %dHz pace %.2f grip %s lead %.3f deadline %d wing %d→%d swings %d landed %d Δt %.3f"),
						P, 240 / Steps, Pace, *Motion.GripSpeed.ToString(), Lead, bLast, bForehand, R.bForehand, R.Swings, R.bIn, R.FromPeak));
				return R;
			};
			const FReturnResult Attack = Return(High, Smash, .15);
			TestTrue(TEXT("Attack a rising lob before the cue"), Attack.Kind == EStroke::Smash && Attack.Speed > 16. && Attack.FromPeak < .08);
			for (const bool bLate : { false, true })
			{
				const double Lead = bLate ? .02 : .15;
				const FReturnResult Touch = Return(Short, PushMotion, Lead, bLate);
				const FReturnResult Brush = Return(Short, FlickMotion, Lead, bLate);
				TestTrue(TEXT("Same feed, downward touch keeps cut"), Touch.Spin < -5.);
				if (!bLate) TestTrue(TEXT("Turning up gives a quicker flick"), Brush.Kind == EStroke::Flick && Brush.Speed > Touch.Speed + 1.5);
				TestTrue(TEXT("And more topspin"), Brush.Spin > Touch.Spin + 12.);
				TestTrue(TEXT("Travel with the descent to chop"), Return(Deep, Chop, Lead, bLate).Spin < -10.);
				// By the deadline this one is two metres behind the table. A dead block cannot bring it back.
				if (!bLate) TestTrue(TEXT("Compact block absorbs pace"), Return(Fast, Block, Lead).Kind == EStroke::Block);
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMistimedTest, "Rally.Match.MistimingCostsPace",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
	/** A swing that is over before the ball comes still gets it back, but with what is left of the swing. */
	bool FMistimedTest::RunTest(const FString&)
	{
		const FHandMotion Drive{ { 5.4, 0., 1.9 }, -.15, 6., .11 };
		double Speed[3] = {}, Spin[3] = {}, Spent[3] = {};
		int32 In = 0, Total = 0;
		// On time, early enough that the ball is just taken sooner, and so early that it meets the follow-through.
		for (int32 I = 0; I < 3; ++I)
		for (const double Pace : { 7., 8., 9., 10. })
		for (const bool bForehand : { false, true })
		{
			const FBallState Feed{ { 1.55, bForehand ? .25 : -.17, .25 }, { -Pace, 0., 1.6 }, { 0., -120., 0. } };
			const FReturnResult R = PlayFeed(Feed, Drive, 0, bForehand, 4, FMatchTuning::NormalPace, .04 + .12 * I, false);
			++Total;
			In += R.bIn;
			Speed[I] += R.Speed / 8.;
			Spin[I] += R.Spin / 8.;
			Spent[I] += R.Spent / 8.;
		}
		for (int32 I = 0; I < 3; ++I)
			AddInfo(FString::Printf(TEXT("%.2f s early: %.1f m/s, %.0f rps, %.0f%% of the swing spent"), .04 + .12 * I, Speed[I], Spin[I], 100. * Spent[I]));
		TestTrue(TEXT("Each step early costs pace"), Speed[1] < Speed[0] && Speed[2] < .85 * Speed[0]);
		TestTrue(TEXT("A follow-through cannot spin the ball like the swing"), Spin[2] < .8 * Spin[1]);
		TestTrue(TEXT("It is still a return"), In >= Total - 2);
		TestTrue(TEXT("Only the last one was over too soon"), Spent[0] < .02 && Spent[1] < .02 && Spent[2] > .15);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEndLineReturnTest, "Rally.Match.EndLineReturn",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

	bool FEndLineReturnTest::RunTest(const FString&)
	{
		// The same underspin feed can bounce twice, skim the end line
		// or drop behind the table. Take it as late as the flight permits,
		// including a swing that fits inside a single slow display frame.
		for (double Speed : { 4.9, 5., 5.06, 5.10, 5.18, 5.28, 5.5, 6. })
		for (double Pace : { .52, .62, .74 })
		for (int32 P : { 0, 1 })
		for (bool bForehand : { false, true })
		for (int32 Steps : { 2, 4, 8, 20, 24 })
		for (double Lead : { .01, .047, .15 })
		{
			const FBallState Feed{ { 1.55, bForehand ? .25 : -.17, .20 }, { -Speed, 0., 1.5 }, { 0., 230., 0. } };
			const FReturnResult Cut = PlayFeed(Feed, PushMotion, P, bForehand, Steps, Pace, Lead, true);
			const FReturnResult Lift = PlayFeed(Feed, FlickMotion, P, bForehand, Steps, Pace, Lead, true);
			if (!Cut.bIn || !Lift.bIn || Cut.Swings != 1 || Lift.Swings != 1 || (Lead > .03 && Lift.Speed <= Cut.Speed) ||
				Cut.Spin >= 0. || Lift.Spin <= Cut.Spin + 8. || Lift.bForehand != bForehand || Cut.bForehand != bForehand)
				AddError(FString::Printf(TEXT("P%d %dHz pace %.2f feed %.2f wing %d lead %.3f cut %d %.2f m/s %.1f rps, lift %d %.2f m/s %.1f rps"),
					P, 240 / Steps, Pace, Speed, bForehand, Lead, Cut.bIn, Cut.Speed, Cut.Spin, Lift.bIn, Lift.Speed, Lift.Spin));
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShortReturnTest, "Rally.Match.ShortReturn",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

	bool FShortReturnTest::RunTest(const FString&)
	{
		// Start after the bounce on the server's side. Change both how
		// near the net the ball crosses and how much it runs on after
		// it bounces. Keep the same two phone motions for the whole test.
		for (double Speed : { 1.4, 1.47, 1.6, 1.95, 2.08, 2.22, 2.65 })
		for (double Pace : { .52, .62, .74 })
		for (bool bForehand : { false, true })
		{
			const double Side = bForehand ? .17 : -.15;
			const FBallState Feed = Speed < 1.8
				? FBallState{ { .17, Side, .033 }, { -Speed, 0., 2.05 }, { 0., 90., 0. } }
				: FBallState{ { .36, Side, .032 }, { -Speed, 0., 2.1 }, { 0., 200., 0. } };
			const FIntercept Cue = ForecastReturn(Feed, 1., false, false, .2, Pace * FMatch::TickSeconds);
			TestTrue(TEXT("The ready pose gives room on both sides of the cue"),
				Cue.bValid && Cue.Time > Cue.Opens + .10 * Pace && Cue.Time < Cue.Closes - .10 * Pace);
			for (int32 P : { 0, 1 })
			for (int32 Steps : { 2, 4, 8 })
			for (double Lead : { .30, .187, .05, .01 })
			{
				const FReturnResult Touch = PlayFeed(Feed, PushMotion, P, bForehand, Steps, Pace, Lead, true);
				const FReturnResult Brush = PlayFeed(Feed, FlickMotion, P, bForehand, Steps, Pace, Lead, true);
				// The push waits for the ball. The flick goes with the hand.
				auto Made = [&](const FReturnResult& Shot, double Wait)
				{
					return Shot.bIn && Shot.bForehand == bForehand && Shot.Swings == 1 && FMath::Abs(Shot.FromPeak) < .10 + Wait;
				};
				// A swing caught in its first instant has not become anything yet, so only its direction shows.
				const bool bWhole = Lead > .03;
				if (!Made(Touch, Lead) || !Made(Brush, 0.) || (bWhole && (Touch.Kind != EStroke::Push || Brush.Kind != EStroke::Flick)) ||
					Brush.Spin < Touch.Spin + (bWhole ? 12. : 8.) || (bWhole && Brush.Speed < Touch.Speed + 1.))
				{
					AddError(FString::Printf(TEXT("P%d %dHz pace %.2f feed %.2f wing %d lead %.3f, push %d %.2f m/s %.1f rps, flick %d %.2f m/s %.1f rps"),
						P, 240 / Steps, Pace, Speed, bForehand, Lead, Touch.bIn, Touch.Speed, Touch.Spin, Brush.bIn, Brush.Speed, Brush.Spin));
				}
			}
		}
		return true;
	}
}

#endif
