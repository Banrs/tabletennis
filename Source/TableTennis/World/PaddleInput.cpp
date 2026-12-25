#include "World/PaddleInput.h"

namespace Rally
{
	namespace
	{
#if !UE_BUILD_SHIPPING
		TAutoConsoleVariable<int32> StrokeCycle(TEXT("Rally.StrokeCycle"), 0,
			TEXT("Exercise a range of serve and return inputs in the demonstration. 0 uses seeded play."));
#endif
	}

	void FPhoneInput::Attach(uint32 NewSession)
	{
		*this = FPhoneInput();
		Session = NewSession;
	}

	void FPhoneInput::DiscardGesture()
	{
		// A swing made while the match is stopped cannot score on resume.
		Reader.Disarm();
		BatchCount = 0;
	}

	void FPhoneInput::Sample(const FPaddleMotionEvent& Event, bool bToss)
	{
		if (!Session || Session != Event.Session) return;
		const FPaddleMotionSample& S = Event.Sample;
		const double Previous = Reader.SampleTime();
		Reader.Add(FPaddleSample::FromCoreMotion(S.Time, FQuat(S.Attitude.X, S.Attitude.Y, S.Attitude.Z, S.Attitude.W),
			FVector(S.RotationRate), FVector(S.UserAcceleration)), Event.ArrivalTime, bToss);
		if (Reader.SampleTime() != S.Time || (bHasMotion && Previous == S.Time)) return;
		if (S.Time - Previous > .10) BatchCount = 0;
		bHasMotion = true;
		if (IsReady()) Batch[BatchCount++ % Capacity] = { S.Time, Read(Event.ArrivalTime, 0.) };
	}

	void FPhoneInput::Button(const FPaddleButtonEvent& Event, FPhoneButtons& Edges)
	{
		if (!Session || Session != Event.Session) return;
		if (Event.Button == EPaddleButton::Pause)
		{
			Edges.bPause = true;
			return;
		}
		if (Event.Button == EPaddleButton::Recentre || !Reader.IsReady())
		{
			if (!HasSignal(Event.ArrivalTime)) return;
			Edges.bCentre = Reader.Recentre();
			BatchCount = 0;
			Edges.bMain = false;
		}
		else if (Event.Button == EPaddleButton::Main && !Edges.bCentre)
		{
			Edges.bMain = true;
		}
	}

	FPlayerInput FPhoneInput::Read(double Now, double DisplayDelay) const
	{
		FPlayerInput Input;
		if (!IsReady()) return Input;
		const double Age = Reader.SampleAge(Now);
		if (Age > 0.10) return Input;
		Input.Pose = Reader.Pose(Age + DisplayDelay);
		Input.Swing = Reader.Swing();
		Input.SwingAgeAtRead = Input.Swing.Id ? Reader.SwingAge(Now) : 0.;
		Input.bSwinging = Reader.IsSwinging();
		Input.HandVelocity = Reader.HandVelocity();
		Input.TurnRate = Reader.TurnRate();
		return Input;
	}

	FPlayerInput FPhoneInput::AtStep(const FPlayerInput& Latest, double Now, double Remaining) const
	{
		// A short swing can both peak and withdraw between two draws.
		// Play the batch in device-time order as physics catches up.
		// Use the latest reading on ordinary frames. As the batch grows
		// to the length of a stroke, narrow the look-ahead from a 30 Hz
		// frame to a 60 Hz frame. No samples wait for the next draw.
		if (Remaining > 1. / 60. && BatchCount > 1 && Reader.SampleAge(Now) <= .10)
		{
			const int32 First = FMath::Max(0, BatchCount - Capacity);
			const double Span = Reader.SampleTime() - Batch[First % Capacity].Time;
			const double Lead = FMath::Lerp(1. / 30., 1. / 60., FMath::SmoothStep(.025, .075, Span));
			const double At = Reader.SampleTime() + Reader.SampleAge(Now) - Remaining;
			int32 Index = BatchCount - 1;
			while (Index > First && Batch[Index % Capacity].Time > At + Lead) --Index;
			if (Index < BatchCount - 1)
			{
				FPlayerInput Input = Batch[Index % Capacity].Input;
				Input.SwingAgeAtRead = Input.Swing.Id ? FMath::Max(0., At - Input.Swing.StartTime) : 0.;
				Input.bMainPressed = Latest.bMainPressed;
				return Input;
			}
		}
		FPlayerInput Input = Latest;
		Input.SwingAgeAtRead = FMath::Max(0., Input.SwingAgeAtRead - Remaining);
		return Input;
	}

	void FPhoneInput::Publish(FPaddleHost& Host, int32 Player, EPaddleState State, int32 Own, int32 Other)
	{
		// The receive thread repeats the latest state even if nothing changes.
		if (!Session || Session != Host.GetSession(Player)) return;
		if (SentOwn == Own && SentOther == Other && SentState == State) return;
		if (Host.SetState(Player, State, uint8(FMath::Clamp(Own, 0, 255)), uint8(FMath::Clamp(Other, 0, 255))))
		{
			SentOwn = Own;
			SentOther = Other;
			SentState = State;
		}
	}

	void FPracticePaddle::Reset(int32 Seed)
	{
		*this = FPracticePaddle();
		Random.Initialize(Seed);
	}

	void FPracticePaddle::Cancel()
	{
		Elapsed = -1.;
		bReceiving = false;
		bServing = false;
		Next = {};
		bKeyBackhand = false;
	}

	void FPracticePaddle::Strike(const FVector& Motion, FPlayerInput& Input, EStroke Intent, bool bUseBackhand)
	{
		if (Elapsed >= 0. || Motion.IsNearlyZero()) return;
		Elapsed = 0.;
		bKeyBackhand = bUseBackhand;
		Input.Swing = {};
		Input.Swing.Id = ++NextId;
		Input.Swing.Intent = Intent;
		// A key is a whole stroke, decided at once. The shape below only times it.
		Input.Swing.Velocity = Motion;
		Input.Swing.Face = StrokeFace(Intent, FMath::Atan2(Motion.Y, FMath::Max(.1, Motion.X))) * (bUseBackhand ? -1. : 1.);
	}

	void FPracticePaddle::Request(const FPracticeKeys& Keys, FPlayerInput& Input)
	{
		Input.Depth = Keys.Depth;
		if (!Keys.Stroke.IsNearlyZero())
		{
			// Keep one press made in the last 70 ms of recovery. A repeated
			// press in the middle of a swing must never start a second one.
			if (Elapsed >= .20) Next = Keys;
			else Strike(Keys.Stroke, Input, Keys.Intent, Keys.bBackhand);
		}
		// Tell the feet which side the player has chosen immediately.
		// Interpolating this input delayed it by another half swing on
		// fast counters. The character blends the visible grip and arm.
		Input.Pose.Face = (Elapsed >= 0. ? bKeyBackhand : Keys.bBackhand) ? -FVector::ForwardVector : FVector::ForwardVector;
		Input.bMainPressed |= Keys.bMain;
	}

	bool FPracticePaddle::CyclesStrokes()
	{
#if !UE_BUILD_SHIPPING
		return StrokeCycle.GetValueOnGameThread() != 0;
#else
		return false;
#endif
	}

	void FPracticePaddle::Demonstrate(const FMatch& Match, FPlayerInput& Input)
	{
		const FIntercept& Plan = Match.Bodies[0].Plan;
		const bool bServe = Match.Phase == EPhase::Toss && Match.Server == 0;
		const bool bReturn = Match.Phase == EPhase::Rally && Match.Hitter == 1 && Plan.bValid;
		if (bReturn && !bReceiving)
		{
			bBackhand = Plan.Position.Y - Match.Bodies[0].Position.Y < 0.22;
			const double Pressure = FMath::Clamp((Match.Ball.Velocity.Size() - 5.) / 9., 0., 1.3);
			Selection = ReadReturn(Match.Ball, Plan.Position, Pressure, Random.FRand(), ERivalLevel::Club);
			if (Plan.bUnderspin && Plan.bLeavesTable && (Match.Practising() || Selection != EStroke::Push))
			{
				Selection = EStroke::Loop;
				// Step around a cut into the middle when there is time.
				bBackhand &= !Match.Practising() && (Plan.Position.Y < -.21 || Match.Real(Plan.Time) < .48);
			}
			Error = Random.FRandRange(-.055, .055);
			if (Selection == EStroke::Loop && Plan.bUnderspin && Plan.bLeavesTable) Error -= .085;
			if (Selection == EStroke::Chop || Selection == EStroke::Lob) Error -= .095;
			if (Selection == EStroke::Push || Selection == EStroke::Block) Error += .046;
		}
		bReceiving = bReturn;
		const bool bSet = Match.Server == 0 && (bServe || Match.Phase == EPhase::Serve);
		if (bSet && !bServing)
		{
			const double Choice = Random.FRand();
			const double Side = Random.FRandRange(-.85, .85);
			Serve = Choice < .25 ? FVector(1.84, Side, -1.13) : Choice < .47 ? FVector(3.45, Side, -1.08) : Choice < .72 ?
				FVector(3.48, Side, .36) : FVector(2.38, Side < 0. ? -1.71 : 1.71, -.28);
		}
		bServing = bSet;
		Input.bMainPressed = Match.Phase == EPhase::Serve || (Match.Phase == EPhase::GameOver && Match.PhaseTime > 8.);
		Input.Depth = bSet ? (Serve.X > 3. ? .96 : Serve.Z < -.75 ? -.88 : .05) :
			bReturn && (Selection == EStroke::Chop || Selection == EStroke::Lob || (Selection == EStroke::Loop && Plan.bUnderspin)) ? .78 : 0.;
		const double ServeAt = FMatch::TossLead + Match.Real(Serve.X > 3. ? .508 : Serve.Z < -.75 ? .485 : .499) - .125;
		if (Elapsed < 0. && (bServe ? Match.PhaseTime >= ServeAt : bReturn && Match.Real(Plan.Time) < 0.12 + Error))
		{
			EStroke Intent = bServe ? EStroke::Serve : Selection;
			FVector Swing = bServe ? Serve : StrokeMotion(Selection, Random.FRandRange(-.32, .32), Random.FRandRange(.87, 1.13));
#if !UE_BUILD_SHIPPING
			if (CyclesStrokes())
			{
				// Exercise both wings through the normal input envelope. The
				// match still decides the intercept, the shot and the outcome.
				static const EStroke Returns[] = {
					EStroke::Drive, EStroke::Loop, EStroke::Push, EStroke::Flick,
					EStroke::Lob, EStroke::Block, EStroke::Chop, EStroke::Smash
				};
				static const FVector Serves[] = { { 1.8, .7, -1.1 }, { 3.9, -.85, .6 }, { 2.3, 1.35, .1 } };
				if (bServe) Swing = Serves[PracticeServe++ % UE_ARRAY_COUNT(Serves)];
				else
				{
					Intent = Returns[PracticeReturn++ % UE_ARRAY_COUNT(Returns)];
					Swing = StrokeMotion(Intent, 0., 1.);
				}
			}
#endif
			Strike(Swing, Input, Intent, !bServe && bBackhand);
		}
		Input.Pose.Face = bReturn && bBackhand ? -FVector::ForwardVector : FVector::ForwardVector;
	}

	void FPracticePaddle::Advance(FPlayerInput& Input)
	{
		if (Elapsed < 0. && !Next.Stroke.IsNearlyZero())
		{
			Strike(Next.Stroke, Input, Next.Intent, Next.bBackhand);
			Next = {};
		}
		if (Elapsed < 0.) return;
		Elapsed += FMatch::TickSeconds;
		const double Shape = Elapsed < 0.15 ? 0.4 + 0.6 * FMath::Sin(UE_DOUBLE_HALF_PI * Elapsed / 0.15)
			: FMath::Max(0., 1. - (Elapsed - 0.15) / 0.12);
		Input.bSwinging = Shape > 0.;
		// The pose can still be turning when the keys arrive together.
		// Retain the requested wing even when B is released before impact.
		Input.Swing.bForehand = !bKeyBackhand;
		Input.Pose.Offset = FVector(0.1 * FMath::Sin(UE_DOUBLE_PI * FMath::Min(1., Elapsed / 0.27)), 0., 0.);
		if (!Input.bSwinging)
		{
			Input.Swing.bFinished = true;
			Elapsed = -1.;
		}
	}
}
