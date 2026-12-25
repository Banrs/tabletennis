#include "Modules/ModuleManager.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

class FTableTennisModule final : public FDefaultGameModuleImpl
{
#if !UE_BUILD_SHIPPING
public:
	virtual void StartupModule() override
	{
		// UE 5.9's non-realtime audio renderer reads the frame interval once,
		// during device creation, before the engine loop processes -fps.
		// Initialise that interval for fixed-step audio/video captures only.
		const TCHAR* Args = FCommandLine::Get();
		double Rate = 0.;
		if (FApp::UseFixedTimeStep() && FParse::Param(Args, TEXT("DeterministicAudio")) &&
			FParse::Value(Args, TEXT("fps="), Rate) && Rate > 0. && FMath::IsFinite(Rate))
		{
			FApp::SetDeltaTime(1. / Rate);
		}
	}
#endif
};

IMPLEMENT_PRIMARY_GAME_MODULE(FTableTennisModule, TableTennis, "TableTennis");
