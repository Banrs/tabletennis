#include "World/RallyMenu.h"

#include "Apple/PreAppleSystemHeaders.h"
#import <Foundation/NSProcessInfo.h>
#include "Apple/PostAppleSystemHeaders.h"

// A phone-only rally can run for a long time without a Mac input event.
// Timer coalescing turned a 16 ms frame into a 120 ms stall in offscreen
// matches. Request precise timers only during play, allowing idle sleep.
class FRallyMatchActivity
{
public:
	FRallyMatchActivity()
	{
		const NSActivityOptions Flags = NSActivityUserInitiatedAllowingIdleSystemSleep | NSActivityLatencyCritical;
		Token = [[[NSProcessInfo processInfo] beginActivityWithOptions:Flags
			reason:@"Playing a real-time table tennis match"] retain];
	}

	~FRallyMatchActivity()
	{
		[[NSProcessInfo processInfo] endActivity:Token];
		[Token release];
	}

private:
	id<NSObject> Token;
};

void SRallyMenu::TrackMatch(bool bPlaying)
{
	if (!bPlaying) MatchActivity.Reset();
	else if (!GIsEditor && !MatchActivity) MatchActivity = MakeShared<FRallyMatchActivity>();
}
