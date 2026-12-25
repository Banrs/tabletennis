#include "BodyCamera.h"

#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreMisc.h"
#include "Misc/Parse.h"

namespace Rally
{
	bool MayUseCamera()
	{
		static const bool bAlone = [] {
			const TCHAR* Line = FCommandLine::Get();
			for (const TCHAR* Word : { TEXT("nullrhi"), TEXT("RenderOffscreen"), TEXT("RallyLoopback"), TEXT("RallyNoCamera"), TEXT("buildmachine") })
				if (FParse::Param(Line, Word)) return true;
			// Scripts pass console commands. A player does not.
			return FCString::Stristr(Line, TEXT("Automation ")) != nullptr || FCString::Stristr(Line, TEXT("Rally.Autoplay")) != nullptr;
		}();
		return PLATFORM_MAC && !bAlone && !FApp::IsUnattended() && !GIsAutomationTesting && !IsRunningCommandlet() && FApp::CanEverRender();
	}

#if !PLATFORM_MAC
	TUniquePtr<IBodyCamera> MakeBodyCamera() { return nullptr; }
#if !UE_BUILD_SHIPPING
	bool ReadBodies(const FString&, FSeenFrame&, double*, double*) { return false; }
#endif
#endif
}
