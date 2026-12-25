#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "World/ContactFeedback.h"
#include "World/PaddleInput.h"
#include "World/StrokeTiming.h"

namespace Rally
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FContactFeedbackTest, "Rally.Controls.ContactFeedback",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

	bool FContactFeedbackTest::RunTest(const FString&)
	{
		const auto Block = FContactFeedback::From(4., 1.);
		const auto Drive = FContactFeedback::From(11., 4.);
		const auto Brush = FContactFeedback::From(11., 21.);
		const auto Loop = FContactFeedback::From(11., 12.);
		const auto Smash = FContactFeedback::From(18., 4.);
		TestTrue(TEXT("Block, drive and smash feel progressively heavier"),
			Block.Intensity + .2f < Drive.Intensity && Drive.Intensity + .1f < Smash.Intensity);
		TestTrue(TEXT("Sliding contact softens the tap at the same closing speed"),
			Brush.Intensity < Drive.Intensity && Brush.Sharpness + .45f < Drive.Sharpness);
		TestTrue(TEXT("Typical topspin contains both blade and rubber"),
			Loop.Brush > .2f && Loop.Brush < .6f && Drive.Brush == 0.f && Brush.Brush == 1.f);
		for (int32 Normal = 0; Normal <= 40; ++Normal)
		{
			float Previous = 1.f;
			for (int32 Slide = 0; Slide <= 70; ++Slide)
			{
				const auto Hit = FContactFeedback::From(Normal, Slide);
				if (!(Hit.Intensity > 0.f && Hit.Intensity <= 1.f && Hit.Sharpness >= 0.f && Hit.Sharpness <= Previous))
				{
					AddError(FString::Printf(TEXT("Invalid feel at %d m/s with %d m/s of slip"), Normal, Slide));
					return false;
				}
				Previous = Hit.Sharpness;
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHandsetTest, "Rally.Controls.Phone",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

	bool FHandsetTest::RunTest(const FString&)
	{
		FPhoneInput Phone;
		Phone.Attach(1);
		FPaddleMotionEvent Event;
		Event.Session = 1;
		const float H = FMath::Sqrt(0.5f);
		Event.Sample.Attitude = FVector4f(H, 0.f, 0.f, H);
		FPaddleButtonEvent Tap;
		Tap.Session = 1;
		FPhoneButtons Edges;
		auto Pump = [&](int32 Count, float Acceleration)
		{
			Event.Sample.UserAcceleration.Z = Acceleration;
			for (int32 I = 0; I < Count; ++I)
			{
				Event.Sample.Time += 0.01;
				Event.ArrivalTime = Tap.ArrivalTime = 800. + Event.Sample.Time;
				Phone.Sample(Event, false);
			}
		};

		Phone.Button(Tap, Edges);
		TestFalse(TEXT("No centring without a sample"), Phone.IsReady());
		Pump(20, 0.f);
		Phone.Button(Tap, Edges);
		Phone.Button(Tap, Edges);
		TestTrue(TEXT("Centring cannot toss in the same frame"), Phone.IsReady() && Edges.bCentre && !Edges.bMain);
		Edges = {};
		Phone.Button(Tap, Edges);
		TestTrue(TEXT("A subsequent tap belongs to the match"), Edges.bMain && !Edges.bCentre);
		Pump(10, 2.f);
		const auto First = Phone.Read(Event.ArrivalTime + .013, .016);
		TestTrue(TEXT("The live wire has the same sign as the replay"), First.bSwinging && First.Swing.Velocity.X > 1.3);
		TestTrue(TEXT("Display time does not leak into swing age"), FMath::IsNearlyEqual(First.SwingAgeAtRead,
			Event.Sample.Time - First.Swing.StartTime + .013, 1.e-5));

		Phone.DiscardGesture();
		Pump(5, 2.f);
		TestEqual(TEXT("Pausing mid-stroke consumes the rest of that stroke"), Phone.Read(Event.ArrivalTime, .016).Swing.Id, 0);
		Pump(14, -3.f);
		Pump(18, 2.4f);
		const auto Next = Phone.Read(Event.ArrivalTime, .016);
		TestTrue(TEXT("A fresh swing is immediately usable"), Next.bSwinging && Next.Swing.Id > First.Swing.Id);
		TestFalse(TEXT("Stale inputs cannot strike"), Phone.Read(Event.ArrivalTime + .12, .016).bSwinging);
		TestFalse(TEXT("An outage interrupts a match before the transport times out"), Phone.HasSignal(Event.ArrivalTime + .28));
		Edges = {};
		Tap.Button = EPaddleButton::Pause;
		Phone.Button(Tap, Edges);
		TestTrue(TEXT("Pause is separate from toss"), Edges.bPause && !Edges.bMain);
		Edges = {};
		Phone.Attach(2);
		Pump(1, 0.f);
		Phone.Button(Tap, Edges);
		TestFalse(TEXT("A previous session cannot move or pause a new game"), Phone.HasSignal(Event.ArrivalTime) || Edges.bPause);
		Event.Session = Tap.Session = 2;
		Event.Sample.Time = 0.;
		Pump(5, 0.f);
		TestFalse(TEXT("Reconnecting does not assume the old grip"), Phone.IsReady());
		Tap.Button = EPaddleButton::Recentre;
		Phone.Button(Tap, Edges);
		TestTrue(TEXT("A restarted phone clock calibrates normally"), Phone.IsReady());
		Event.Sample.Time += 0.35;
		Pump(1, 0.f);
		TestFalse(TEXT("A long sensor gap may have changed the reference frame"), Phone.IsReady());
		Phone.Button(Tap, Edges);
		TestTrue(TEXT("A new grip recovers without a new socket"), Phone.IsReady());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPracticeTest, "Rally.Controls.Practice",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

	bool FPracticeTest::RunTest(const FString&)
	{
		FPracticePaddle Practice;
		Practice.Reset(11);
		FPlayerInput Input;
		FPracticeKeys Keys;
		Keys.bMain = true;
		Keys.bBackhand = true;
		Keys.Stroke = FVector(2.6, 0., 0.8);
		Practice.Request(Keys, Input);
		Practice.Request({}, Input);
		TestTrue(TEXT("Stance sees the requested rubber before the first step"), Input.Pose.Face.X < -.48);
		TestTrue(TEXT("A press survives a frame shorter than the simulation step"), Input.bMainPressed);
		for (int32 I = 0; I < 33; ++I) Practice.Advance(Input);
		TestTrue(TEXT("Practice accelerates to contact"), Input.bSwinging && Input.Swing.Velocity.X > 2.5);
		TestFalse(TEXT("A single B press keeps the backhand through contact"), Input.Swing.bForehand);
		Practice.Request(Keys, Input);
		for (int32 I = 0; I < 55; ++I) Practice.Advance(Input);
		TestTrue(TEXT("One committed stroke per action"), Input.Swing.Id == 1 && Input.Swing.bFinished && !Input.bSwinging);
		Practice.Request(Keys, Input);
		for (int32 I = 0; I < 50; ++I) Practice.Advance(Input);
		Keys.bBackhand = Keys.bMain = false;
		Keys.Stroke = FVector(2., 1., -1.);
		Practice.Request(Keys, Input);
		for (int32 I = 0; I < 25; ++I) Practice.Advance(Input);
		TestTrue(TEXT("A late recovery press is kept with its aim and rubber"),
			Input.Swing.Id == 3 && Input.bSwinging && Input.Swing.bForehand && Input.Swing.Velocity.Y > 0. && Input.Swing.Velocity.Z < 0.);
		for (int32 I = 0; I < 42; ++I) Practice.Advance(Input);
		Practice.Request(Keys, Input);
		TestTrue(TEXT("Preparing forehand does not wait for a pose blend"), Input.Pose.Face.X > .48);
		Practice.Cancel();
		Input = {};
		for (int32 I = 0; I < 80; ++I) Practice.Advance(Input);
		TestEqual(TEXT("Pause clears the waiting stroke"), Input.Swing.Id, 0);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPracticeCueTest, "Rally.Controls.KeyboardCues",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

	bool FPracticeCueTest::RunTest(const FString&)
	{
		for (int32 Ticks : {8, 4, 2})
		{
			for (double Pace : {.52, .62, .74})
			{
				const double Frame = Ticks * FMatch::TickSeconds;
				FMatch Game(691);
				Game.SetBallSpeed(Pace);
				FPracticePaddle Keys;
				FPlayerInput Input;
				FRandomStream Random(39);
				double Delay = -1.;
				int32 ServePresses = 0, Served = 0, Presses = 0, Returns = 0;
				bool bPressed = false;
				// Only use the keys named by the prompts. Sample cues once per
				// displayed frame, then run exactly the fixed steps for that frame.
				// A final press can still be in its backswing at the cutoff.
				// Stop adding inputs at 160 s, then play out that stroke and
				// count it under the same contact requirements as every other.
				constexpr int32 End = 240 * 160;
				for (int32 I = 0; I < End + 240; I += Ticks)
				{
					FPracticeKeys Action;
					Action.bMain = I < End && (Game.WaitingForToss() || Game.Phase == EPhase::GameOver);
					const FIntercept& Plan = Game.Bodies[0].Plan;
					const bool bServe = Game.Phase == EPhase::Toss && Game.Server == 0 && Game.Ball.Velocity.Z < 0.;
					const bool bReturn = Game.Phase == EPhase::Rally && Game.Hitter == 1 && !Game.HasLet() && Plan.bValid &&
						Game.Real(Plan.Time) <= FStrokeTiming::CueLead;
					if (!bServe && !bReturn)
					{
						bPressed = false;
						Delay = -1.;
					}
					else if (!bPressed && I < End)
					{
						if (Delay < 0.) Delay = Random.FRandRange(.12, .26);
						else if ((Delay -= Frame) <= 0.)
						{
							bPressed = true;
							Action.Stroke = FVector(2.6, 0., .8);
							if (bServe) ++ServePresses;
							else ++Presses;
						}
					}
					Keys.Request(Action, Input);
					for (int32 J = 0; J < Ticks; ++J)
					{
						Keys.Advance(Input);
						Game.Tick(Input, {});
						Input.bMainPressed = false;
						for (const FMatchEvent& Event : Game.TakeEvents())
						{
							if (Event.Kind != EMatchEvent::Strike || Event.Player != 0) continue;
							if (Game.RallyLength == 1) ++Served;
							else ++Returns;
						}
					}
				}
				AddInfo(FString::Printf(TEXT("%d Hz %.2fx, %d/%d serves and %d/%d returns after the cue"),
					240 / Ticks, Pace, Served, ServePresses, Returns, Presses));
				if (Served != ServePresses)
					AddInfo(FString::Printf(TEXT("Unmatched service, final phase %d at %.3f, pending %d"),
						int32(Game.Phase), Game.PhaseTime, Game.Bodies[0].Meeting.bValid));
				TestTrue(TEXT("Following the toss cue starts play"), ServePresses > 0 && Served == ServePresses);
				TestTrue(TEXT("Following the return cue sustains rallies"), Presses > 25 && Returns > .90 * Presses && Returns <= Presses);
			}
		}
		return true;
	}
}
#endif
