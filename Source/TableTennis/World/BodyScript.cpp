#include "World/BodyPlay.h"

#if !UE_BUILD_SHIPPING

#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"
#include "ScriptedBody.h"
#include "World/RallyCourt.h"

static TAutoConsoleVariable<int32> CVarCameraScript(TEXT("Rally.CameraScript"), 0,
	TEXT("Testing only, before the camera is first used. Made-up people instead of the camera. 1 one, 2 two, 3 denied, 4 no camera, 5 dark, 6 nobody, 7 too close, 8 in view on and off, 9 stands a step to the right."));

static FAutoConsoleCommandWithWorldAndArgs UseScript(TEXT("Rally.StepCamera"), TEXT("Testing only, with Rally.CameraScript. Turns the step camera on or off without the menu. 1 on, 0 off."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Arguments, UWorld* World)
	{
		const ARallyCourt* Court = Cast<ARallyCourt>(UGameplayStatics::GetActorOfClass(World, ARallyCourt::StaticClass()));
		if (Court && Court->GetSteps() && Rally::FBodyPlay::IsScripted()) Court->GetSteps()->SetOn(Arguments.Num() && FCString::Atoi(*Arguments[0]) > 0);
	}));

namespace Rally
{
	namespace
	{
		/** Follows the check, then steps from side to side. */
		class FScriptedSource final : public IBodyCamera
		{
		public:
			FScriptedSource(const FBodyTracker& InTracker, int32 InMode) : Tracker(InTracker), Mode(InMode) {}

			virtual void Start(const FString&, bool) override { bOpen = true; Opened = FPlatformTime::Seconds(); }
			virtual void Stop() override { bOpen = false; }
			virtual ECameraState State() override
			{
				if (!bOpen) return ECameraState::Off;
				if (Mode == 3) return ECameraState::Denied;
				if (Mode == 4) return ECameraState::Missing;
				return FPlatformTime::Seconds() - Opened < .5 ? ECameraState::Starting : ECameraState::Running;
			}
			virtual bool Take(FSeenFrame& Frame) override
			{
				const double Now = FPlatformTime::Seconds();
				if (State() != ECameraState::Running || Now - Last < 1. / 30.) return false;
				const double Seconds = Last > 0. ? FMath::Min(Now - Last, .1) : 0.;
				Last = Now;
				FScriptedBody People[2];
				const EBodySetup Stage = Tracker.Setup();
				const double Goal = Stage == EBodySetup::Right ? .45 : Stage == EBodySetup::Left ? -.45 : Stage != EBodySetup::Done ? 0. : Mode == 9 ? .45 : .45 * FMath::Sin(1.3 * Now);
				Side += FMath::Clamp(Goal - Side, -1.2 * Seconds, 1.2 * Seconds);
				const bool bPair = Mode == 2 && Tracker.NumPlayers() == 2;
				for (int32 P = 0; P < 2; ++P)
				{
					People[P].Side = Side + (bPair ? (P ? .62 : -.62) : 0.);
					People[P].Away = Mode == 7 ? .75 : bPair ? 2.7 : 2.3;
					People[P].Shirt = P ? FVector(.6, .4, .6) : FVector(.4, .6, .4);
				}
				View.Camera.Light = Mode == 5 ? .05 : .45;
				const bool bGone = Mode == 5 || Mode == 6 || (Mode == 8 && Stage == EBodySetup::Done && FMath::Fmod(Now, 6.) > 3.5);
				Frame = View.Take(Now - .07, TArrayView<const FScriptedBody>(People, bGone ? 0 : bPair ? 2 : 1), .07);
				return true;
			}
			virtual TArray<FCameraName> List() override { return { { TEXT("a"), TEXT("Test camera") }, { TEXT("b"), TEXT("Second test camera") } }; }
			virtual FString Current() const override { return TEXT("a"); }
			virtual FCameraPace Pace() const override { return { 30., .07, .006 }; }

		private:
			const FBodyTracker& Tracker;
			FScriptedView View;
			int32 Mode;
			bool bOpen = false;
			double Opened = 0., Last = 0., Side = 0.;
		};
	}

	bool FBodyPlay::IsScripted() { return CVarCameraScript.GetValueOnGameThread() > 0; }

	TUniquePtr<IBodyCamera> MakeScriptedCamera(const FBodyTracker& Tracker)
	{
		const int32 Mode = CVarCameraScript.GetValueOnGameThread();
		if (Mode <= 0) return nullptr;
		return MakeUnique<FScriptedSource>(Tracker, Mode);
	}
}

#else

bool Rally::FBodyPlay::IsScripted() { return false; }

#endif
