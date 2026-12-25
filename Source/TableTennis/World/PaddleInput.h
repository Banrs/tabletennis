#pragma once

#include "Match/Match.h"
#include "PaddleHost.h"

namespace Rally
{
	struct FPhoneButtons
	{
		bool bCentre = false;
		bool bMain = false;
		bool bPause = false;
	};

	/** Owns one phone's calibration and stroke stream on the game thread. */
	class FPhoneInput
	{
	public:
		void Attach(uint32 NewSession);
		void DiscardGesture();
		/** Start draining the samples received since the last display frame. */
		void BeginFrame() { BatchCount = 0; }
		void Sample(const FPaddleMotionEvent& Event, bool bToss);
		void Button(const FPaddleButtonEvent& Event, FPhoneButtons& Edges);
		FPlayerInput Read(double Now, double DisplayDelay) const;
		/** Input at a fixed physics step inside the current display frame. */
		FPlayerInput AtStep(const FPlayerInput& Latest, double Now, double Remaining) const;
		bool IsReady() const { return Session != 0 && Reader.IsReady(); }
		bool HasSignal(double Now) const { return bHasMotion && Reader.SampleAge(Now) <= 0.25; }
		uint32 GetSession() const { return Session; }
		void Publish(FPaddleHost& Host, int32 Player, EPaddleState State, int32 Own, int32 Other);

	private:
		struct FReading
		{
			double Time = 0.;
			FPlayerInput Input;
		};
		// Catch-up is bounded to 100 ms. Keep enough for a 200 Hz
		// controller plus a packet of redundant samples, without allocating.
		static constexpr int32 Capacity = 24;
		TStaticArray<FReading, Capacity> Batch;
		int32 BatchCount = 0;
		FSwingReader Reader;
		uint32 Session = 0;
		bool bHasMotion = false;
		EPaddleState SentState = EPaddleState::Waiting;
		int32 SentOwn = -1;
		int32 SentOther = -1;
	};

	/** Key presses are consumed once. A test stroke then follows the simulation clock. */
	struct FPracticeKeys
	{
		FVector Stroke = FVector::ZeroVector;
		EStroke Intent = EStroke::Auto;
		double Depth = 0.;
		bool bBackhand = false;
		bool bMain = false;
		bool bPause = false;
	};

	/** Keyboard controls and development drills. */
	class FPracticePaddle
	{
	public:
		void Reset(int32 Seed);
		void Cancel();
		void Request(const FPracticeKeys& Keys, FPlayerInput& Input);
		static bool CyclesStrokes();
		void Demonstrate(const FMatch& Match, FPlayerInput& Input);
		void Advance(FPlayerInput& Input);

	private:
		void Strike(const FVector& Motion, FPlayerInput& Input, EStroke Intent, bool bUseBackhand);
		double Elapsed = -1.;
		bool bKeyBackhand = false;
		FPracticeKeys Next;
		int32 NextId = 0;
#if !UE_BUILD_SHIPPING
		uint32 PracticeServe = 0, PracticeReturn = 0;
#endif
		bool bBackhand = false;
		bool bReceiving = false;
		bool bServing = false;
		EStroke Selection = EStroke::Auto;
		FVector Serve = FVector::ZeroVector;
		double Error = 0.;
		FRandomStream Random{5};
	};
}
