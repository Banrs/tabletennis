#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ScriptedBody.h"
#include "Tests/StepPerson.h"
#include "World/BodyPlay.h"

using namespace Rally;

namespace
{
	constexpr auto TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;

	/** Stands in for the camera and remembers how it was used. */
	struct FFakeState
	{
		int32 Starts = 0, Stops = 0, Asked = 0;
		bool bRunning = false;
		FString Id;
		ECameraState Says = ECameraState::Running;
		TArray<FSeenFrame> Ready;
	};

	class FFakeCamera final : public IBodyCamera
	{
	public:
		explicit FFakeCamera(TSharedRef<FFakeState> InState) : Fake(InState) {}
		virtual void Start(const FString& Id, bool bMayAsk) override { Fake->Id = Id.IsEmpty() ? FString(TEXT("1")) : Id; ++Fake->Starts; Fake->Asked += bMayAsk; Fake->bRunning = true; }
		virtual void Stop() override { Fake->Stops += Fake->bRunning; Fake->bRunning = false; }
		virtual ECameraState State() override { return Fake->bRunning ? Fake->Says : ECameraState::Off; }
		virtual bool Take(FSeenFrame& Frame) override
		{
			if (!Fake->bRunning || Fake->Ready.IsEmpty()) return false;
			Frame = Fake->Ready[0];
			Fake->Ready.RemoveAt(0);
			return true;
		}
		virtual TArray<FCameraName> List() override { return { { TEXT("1"), TEXT("One") }, { TEXT("2"), TEXT("Two") } }; }
		virtual FString Current() const override { return Fake->bRunning ? Fake->Id : FString(); }
		virtual FCameraPace Pace() const override { return {}; }

	private:
		TSharedRef<FFakeState> Fake;
	};

	/** Runs the frames of a game at 60 Hz with made-up people in front of the camera. */
	struct FStage
	{
		TSharedRef<FFakeState> Fake = MakeShared<FFakeState>();
		FBodyPlay Feet{ [this](const FBodyTracker&) { return MakeUnique<FFakeCamera>(Fake); }, false };
		FScriptedView View{ 5 };
		TArray<FScriptedBody> People;
		double Time = 10., NextPicture = 10.;
		TArray<FSeenFrame> OnTheWay;
		int32 Players = 0;
		bool bPaused = false;

		void Frame()
		{
			Time += 1. / 60.;
			if (Time >= NextPicture)
			{
				NextPicture += 1. / 30.;
				OnTheWay.Add(View.Take(Time, People, .08));
			}
			while (OnTheWay.Num() && OnTheWay[0].Ready <= Time)
			{
				if (Fake->bRunning) Fake->Ready.Add(OnTheWay[0]);
				OnTheWay.RemoveAt(0);
			}
			Feet.Update(Time, Players, bPaused);
		}
		void Run(double Seconds) { for (int32 I = 0; I < 60. * Seconds; ++I) Frame(); }
		/** Does what the page asks for. */
		bool Check()
		{
			for (int32 I = 0; I < 60 * 20 && Feet.State() != EBodyState::Ready; ++I)
			{
				const EBodySetup Stage = Feet.Tracker().Setup();
				const double Goal = Stage == EBodySetup::Right ? .45 : Stage == EBodySetup::Left ? -.45 : 0.;
				const double Off = Goal - Shift;
				Shift += FMath::Clamp(Off, -1.2 / 60., 1.2 / 60.);
				for (int32 P = 0; P < People.Num(); ++P) People[P].Side = Homes[P] + Shift;
				Frame();
			}
			return Feet.State() == EBodyState::Ready;
		}
		double Shift = 0.;
		TArray<double> Homes = { 0., 0. };
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStepCameraUseTest, "Rally.Steps.CameraUse", TestFlags)
bool FStepCameraUseTest::RunTest(const FString&)
{
	FStage S;
	S.People.SetNum(1);
	S.Run(1.);
	S.Players = 1;
	S.Run(2.);
	S.Feet.OpenPage();
	S.Run(1.);
	TestEqual(TEXT("Off until the player turns it on, also on its own page and in a match"), S.Fake->Starts, 0);
	S.Players = 0;
	S.Feet.SetOn(true);
	S.Run(.2);
	TestTrue(TEXT("Turning it on starts the camera and may ask"), S.Fake->Starts == 1 && S.Fake->Asked == 1);
	TestTrue(TEXT("The check passes"), S.Check());
	TestEqual(TEXT("The page names the camera"), S.Feet.CameraName().ToString(), FString(TEXT("One")));
	S.Feet.ClosePage();
	S.Run(.1);
	TestFalse(TEXT("Leaving the page without a match stops it"), S.Fake->bRunning);
	TestEqual(TEXT("and says so"), S.Feet.State(), EBodyState::Off);

	S.Players = 1;
	S.Run(1.);
	TestTrue(TEXT("A match starts it without asking"), S.Fake->bRunning && S.Fake->Asked == 1);
	TestTrue(TEXT("The check still counts"), S.Feet.State() == EBodyState::Ready);
	FBodyInput Read;
	for (int32 I = 0; I < 60; ++I) { S.Frame(); Read = S.Feet.At(0, S.Time); }
	TestTrue(TEXT("Steps reach the match"), Read.Weight > .95);

	S.bPaused = true;
	S.Run(5.);
	TestTrue(TEXT("A short pause keeps it"), S.Fake->bRunning);
	S.Run(10.);
	TestFalse(TEXT("A long one stops it"), S.Fake->bRunning);
	S.bPaused = false;
	S.Run(.1);
	TestTrue(TEXT("Playing on starts it again"), S.Fake->bRunning);
	S.Players = 0;
	S.Run(.1);
	TestFalse(TEXT("The title screen stops it"), S.Fake->bRunning);
	TestTrue(TEXT("Nothing is read then"), S.Feet.At(0, S.Time).Weight == 0.);

	S.Players = 1;
	S.Run(.5);
	S.Feet.SetOn(false);
	S.Run(.1);
	TestFalse(TEXT("Turning it off stops it at once"), S.Fake->bRunning);
	TestTrue(TEXT("Footwork is automatic again"), S.Feet.At(0, S.Time).Weight == 0.);

	// Permission was never answered, and the match came first. The page can still ask.
	S.Feet.SetOn(true);
	S.Run(.5);
	const int32 Asked = S.Fake->Asked;
	S.bPaused = true;
	S.Run(.5);
	S.Feet.OpenPage();
	S.Run(.5);
	TestEqual(TEXT("The page asks where the match did not"), S.Fake->Asked, Asked + 1);
	S.Feet.NextCamera(1);
	S.Run(.1);
	TestEqual(TEXT("Another camera"), S.Feet.CameraName().ToString(), FString(TEXT("Two")));
	// A setup for two in the middle of a match for one.
	S.Feet.SetPagePlayers(2);
	S.Run(.1);
	S.Feet.ClosePage();
	S.bPaused = false;
	S.Run(.1);
	TestEqual(TEXT("The match keeps its own number of players"), S.Feet.Tracker().NumPlayers(), 1);
	S.Players = 0;
	S.Feet.SetOn(false);
	S.Run(.1);

	// Each problem has its own words.
	S.Feet.OpenPage();
	S.Feet.SetOn(true);
	S.Players = 0;
	TSet<FString> Said;
	const auto Say = [&](EBodyState Expected)
	{
		FText Title, Detail;
		S.Feet.Say(Title, Detail);
		TestEqual(FString::Printf(TEXT("State for \"%s\""), *Title.ToString()), S.Feet.State(), Expected);
		TestTrue(TEXT("There is something to read"), !Title.IsEmpty() && !Detail.IsEmpty());
		AddInfo(Title.ToString() + TEXT(": ") + Detail.ToString());
		Said.Add(Title.ToString());
	};
	for (const TPair<ECameraState, EBodyState>& Each : { TPair<ECameraState, EBodyState>(ECameraState::Asking, EBodyState::Asking),
		{ ECameraState::Denied, EBodyState::Denied }, { ECameraState::Missing, EBodyState::NoCamera }, { ECameraState::Starting, EBodyState::Starting }, { ECameraState::Stalled, EBodyState::Stalled } })
	{
		S.Fake->Says = Each.Key;
		S.Run(.1);
		Say(Each.Value);
	}
	S.Fake->Says = ECameraState::Running;
	S.People.Reset();
	S.Run(1.);
	Say(EBodyState::View);
	S.View.Camera.Light = .03;
	S.Run(1.);
	Say(EBodyState::View);
	S.View.Camera.Light = .5;
	S.People.SetNum(1);
	S.People[0].Away = .8;
	S.Run(1.);
	Say(EBodyState::View);
	S.People[0].Away = 7.5;
	S.Run(1.);
	Say(EBodyState::View);
	S.People[0].Away = 2.3;
	S.Feet.SetPagePlayers(2);
	S.Run(.3);
	Say(EBodyState::View);
	TestEqual(TEXT("All different"), Said.Num(), 10);

	// Without a match the page keeps the number that was chosen. In one, the match decides.
	S.Feet.ClosePage();
	S.Feet.OpenPage();
	TestEqual(TEXT("Still two to set up"), S.Feet.PagePlayers(), 2);
	S.Feet.ClosePage();
	S.Players = 1;
	S.Run(.1);
	S.Feet.OpenPage();
	TestEqual(TEXT("One in a match for one"), S.Feet.PagePlayers(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStepWholeWayTest, "Rally.Steps.WholeWay", TestFlags)
bool FStepWholeWayTest::RunTest(const FString&)
{
	// From joints in a picture to the character on the court, for one player and for both ends, plain and mirrored.
	for (int32 Count : { 1, 2 })
	for (bool bMirrored : { false, true })
	{
		FStage S;
		S.View.Camera.bMirrored = bMirrored;
		S.People.SetNum(Count);
		if (Count == 2)
		{
			// As they see it, Noa is on the left.
			S.Homes = { -.62, .62 };
			S.People[0].Side = -.62; S.People[1].Side = .62;
			S.People[0].Away = S.People[1].Away = 2.8;
			S.People[0].Shirt = FVector(.4, .6, .4); S.People[1].Shirt = FVector(.6, .4, .6);
		}
		S.Feet.SetPagePlayers(Count);
		S.Feet.OpenPage();
		S.Feet.SetOn(true);
		if (!TestTrue(TEXT("The check passes"), S.Check())) continue;
		TestEqual(TEXT("It finds out whether the picture is mirrored"), S.Feet.Tracker().bMirrored, bMirrored);
		S.Feet.ClosePage();
		S.Players = Count;
		for (int32 P = 0; P < Count; ++P) S.People[P].Side = S.Homes[P];
		S.Run(3.);

		// Waiting between points. Everybody steps right, then left, one after the other.
		FMatch Match(3, Count == 1);
		const auto Wait = [&](int32 Who, double Step, double Seconds = 1.6)
		{
			S.People[Who].Side = S.Homes[Who] + Step;
			for (int32 I = 0; I < 60. * Seconds; ++I)
			{
				S.Frame();
				for (int32 T = 0; T < 4; ++T)
				{
					FPlayerInput Input[2];
					for (int32 P = 0; P < 2; ++P) Input[P].Body = S.Feet.At(P, S.Time - (3 - T) * FMatch::TickSeconds);
					Match.Phase = EPhase::PointOver;
					Match.PhaseTime = 0.;
					Match.Tick(Input[0], Input[1]);
				}
			}
			return Match.Bodies[Who].Position.Y * FMatch::Direction(Who);
		};
		for (int32 Who = 0; Who < Count; ++Who)
		{
			const double Middle = Wait(Who, 0.), Other = Count == 2 ? Match.Bodies[1 - Who].Position.Y : 0.;
			const double Right = Wait(Who, .45);
			const double Moved = Count == 2 ? FMath::Abs(Match.Bodies[1 - Who].Position.Y - Other) : 0.;
			const double Left = Wait(Who, -.45);
			Wait(Who, 0.);
			AddInfo(FString::Printf(TEXT("%d in view%s, player %d: %.2f m to their right after a step right, %.2f m after a step left. The other moved %.0f mm"),
				Count, bMirrored ? TEXT(", mirrored") : TEXT(""), Who + 1, Right - Middle, Left - Middle, 1000. * Moved));
			TestTrue(TEXT("Their right is right on the court"), Right - Middle > .35 && Left - Middle < -.35);
			TestTrue(TEXT("The other player stays"), Moved < .06);
		}
	}
	return true;
}

#endif
