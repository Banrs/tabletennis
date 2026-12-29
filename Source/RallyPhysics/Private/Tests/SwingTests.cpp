#include "Misc/AutomationTest.h"
#include "PhoneStroke.h"
#include "Tests/PhoneReplay.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace Rally;

namespace
{
	constexpr auto TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;

	/** A phone held upright, screen to the player, whose back points along +Y of its frame. */
	FPaddleSample Upright(double Time)
	{
		FPaddleSample S;
		S.Time = Time;
		S.Attitude = FQuat(FVector::XAxisVector, UE_DOUBLE_HALF_PI);
		return S;
	}

	double Percentile(TArray<double>& Values, double Share)
	{
		if (Values.IsEmpty()) return 0.;
		Values.Sort();
		return Values[FMath::Min(Values.Num() - 1, int32(Share * Values.Num()))];
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallySwingAxesTest, "Rally.Swing.Axes", TestFlags)
bool FRallySwingAxesTest::RunTest(const FString&)
{
	FSwingReader Reader;
	double Time = 1.;
	for (int32 I = 0; I < 50; ++I) Reader.Add(Upright(Time += 0.01));
	Reader.Recentre();
	const FPaddlePose Rest = Reader.Pose(0.);
	TestTrue(TEXT("Top edge points up"), Rest.Along.Equals(FVector::UpVector, 0.01));
	TestTrue(TEXT("Screen faces the player"), Rest.Face.Equals(-FVector::ForwardVector, 0.01));

	// Push the phone away from the screen side: that is toward the opponent.
	for (int32 I = 0; I < 15; ++I)
	{
		FPaddleSample S = Upright(Time += 0.01);
		S.Acceleration = FVector(0., 0., -2.);
		Reader.Add(S);
	}
	TestTrue(TEXT("A forward push is a swing"), Reader.IsSwinging());
	TestTrue(TEXT("It reads as forward and level"), Reader.Swing().Velocity.X > 1.5 && FMath::Abs(Reader.Swing().Velocity.Y) < 0.1 && FMath::Abs(Reader.Swing().Velocity.Z) < 0.1);
	TestFalse(TEXT("The back of the phone is the backhand"), Reader.Swing().bForehand);

	FSwingReader Sideways;
	for (int32 I = 0; I < 50; ++I) Sideways.Add(Upright(Time += 0.01));
	Sideways.Recentre();
	for (int32 I = 0; I < 15; ++I)
	{
		FPaddleSample S = Upright(Time += 0.01);
		S.Acceleration = FVector(2., 0., 0.);
		Sideways.Add(S);
	}
	TestTrue(TEXT("The phone's right is the player's right"), Sideways.Pose(0.).Offset.Y > 0.01);
	TestFalse(TEXT("Moving sideways is not a swing"), Sideways.IsSwinging());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyLineTest, "Rally.Swing.LineBeforeTheWrap", TestFlags)
/** A phone meets nothing, so its fastest moment comes when the arm is already wrapping round. The shot goes where the hand was going just before. */
bool FRallyLineTest::RunTest(const FString&)
{
	for (double Side : { 1., -1. })
	{
		FSwingReader Reader;
		double Time = 1.;
		for (int32 I = 0; I < 50; ++I) Reader.Add(Upright(Time += .01));
		Reader.Recentre();
		// The hand speeds up all the way while its direction turns from straight ahead to well across the body.
		FVector Last = FVector::ZeroVector;
		for (int32 I = 1; I <= 16; ++I)
		{
			const double Share = I / 16., Angle = Side * 1.1 * FMath::Square(Share);
			const FVector Hand = 4. * FMath::Sin(UE_DOUBLE_HALF_PI * Share) * FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.);
			const FVector Push = (Hand - Last) / (.01 * 9.81);
			Last = Hand;
			FPaddleSample S = Upright(Time += .01);
			// In the phone's own axes: out of the screen is toward the player, its right is the player's right.
			S.Acceleration = FVector(Push.Y, 0., -Push.X);
			Reader.Add(S);
		}
		const FSwing& Swing = Reader.Swing();
		const double Peak = FMath::RadiansToDegrees(FMath::Atan2(Side * Swing.Velocity.Y, Swing.Velocity.X));
		const double Line = FMath::RadiansToDegrees(FMath::Atan2(Side * Swing.Line.Y, Swing.Line.X));
		AddInfo(FString::Printf(TEXT("%.0f degrees across at the peak, %.0f on the way there"), Peak, Line));
		TestTrue(TEXT("The line comes from before the arm wraps round"), Line > 0. && Line < Peak - 8.);
		TestTrue(TEXT("It is only a direction"), FMath::IsNearlyEqual(Swing.Line.Size(), 1., 1.e-3) && FMath::IsNearlyEqual(Swing.LineFace.Size(), 1., 1.e-3));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallySlowPushTest, "Rally.Swing.SlowPushKeepsItsSpeed", TestFlags)
/** Beginners push slowly and without a backswing. At its fastest such a hand hardly accelerates, and must not be forgotten there. */
bool FRallySlowPushTest::RunTest(const FString&)
{
	double Least = 1., Most = 0.;
	for (double Speed : { 1.5, 2.5 })
	for (double Seconds : { .3, .45, .6 })
	{
		FSwingReader Reader;
		double Time = 1.;
		for (int32 I = 0; I < 50; ++I) Reader.Add(Upright(Time += .01));
		Reader.Recentre();
		const int32 Samples = FMath::RoundToInt(Seconds / .01);
		for (int32 I = 1; I <= Samples; ++I)
		{
			FPaddleSample S = Upright(Time += .01);
			// Starts and ends at rest, fastest in the middle.
			S.Acceleration = FVector(0., 0., -.5 * Speed * UE_DOUBLE_TWO_PI / Seconds * FMath::Sin(UE_DOUBLE_TWO_PI * I / Samples) / 9.81);
			Reader.Add(S);
		}
		const double Share = Reader.Swing().Velocity.X / Speed;
		Least = FMath::Min(Least, Share);
		Most = FMath::Max(Most, Share);
		TestEqual(TEXT("One push is one swing"), Reader.Swing().Id, 1);
	}
	AddInfo(FString::Printf(TEXT("A slow push reads %.0f to %.0f%% of its speed"), 100. * Least, 100. * Most));
	TestTrue(TEXT("A slow push is read at nearly its full speed"), Least > .84 && Most < 1.05);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyOpeningTest, "Rally.Swing.LowOpening", TestFlags)
bool FRallyOpeningTest::RunTest(const FString&)
{
	for (const double Step : { .005, .01, .02 })
	{
		for (const bool bLoad : { false, true })
		{
			FSwingReader Reader;
			double Time = 1.;
			auto Move = [&](double Seconds, double Forward, double Rise)
			{
				for (int32 I = 0; I < FMath::RoundToInt(Seconds / Step); ++I)
				{
					auto S = Upright(Time += Step);
					S.Acceleration = FVector(0., Rise, -Forward);
					Reader.Add(S, Time);
				}
			};
			Move(.30, 0., 0.);
			Reader.Recentre();
			if (bLoad) Move(.14, -1.14, -1.57);
			Move(.08, 0., 0.);
			TestEqual(TEXT("Dropping below the ball cannot spend a stroke"), Reader.Swing().Id, 0);
			if (bLoad)
			{
				Move(.16, 1.33, 3.28);
				const auto& Swing = Reader.Swing();
				TestTrue(TEXT("One upward brush after loading opens a loop"), Swing.Id == 1 &&
					Swing.Velocity.Z > 1.9 * Swing.Velocity.X && Swing.Velocity.X > .46);
			}
			else
			{
				Move(.16, .12, 3.28);
				TestEqual(TEXT("Raising an upright hand is quiet"), Reader.Swing().Id, 0);
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyBrushInputTest, "Rally.Swing.BrushAndReacceleration", TestFlags)
bool FRallyBrushInputTest::RunTest(const FString&)
{
	for (double Step : { .005, .01, .02 })
	for (bool bForehand : { false, true })
	{
		FSwingReader Reader;
		double Time = 0.;
		FQuat Pose = Upright(0.).Attitude;
		const auto Move = [&](double Seconds, double Forward, double Rise)
		{
			for (int32 I = 0; I < FMath::RoundToInt(Seconds / Step); ++I)
			{
				auto Sample = Upright(Time += Step);
				Sample.Attitude = Pose;
				Sample.Acceleration = Pose.UnrotateVector(FVector(0., Forward, Rise));
				Reader.Add(Sample, Time);
			}
		};
		Move(.3, 0., 0.);
		Reader.Recentre();
		Pose = FQuat(FVector::XAxisVector, .66) *
			FQuat(FVector::ZAxisVector, bForehand ? UE_DOUBLE_PI : 0.) * Pose;
		Move(.12, 0., -2.);
		TestEqual(TEXT("A vertical drop is quiet"), Reader.Swing().Id, 0);
		Move(.10, .87, -1.);
		TestTrue(TEXT("Steep forward brush reads once on the open side"), Reader.Swing().Id == 1 &&
			Reader.Swing().bBrush && Reader.Swing().bForehand == bForehand);

		Reader = FSwingReader();
		Pose = Upright(0.).Attitude;
		Move(.30, 0., 0.);
		Reader.Recentre();
		Pose = FQuat(FVector::ZAxisVector, bForehand ? UE_DOUBLE_PI : 0.) * Pose;
		Move(.10, 1.1, 0.);
		const FSwing Touch = Reader.Swing();
		Move(.06, -1.18, 0.);
		TestTrue(TEXT("The initial touch has decelerated"), Touch.Id == 1 && Reader.Swing().bFinished);
		Move(.10, 3.8, 1.3);
		TestTrue(TEXT("A stronger continuation refines the same stroke"), Reader.Swing().Id == Touch.Id &&
			Reader.Swing().Velocity.X > 3. && Reader.Swing().PeakTime > Touch.PeakTime &&
			Reader.Swing().bForehand == bForehand && Reader.IsSwinging());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyRecoveryTest, "Rally.Swing.SmashRecovery", TestFlags)
bool FRallyRecoveryTest::RunTest(const FString&)
{
	for (const double Step : { .005, .01, .02 })
	for (const double Side : { -1., 1. })
	{
		FSwingReader Reader;
		double Time = 0.;
		const auto Move = [&](double Duration, double Forward, double Across, bool bReverse)
		{
			for (int32 I = 0; I < FMath::RoundToInt(Duration / Step); ++I)
			{
				auto S = Upright(Time += Step);
				if (bReverse) S.Attitude = FQuat(FVector::UpVector, UE_DOUBLE_PI) * S.Attitude;
				S.Acceleration = S.Attitude.UnrotateVector(FVector(Across * Side, Forward, 0.));
				Reader.Add(S, Time);
			}
		};
		Move(.3, 0., 0., false);
		Reader.Recentre();
		Move(.10, 10., 0., false);
		TestTrue(TEXT("A quick drive starts immediately"), Reader.Swing().Id == 1 && Reader.ForwardSpeed() > 7.);
		Move(.06, -26., 5., false);
		Move(.20, 3.6, 1., true);
		// Allow the braking samples to finish before crossing the guard.
		Move(.12, 0., 0., true);
		TestTrue(TEXT("The other face travels forward during the wrap"),
			Reader.Pose(0.).Face.X > .9 && Reader.ForwardSpeed() > .45);
		TestEqual(TEXT("Recovery does not issue another swing"), Reader.Swing().Id, 1);
		Move(.06, 8., -2., true);
		TestTrue(TEXT("Fresh acceleration through the wrap can counter immediately"),
			Reader.Swing().Id == 2 && Reader.Swing().bForehand && Reader.IsSwinging());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallySwingLoadTest, "Rally.Swing.Pullback", TestFlags)
bool FRallySwingLoadTest::RunTest(const FString&)
{
	for (const double Step : { 0.005, 0.01, 0.02 })
	{
		FSwingReader Reader;
		double T = 0.;
		const auto Move = [&](double Seconds, double Acceleration, double Turn)
		{
			for (int32 I = 0; I < FMath::RoundToInt(Seconds / Step); ++I)
			{
				FPaddleSample S = Upright(T += Step);
				S.Acceleration.Z = -Acceleration;
				S.RotationRate.X = -Turn;
				Reader.Add(S, T);
			}
		};
		Move(0.3, 0., 0.);
		Reader.Recentre();
		Move(0.08, 0., 8.);
		TestTrue(TEXT("A wrist roll can move the tip forward"), Reader.ForwardSpeed() > 1.);
		TestEqual(TEXT("Turning the phone in place cannot hit"), Reader.Swing().Id, 0);
		Move(0.16, -1.6, 12.);
		const double HalfDraw = Reader.Pose(0.).Draw;
		Move(0.08, 0., 0.);
		TestTrue(TEXT("Pullback moves the preparation continuously"), HalfDraw > 0.25 && Reader.Pose(0.).Draw > HalfDraw);
		TestEqual(TEXT("The backswing has not spent a stroke"), Reader.Swing().Id, 0);
		Move(0.16, 3., 0.);
		TestTrue(TEXT("A forward stroke after a pullback commits once"), Reader.IsSwinging() && Reader.Swing().Id == 1);
		Move(0.14, -4., 0.);
		TestTrue(TEXT("A new load retracts the provisional stroke"), Reader.Swing().bWithdrawn);
		Move(0.16, 4., 0.);
		TestTrue(TEXT("A second forward stroke re-arms"), Reader.IsSwinging() && Reader.Swing().Id == 2);
		Reader.Recentre();
		TestEqual(TEXT("Recentring clears the draw"), Reader.Pose(0.).Draw, 0.);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyMotionTimingTest, "Rally.Swing.Delivery", TestFlags)
bool FRallyMotionTimingTest::RunTest(const FString&)
{
	FPaddleClock Clock;
	Clock.Observe(20., 100000.);
	Clock.Observe(20.01, 100000.01);
	// One late packet recovers a lost one. Ignore an older duplicate.
	Clock.Observe(20.02, 100000.052);
	Clock.Observe(20.03, 100000.052);
	Clock.Observe(20.02, 100000.053);
	TestEqual(TEXT("Extra Wi-Fi delay and frame wait count once"), Clock.Age(100000.06), 0.030, 0.0001);
	TestEqual(TEXT("Age includes samples since onset"), Clock.Since(20.01, 100000.06), 0.050, 0.0001);
	Clock.Observe(20.07, 100000.07);
	TestEqual(TEXT("A fast packet recovers immediately"), Clock.Age(100000.071), 0.001, 0.0001);
	Clock.Observe(30., 100011.);
	TestEqual(TEXT("Sleep rebases the clocks"), Clock.Age(100011.), 0., 0.0001);

	FSwingReader Reader;
	Reader.Add(Upright(1.), 100.);
	Reader.Recentre();
	for (int32 I = 1; I <= 12; ++I)
	{
		FPaddleSample Sample = Upright(1. + I * 0.01);
		Sample.Acceleration.Z = -1.;
		Reader.Add(Sample, Sample.Time + 99.);
	}
	const FSwing Raw = Reader.Swing();
	const FPaddlePose Now = Reader.Pose(0.), Ahead = Reader.Pose(0.025);
	TestTrue(TEXT("Position leads the incoming motion"), Ahead.Offset.X > Now.Offset.X + 0.01);
	TestTrue(TEXT("Prediction is bounded on a stall"), (Reader.Pose(2.).Offset - Now.Offset).Size() <= 0.07001);
	TestTrue(TEXT("Prediction does not change impact velocity"), Reader.Swing().Velocity.Equals(Raw.Velocity));
	TestTrue(TEXT("Swing age includes queued samples"), Reader.SwingAge(100.13) > 0.05);
	Reader.Add(Upright(1.4), 100.4);
	TestTrue(TEXT("Interrupted swings cannot replay"), Raw.Id > 0 && !Reader.IsSwinging() && Reader.Swing().Id == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyInertialTest, "Rally.Swing.SensorPolarity", TestFlags)
bool FRallyInertialTest::RunTest(const FString&)
{
	FSwingReader Reader;
	const FQuat Orientation(FVector::XAxisVector, UE_DOUBLE_HALF_PI);
	const auto Send = [&](int32 Index, double Z)
	{
		Reader.Add(FPaddleSample::FromCoreMotion(0.01 * Index, Orientation, FVector::ZeroVector, FVector(0., 0., Z)));
	};
	Send(0, 0.);
	Reader.Recentre();
	for (int32 I = 1; I < 10; ++I) Send(I, -1.2);
	TestEqual(TEXT("A wind-up creates no strike"), Reader.Swing().Id, 0);
	for (int32 I = 10; I < 28; ++I) Send(I, 2.);
	TestTrue(TEXT("A push away from the screen is forward"), Reader.ForwardSpeed() > 1.8 && Reader.Swing().Id == 1);
	for (int32 I = 28; I < 50; ++I) Send(I, -2.);
	TestEqual(TEXT("No second strike during recovery"), Reader.Swing().Id, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyPhoneRacketTest, "Rally.Swing.RacketFollowsHand", TestFlags)
bool FRallyPhoneRacketTest::RunTest(const FString&)
{
	for (bool bForehand : {true, false})
	{
		const double Side = bForehand ? 1. : -1.;
		FSwing Swing;
		Swing.bForehand = bForehand;
		Swing.Face = Side * FVector(.96, 0., -.28);
		for (const FVector& Hand : { FVector(1.2, -.4, .3), FVector(5., .8, 1.5), FVector(9., 0., -4.) })
		{
			Swing.Velocity = Hand;
			const FVector Bat = Phone::Racket(Swing);
			TestTrue(TEXT("The racket goes the way the hand goes"), Bat.GetSafeNormal().Equals(Hand.GetSafeNormal(), 1.e-6));
			TestTrue(TEXT("At the speed the hand asks for, even hitting down on it"),
				FMath::IsNearlyEqual(Bat.Size(), Phone::RacketSpeed(Hand.Size()), 1.e-6));
		}
		Swing.Face = Side * FVector(.8, 0., .6);
		TestTrue(TEXT("The same path with an open face is a cut, which has a soft hand"),
			Phone::Racket(Swing).Size() < .6 * Phone::RacketSpeed(Swing.Velocity.Size()));
	}
	return true;
}

// Plays back real recordings, which stay on this Mac and out of the project.
// Scripts/test.sh sets RALLY_RECORDING when the block session is there.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallySwingRecordingTest, "Rally.Swing.Recording", TestFlags)
bool FRallySwingRecordingTest::RunTest(const FString&)
{
	const TConstArrayView<Replay::FBlock> Blocks = Replay::Blocks();
	TArray<int32> Found, RightSide;
	Found.SetNumZeroed(Blocks.Num());
	RightSide.SetNumZeroed(Blocks.Num());
	TArray<double> Lead, RestRaw, RestSmooth, Lag, Detected;
	for (const bool bSecond : { false, true })
	{
		TArray<FPaddleSample> Samples;
		if (!Replay::Load(Samples, bSecond))
		{
			AddWarning(TEXT("NOT RUN: set RALLY_RECORDING to a recording"));
			return true;
		}
		FSwingReader Reader;
		FQuat PreviousRaw = FQuat::Identity;
		FVector PreviousPose = FVector::UpVector;
		TArray<TPair<double, FVector>> Predicted;
		bool bCentred = false;
		int32 Counted = 0;
		for (const FPaddleSample& S : Samples)
		{
			Reader.Add(S);
			if (!bCentred && Replay::CanCentre(S.Time)) { Reader.Recentre(); bCentred = true; }
			if (!bCentred) continue;
			const FSwing& Swing = Reader.Swing();
			if (Swing.bFinished && Swing.Id != Counted)
			{
				Counted = Swing.Id;
				Detected.Add(Swing.PeakTime);
				for (int32 B = 0; B < Blocks.Num(); ++B)
				{
					const Replay::FBlock& Block = Blocks[B];
					if (Block.IsServe() || Swing.PeakTime < Block.Peaks[0] - 0.3 || Swing.PeakTime > Block.Peaks.Last() + 0.3) continue;
					++Found[B];
					RightSide[B] += Block.bForehand == Swing.bForehand;
					Lead.Add((Swing.PeakTime - Swing.StartTime) * 1000.);
				}
			}
			// Steadiness: how far the tip turns between samples while the hand is nearly still.
			const FVector Along = Reader.Pose(0.).Along;
			const double RawTurn = FMath::RadiansToDegrees(PreviousRaw.AngularDistance(S.Attitude));
			if (S.RotationRate.Size() > 0.02 && S.RotationRate.Size() < 0.6)
			{
				RestRaw.Add(RawTurn);
				RestSmooth.Add(FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Along | PreviousPose, -1., 1.))));
			}
			PreviousRaw = S.Attitude;
			PreviousPose = Along;
			// Prediction: compare the pose drawn 30 ms ago for this moment with what happened.
			if (Reader.IsSwinging())
			{
				Predicted.Add({ S.Time + 0.03, Reader.Pose(0.03).Along });
			}
			for (int32 I = Predicted.Num() - 1; I >= 0; --I)
			{
				if (Predicted[I].Key > S.Time + 0.004) continue;
				Lag.Add(FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Predicted[I].Value | Along, -1., 1.))));
				Predicted.RemoveAtSwap(I);
			}
		}
	}
	TArray<double> Errors;
	int32 OnTime = 0;
	for (const Replay::FBlock& Block : Blocks)
	{
		// The marks of the other shots are not peaks of the forward speed.
		if (Block.Shot != Replay::EShot::Drive && Block.Shot != Replay::EShot::Open && Block.Shot != Replay::EShot::Smash) continue;
		for (const double Reference : Block.Peaks)
		{
			double Error = 10.;
			for (double At : Detected) Error = FMath::Min(Error, FMath::Abs(Reference - At));
			Errors.Add(1000. * Error);
			OnTime += Error < 0.08;
			if (Error >= 0.08) AddInfo(FString::Printf(TEXT("Off beat at %.2f by %.0f ms, %s"), Reference, 1000. * Error, Block.Name));
		}
	}
	AddInfo(FString::Printf(TEXT("Forward peaks %d/%d within 80 ms, median %.1f ms, P90 %.1f ms"),
		OnTime, Errors.Num(), Percentile(Errors, 0.5), Percentile(Errors, 0.9)));
	TestTrue(TEXT("The forward swing, not recovery, is detected"), OnTime >= .97 * Errors.Num() && Percentile(Errors, 0.9) < 40.);
	int32 Expected = 0, Matched = 0, Right = 0, All = 0;
	for (int32 B = 0; B < Blocks.Num(); ++B)
	{
		if (Blocks[B].IsServe()) continue;
		const int32 Count = Blocks[B].Peaks.Num();
		AddInfo(FString::Printf(TEXT("%-28s found %2d of %2d, correct side %d"), Blocks[B].Name, Found[B], Count, RightSide[B]));
		Expected += Count;
		Matched += FMath::Min(Found[B], Count);
		All += Found[B];
		Right += RightSide[B];
	}
	AddInfo(FString::Printf(TEXT("Strokes: %d of %d, %d more than marked. Correct side %d of %d"), Matched, Expected, All - Matched, Right, All));
	AddInfo(FString::Printf(TEXT("Swing onset to peak: median %.0f ms, P25 %.0f ms, P90 %.0f ms"), Percentile(Lead, 0.5), Percentile(Lead, 0.25), Percentile(Lead, 0.9)));
	AddInfo(FString::Printf(TEXT("Near-still turn per sample: raw %.3f, drawn %.3f degrees"), Percentile(RestRaw, 0.9), Percentile(RestSmooth, 0.9)));
	AddInfo(FString::Printf(TEXT("30 ms prediction during swings is off by %.1f degrees (median), %.1f (worst tenth)"), Percentile(Lag, 0.5), Percentile(Lag, 0.9)));
	TestTrue(TEXT("At least 90% of labelled strokes are recognised"), Matched >= Expected * 90 / 100);
	TestTrue(TEXT("At least 90% are read on the correct side"), Right >= All * 90 / 100);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyLongSwingTest, "Rally.Swing.LongStroke", TestFlags)
/** The same hand speed has to read the same, however long the arm takes over it. */
bool FRallyLongSwingTest::RunTest(const FString&)
{
	constexpr double Hand = 5.;
	for (const bool bBackswing : { false, true })
	for (const double Seconds : { .10, .24, .40, .60 })
	{
		FSwingReader Reader;
		double Time = 1.;
		for (int32 I = 0; I < 50; ++I) Reader.Add(Upright(Time += .01));
		Reader.Recentre();
		// Speed that rises from rest and falls back to it, as an arm does.
		const auto Move = [&](double Speed)
		{
			const double Start = Time;
			while (Time < Start + Seconds - .005)
			{
				FPaddleSample S = Upright(Time += .01);
				S.Acceleration.Z = -Speed * (UE_DOUBLE_PI / Seconds) * FMath::Sin(UE_DOUBLE_TWO_PI * (Time - Start) / Seconds) / Court::Gravity;
				Reader.Add(S);
			}
		};
		if (bBackswing) Move(-.6 * Hand);
		Move(Hand);
		for (int32 I = 0; I < 40; ++I) Reader.Add(Upright(Time += .01));
		const double Read = Reader.Swing().Velocity.X;
		AddInfo(FString::Printf(TEXT("%.2f s%s: %.2f of %.0f m/s, %d swing"), Seconds, bBackswing ? TEXT(" after a backswing") : TEXT(""), Read, Hand, Reader.Swing().Id));
		TestTrue(TEXT("A long swing keeps its speed"), Read > .84 * Hand && Read < 1.06 * Hand);
		TestEqual(TEXT("It is one swing"), Reader.Swing().Id, 1);
	}
	return true;
}

#endif
