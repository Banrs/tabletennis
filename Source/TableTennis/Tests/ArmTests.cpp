#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "World/ArmKinematics.h"
#include "World/ClothEdge.h"
#include "World/HairSwing.h"
#include "Court.h"

namespace Rally::Tests
{
	namespace
	{
		/** Where the elbow is from the shoulder, from the bone lengths alone, so the solver never checks itself. */
		FVector ElbowFrom(const FArm& Arm, const FVector& Wrist, const FVector& Pole)
		{
			const FVector D = Wrist - Arm.Shoulder;
			const double Along = (D.SizeSquared() + FMath::Square(Arm.Upper) - FMath::Square(Arm.Lower)) / (2. * D.Size());
			return D.GetSafeNormal() * Along + Pole * FMath::Sqrt(FMath::Square(Arm.Upper) - Along * Along);
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFreeHandClearanceTest, "Rally.Body.FreeHandClearance",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FFreeHandClearanceTest::RunTest(const FString&)
	{
		// Free wrist and knuckle measured on the return to backhand guard.
		const FVector Near(3.08, -3.54, 8.85), Far(11.87, -3.75, 12.47);
		const FVector Normal = FVector(-.93, -.32, .21).GetSafeNormal();
		const double Rim = 100. * Court::BladeRadius;
		for (bool bWristFirst : { true, false })
		{
			const FVector Slide = bWristFirst ? FreeHandClearance(Near, Far, Normal) : FreeHandClearance(Far, Near, Normal);
			TestTrue(TEXT("Hand slides along the rubber"), FMath::Abs(Slide | Normal) < 1.e-5 && Slide.Size() <= 4.);
			for (const FVector& Joint : { Near, Far })
				TestTrue(TEXT("Wrist and knuckle both clear the edge"),
					FVector::VectorPlaneProject(Joint + Slide, Normal).Size() > Rim + 3.);
		}
		TestTrue(TEXT("An already clear hand stays still"), FreeHandClearance(Far, Far, Normal).IsNearlyZero());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJointRangeTest, "Rally.Body.JointRange",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FJointRangeTest::RunTest(const FString&)
	{
		// Deliberately request folded, straight and unreachable wrists on
		// both skins. Measure the resulting bones independently of the solver.
		for (double Scale : { 1., 1.07 })
		{
			const FArm Arm{ FVector(0., 0., 120.), FVector::RightVector,
				FVector::ForwardVector, 26.48 * Scale, 22.75 * Scale };
			for (double Distance : { 0., 3., 12., 18., 31., 44., 49.5, 60. })
			{
				for (double Angle : { -179., -90., -30., 0., 60., 120., 178. })
				{
					FTransform Hand(FRotator(0., Angle, 0.), Arm.Shoulder + Distance * FVector::ForwardVector);
					LimitArm(Arm, Hand, Arm.ElbowPole);
					const FVector D = Hand.GetLocation() - Arm.Shoulder;
					const double L = D.Size();
					const double Upper = Arm.Upper, Lower = Arm.Lower;
					const double Flex = FMath::RadiansToDegrees(FMath::Acos((L * L - Upper * Upper - Lower * Lower) / (2. * Upper * Lower)));
					const FVector Elbow = ElbowFrom(Arm, Hand.GetLocation(), Arm.ElbowPole);
					const double Wrist = FMath::RadiansToDegrees(FMath::Acos((D - Elbow).GetSafeNormal() | Hand.GetUnitAxis(EAxis::X)));
					TestTrue(TEXT("Elbow cannot lock or fold through the upper arm"), Flex >= 9.999 && Flex <= 144.001);
					TestTrue(TEXT("Forearm twist cannot hide excessive wrist bend"), Wrist <= 58.001);
					if (Distance >= 18. && Distance <= 44.)
						TestEqual(TEXT("Leave reachable targets in place"), L, Distance, .0001);
				}
			}
			// A late backhand flick can put a 66-degree bend at the wrist.
			// Reach it from the shoulder without moving the face or blade.
			const FVector Elbow(Arm.Upper, 0., 0.);
			const FVector Wrist = Elbow + FVector(0., Arm.Lower, 0.);
			const FTransform Hand(FRotator(0., 24., 0.), Arm.Shoulder + Wrist);
			FReach Fit{ Hand, FVector::VectorPlaneProject(Elbow, Wrist.GetSafeNormal()).GetSafeNormal(),
				FMath::DegreesToRadians(66.) };
			FArm Shifted = Arm;
			const FVector Glide = ShoulderGlide(Arm, Fit);
			Shifted.Shoulder += Glide;
			LimitArm(Shifted, Fit.Hand, Fit.ElbowPole);
			TestTrue(TEXT("Small shoulder adjustment within the rig's range"), Glide.Size() > 0. && Glide.Size() < .15 * Arm.Upper);
			TestTrue(TEXT("Keep the flick face and contact position"), Fit.Hand.Equals(Hand, 1.e-5));
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArmFitTest, "Rally.Body.GripAndElbow",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FArmFitTest::RunTest(const FString&)
	{
		// The grip is offset from the wrist and the blade. This test includes the
		// real lever and makes a rotation around the wrong pivot observable.
		const FArm Arm{ FVector(0., 0., 120.), FVector(0., 0.18, -0.98),
			FVector(0.0643, -0.6989, 0.7123).GetSafeNormal(), 26.5, 22.8 };
		const FTransform Offset(FQuat::Identity, FVector(3.62, -5.38, 3.28));
		const FVector Centre(0., 0., 100. * Court::GripToBlade);
		FRandomStream Sequence(307);
		double Worst = 0.;
		for (int32 I = 0; I < 2000; ++I)
		{
			const FRotator Face(Sequence.FRandRange(-30., 30.), Sequence.FRandRange(-45., 225.), Sequence.FRandRange(30., 100.));
			const FVector Goal(Sequence.FRandRange(12., 43.), Sequence.FRandRange(-16., 29.), Sequence.FRandRange(90., 128.));
			const FTransform Hand(Face, Goal);
			const FReach Solved = FitPlayingArm(Arm, Hand, Offset);
			const FTransform Before = Offset * Hand;
			const FTransform After = Offset * Solved.Hand;
			if (!TestTrue(TEXT("Elbow and wrist remain finite"), !Solved.Hand.ContainsNaN() && !Solved.ElbowPole.ContainsNaN() && FMath::IsFinite(Solved.Bend))) break;
			Worst = FMath::Max(Worst, FVector::Dist(Before.TransformPosition(Centre), After.TransformPosition(Centre)));
			if (!TestTrue(TEXT("Keep the chosen face"), Before.GetUnitAxis(EAxis::X).Equals(After.GetUnitAxis(EAxis::X), 1.e-6))) break;
		}
		TestTrue(TEXT("Exact disc centre through forearm roll"), Worst < 1.e-5);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOpeningGripTest, "Rally.Body.OpeningGrip",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FOpeningGripTest::RunTest(const FString&)
	{
		// Representative low forehand just before contact. Work in the
		// racket's rest axes so the fitted wrist offset is explicit.
		const FTransform Grip(FVector(3.62, 5.38, 3.28));
		const FVector Centre(0., 0., Court::GripToBlade * 100.);
		const FVector Neutral = FVector(-.09, .674, .734).GetSafeNormal();
		for (double Dir : { -1., 1. })
		{
			const FVector Normal = FVector(Dir, -.01 * Dir, -.09).GetSafeNormal();
			const FVector Target(40. * Dir, 53. * Dir, 78.);
			const FQuat Pose = FRotationMatrix::MakeFromXZ(Normal, FVector(0., Dir, .58)).ToQuat();
			FArm Arm{ FVector(9. * Dir, 18. * Dir, 97.), FVector::DownVector, Neutral, 26.48, 22.75 };
			Arm.Opening = 1.;
			Arm.ForehandLoad = .44;
			Arm.Forward = Dir * FVector::ForwardVector;
			Arm.Out = Dir * FVector::RightVector;
			const FTransform Hand(Pose, Target - Pose.RotateVector(Centre + Grip.GetLocation()));
			const FReach Reach = FitPlayingArm(Arm, Hand, Grip);
			const FTransform Disc = Grip * Reach.Hand;
			AddInfo(FString::Printf(TEXT("Low brush, shaft Z %.3f, bend %.1f deg"), Disc.GetUnitAxis(EAxis::Z).Z,
				FMath::RadiansToDegrees(Reach.Bend)));
			TestTrue(TEXT("A low brush leads with the hand, leaving the tip beside it"),
				FMath::Abs(Disc.GetUnitAxis(EAxis::Z).Z) < .24 && Reach.Bend < FMath::DegreesToRadians(40.));
			TestTrue(TEXT("Rolling the handle leaves the impact face and position untouched"),
				Disc.GetUnitAxis(EAxis::X).Equals(Normal, 1.e-5) && Disc.TransformPosition(Centre).Equals(Target, 1.e-5));
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOpeningElbowTest, "Rally.Body.OpeningElbow",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FOpeningElbowTest::RunTest(const FString&)
	{
		// Shoulder-relative approach, impact and release from a long cut.
		// A plausible flexion alone still permits the elbow to wind across
		// the chest and the forearm to point sideways at impact.
		const FTransform Grip(FVector(3.62, 5.38, 3.28));
		const FVector Blade(0., 0., Court::GripToBlade * 100.);
		struct FSample { FVector Target, Normal, Out; };
		const FSample Samples[] = {
			{ {15.9,42.5,-30.4}, {.97,-.17,-.17}, {-.68,.73,.06} },
			{ {23.7,43.8,-24.5}, {.98,-.13,-.13}, {-.62,.79,.04} },
			{ {28.9,41.9,-19.0}, {1.,-.02,-.10}, {-.49,.87,.03} },
			{ {29.9,41.3,-14.1}, {.99,.07,-.08}, {-.28,.96,.01} },
			{ {29.5,46.1,-9.3}, {.99,.08,-.08}, {-.09,1.,-.01} },
			{ {29.7,50.5,-4.4}, {1.,.06,-.08}, {.10,1.,-.03} },
			{ {30.8,52.7,0.}, {1.,-.01,-.04}, {.24,.97,-.03} }
		};
		for (double Direction : { 1., -1. })
		{
			const FVector Facing(Direction, Direction, 1.);
			FArm Arm{ FVector::ZeroVector, FVector::DownVector,
				FVector(-.09, .674, .734).GetSafeNormal(), 26.48, 22.75 };
			Arm.Opening = 1.;
			for (const auto& Sample : Samples)
			{
				const FVector Normal = (Sample.Normal * Facing).GetSafeNormal();
				const FVector Target = Sample.Target * Facing;
				Arm.Out = (Sample.Out * Facing).GetSafeNormal();
				Arm.Forward = (Arm.Out ^ FVector::UpVector).GetSafeNormal();
				const FQuat Face = FRotationMatrix::MakeFromXZ(Normal, FVector(0., Direction, .38)).ToQuat();
				const FTransform Hand(Face, Target - Face.RotateVector(Grip.GetLocation() + Blade));
				FReach Fit = FitPlayingArm(Arm, Hand, Grip);
				LimitArm(Arm, Fit.Hand, Fit.ElbowPole);
				const FVector D = Fit.Hand.GetLocation();
				const FVector Elbow = ElbowFrom(Arm, D, Fit.ElbowPole);
				const FVector Hinge = (Elbow ^ (D - Elbow)).GetSafeNormal();
				TestTrue(TEXT("Hinge stays under the rising forearm"), Elbow.Z < -6. && Hinge.Z < .7072);
				TestTrue(TEXT("Wrist leads the elbow into contact"), Direction * (D.X - Elbow.X) > 0.);
				TestTrue(TEXT("Blade stays on its path"), (Grip * Fit.Hand).TransformPosition(Blade).Equals(Target, .05));
				Arm.LastUpper = Elbow.GetSafeNormal();
				Arm.LastShaft = (Grip * Fit.Hand).GetUnitAxis(EAxis::Z);
				Arm.FreeTurn = 1. - FMath::Cos(16. / 60.);
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDiagonalLoopTest, "Rally.Body.DiagonalLoop",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDiagonalLoopTest::RunTest(const FString&)
	{
		// A wide opening in the mixed-shot replay. The rubber faces
		// across the court but is almost square to the turned shoulders.
		const FTransform Grip(FVector(3.62, 5.38, 3.28));
		const FVector Blade(0., 0., 100. * Court::GripToBlade);
		for (double Dir : { -1., 1. })
		{
			const FVector Side(Dir, Dir, 1.);
			FArm Arm{ FVector::ZeroVector, FVector::DownVector,
				FVector(-.09, .674, .734).GetSafeNormal(), 27.84, 23.92 };
			Arm.Opening = 1.;
			Arm.CourtRight = Dir * FVector::RightVector;
			Arm.Out = Side * FVector(-.456, .885, -.092).GetSafeNormal();
			Arm.Forward = Side * FVector(.813, .373, -.447).GetSafeNormal();
			Arm.LastUpper = Side * FVector(.591, -.244, -.769).GetSafeNormal();
			Arm.LastShaft = Side * FVector(-.439, .866, .240).GetSafeNormal();
			Arm.FreeTurn = 1. - FMath::Cos(16. / 60.);
			const FVector Target = Side * FVector(14.925, 35.142, -18.284);
			const FVector Normal = Side * FVector(.828, .500, -.253).GetSafeNormal();
			const FQuat Rotation = FRotationMatrix::MakeFromXZ(Normal, Arm.LastShaft).ToQuat();
			const FTransform Hand(Rotation, Target - Rotation.RotateVector(Blade + Grip.GetLocation()));
			FReach Fit = FitPlayingArm(Arm, Hand, Grip);
			Arm.Shoulder += ShoulderGlide(Arm, Fit);
			LimitArm(Arm, Fit.Hand, Fit.ElbowPole);
			const FVector Axis = (Fit.Hand.GetLocation() - Arm.Shoulder).GetSafeNormal();
			TestTrue(TEXT("Keep the hinge under a diagonal brush"), (Fit.ElbowPole ^ Axis).Z < .62);
			TestTrue(TEXT("Keep the blade on the ball"), (Grip * Fit.Hand).TransformPosition(Blade).Equals(Target, .05));
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArmTransferTest, "Rally.Body.ElbowTransfer",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FArmTransferTest::RunTest(const FString&)
	{
		// Isolate the elbow circle. Put the disc centre on the wrist so that
		// only the wrist angle, not the reach, changes as the face rolls.
		const FVector Centre(0., 0., 100. * Court::GripToBlade);
		const FTransform Grip(-Centre);
		for (const double Hz : {30., 60., 120.})
		{
			FArm Arm{ FVector(0., 0., 136.), FVector(0., .13, -1.).GetSafeNormal(),
				FVector(.72, .67, .19).GetSafeNormal(), 26.5, 22.8 };
			Arm.Out = FVector::YAxisVector;
			Arm.Forward = FVector::XAxisVector;
			double Worst = 0., Closest = Arm.Upper;
			for (int32 I = 0; I <= Hz; ++I)
			{
				// From forehand through the sternum line to backhand.
				const double T = (1. - FMath::Cos(UE_DOUBLE_PI * I / Hz)) * .5;
				const FTransform Hand(FQuat(Arm.Forward, .65 - 1.15 * T),
					Arm.Shoulder + FVector(31., 18. - 41. * T, -9.));
				const FReach Fit = FitPlayingArm(Arm, Hand, Grip);
				const FVector Elbow = ElbowFrom(Arm, Fit.Hand.GetLocation(), Fit.ElbowPole);
				const FVector Upper = Elbow.GetSafeNormal();
				if (!TestEqual(TEXT("Humerus length"), Elbow.Size(), Arm.Upper, 1.e-5)) break;
				if (!TestTrue(TEXT("Contact stays fixed"), Hand.GetLocation().Equals(Fit.Hand.GetLocation(), 1.e-5))) break;
				// The shoulder sits on the outside of the trunk. For a crossover
				// the elbow should lead in front rather than folding into it.
				Closest = FMath::Min(Closest, FMath::Max(Elbow.X, Elbow.Y));
				if (I) Worst = FMath::Max(Worst, FMath::RadiansToDegrees(FMath::Acos(Upper | Arm.LastUpper)));
				Arm.LastUpper = Upper;
				Arm.FreeTurn = 1. - FMath::Cos(16. / Hz);
			}
			AddInfo(FString::Printf(TEXT("%.0f Hz elbow clearance %.2f cm, max turn %.2f deg"), Hz, Closest, Worst));
			TestTrue(TEXT("Elbow comes around the ribs"), Closest >= 7.);
			TestTrue(TEXT("No discontinuous elbow flip"), Worst < 18.);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArmEaseTest, "Rally.Body.ArmChangesItsMindSmoothly",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FArmEaseTest::RunTest(const FString&)
	{
		// The fit may jump between two arms that are nearly as good. The drawn one has to travel, and must not drag on the racket.
		const FTransform Grip(FVector(0., 0., -100. * Court::GripToBlade));
		const FVector Rubber(0., 0., 100. * Court::GripToBlade);
		for (const double AtBall : { 0., 1. })
		for (const double Hz : { 30., 60., 120. })
		{
			FArm Arm{ FVector(0., 0., 136.), FVector(0., .13, -1.).GetSafeNormal(), FVector(.72, .67, .19).GetSafeNormal(), 26.5, 22.8 };
			Arm.Out = FVector::YAxisVector;
			Arm.Forward = FVector::XAxisVector;
			Arm.ContactWeight = AtBall;
			FArmEase Ease;
			FVector LastElbow = FVector::ZeroVector, LastGoal = FVector::ZeroVector;
			double Worst = 0., Raw = 0., Off = 0.;
			for (int32 I = 0; I < 2 * Hz; ++I)
			{
				const FTransform Hand(FQuat(Arm.Forward, .3), Arm.Shoulder + FVector(30., 6. + 10. * FMath::Sin(3. * I / Hz), -12.));
				FReach Reach;
				Reach.Hand = Hand;
				const FVector Axis = (Hand.GetLocation() - Arm.Shoulder).GetSafeNormal();
				// The choice flips four times a second between an elbow that hangs and one that sticks out.
				const bool bOut = (int32(4. * I / Hz) & 1) != 0;
				Reach.ElbowPole = FVector::VectorPlaneProject(bOut ? FVector(0., 1., -.2) : FVector(0., .3, -1.), Axis).GetSafeNormal();
				const auto Elbow = [&](const FVector& Wrist, const FVector& Pole)
				{
					const FVector D = Wrist - Arm.Shoulder;
					const double Along = (D.SizeSquared() + FMath::Square(Arm.Upper) - FMath::Square(Arm.Lower)) / (2. * D.Size());
					return Arm.Shoulder + D.GetSafeNormal() * Along + Pole * FMath::Sqrt(FMath::Max(0., FMath::Square(Arm.Upper) - Along * Along));
				};
				const FVector Goal = Elbow(Reach.Hand.GetLocation(), Reach.ElbowPole);
				FVector Slide = FVector::ZeroVector;
				Ease.Settle(Arm, Hand, Grip, Reach, Slide, 1. / Hz);
				const FVector Drawn = Elbow(Reach.Hand.GetLocation(), Reach.ElbowPole);
				if (I)
				{
					Raw = FMath::Max(Raw, FVector::Dist(Goal, LastGoal));
					Worst = FMath::Max(Worst, FVector::Dist(Drawn, LastElbow) * Hz / 60.);
				}
				Off = FMath::Max(Off, FVector::Dist((Grip * Reach.Hand).TransformPosition(Rubber), (Grip * Hand).TransformPosition(Rubber)));
				LastElbow = Drawn;
				LastGoal = Goal;
			}
			AddInfo(FString::Printf(TEXT("%s, %.0f Hz: the choice jumps %.1f cm, the elbow moves at most %.1f cm in a 60th of a second, the rubber is off by %.2f cm"),
				AtBall ? TEXT("At the ball") : TEXT("In free play"), Hz, Raw, Worst, Off));
			TestTrue(TEXT("The choice really jumps"), Raw > 10.);
			TestTrue(TEXT("The elbow travels there"), Worst < .45 * Raw);
			TestTrue(TEXT("The rubber stays where it was asked to be"), Off < .5);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHairSwingTest, "Rally.Body.HairTrails",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FHairSwingTest::RunTest(const FString&)
	{
		// A quick step to the side and a stop, at three frame rates.
		double Widest[3] = {};
		int32 Case = 0;
		for (const double Hz : { 30., 60., 120. })
		{
			FHairSwing Hair;
			double Behind = 0., Over = 0., Ahead = 0., Rest = 0.;
			for (int32 I = 0; I <= 3. * Hz; ++I)
			{
				const double Time = I / Hz, Side = 80. * FMath::SmoothStep(.2, .6, Time);
				Hair.Update(FVector(0., Side, 119.), FVector(0., Side, 97.), FVector::ForwardVector, 1. / Hz);
				if (Time < .2) Rest = FMath::Max(Rest, Hair.Tip.Size());
				if (Time < .45) Behind = FMath::Min(Behind, Hair.Tip.Y);
				else Over = FMath::Max(Over, Hair.Tip.Y);
			}
			TestTrue(TEXT("Hair hangs still on someone standing still"), Rest < 1.e-6);
			TestTrue(TEXT("It trails behind a step"), Behind < -4.);
			TestTrue(TEXT("It swings on when the body stops"), Over > 2.);
			TestTrue(TEXT("It stays within reach"), FMath::Max(-Behind, Over) < 17.);
			TestTrue(TEXT("It comes to rest"), Hair.Tip.Size() < .2);
			Widest[Case++] = -Behind;
			// Stop short, so it wants to swing forward. The back is in the way.
			for (int32 I = 0; I < Hz; ++I)
			{
				const double Forward = 60. * FMath::SmoothStep(0., .3, I / Hz);
				Hair.Update(FVector(Forward, 80., 119.), FVector(Forward, 80., 97.), FVector::ForwardVector, 1. / Hz);
				Ahead = FMath::Max(Ahead, Hair.Tip.X);
			}
			TestTrue(TEXT("It never goes through the back"), Ahead < 8.01);
			// Bend over. It falls onto the back and stays there.
			for (int32 I = 0; I < 3. * Hz; ++I)
			{
				Hair.Update(FVector(60., 80., 119.), FVector(60., 80., 97.), FVector::ForwardVector, 1. / Hz, FVector(18., 0., 4.), FVector(34., 0., 9.));
				Ahead = FMath::Max(Ahead, Hair.Tip.X);
			}
			TestTrue(TEXT("It falls onto the back of someone bending over"), Hair.Tip.X > 6. && Ahead < 8.01 && Hair.Tip.Size() < 8.5);
			const FVector Serving = Hair.Tip;
			Hair.Reset();
			Hair.Update(FVector(60., 80., 119.), FVector(60., 80., 97.), FVector::ForwardVector, 1. / Hz, FVector(18., 0., 4.), FVector(34., 0., 9.));
			TestTrue(TEXT("A cut to a held serve keeps the same silhouette"), Hair.Tip.Equals(Serving, .01));
			Hair.Update(FVector(500., 0., 119.), FVector(500., 0., 97.), FVector::ForwardVector, 1. / Hz);
			TestTrue(TEXT("A cut is not a movement"), Hair.Tip.IsNearlyZero());
		}
		AddInfo(FString::Printf(TEXT("Trails by %.1f, %.1f and %.1f cm at 30, 60 and 120 frames a second"), Widest[0], Widest[1], Widest[2]));
		TestTrue(TEXT("The same at any frame rate"), FMath::Abs(Widest[0] - Widest[2]) < 1.5);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FClothEdgeTest, "Rally.Body.ClothEdges",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FClothEdgeTest::RunTest(const FString&)
	{
		double Widest[3] = {}; int32 Case = 0;
		for (const double Hz : { 30., 60., 120. })
		{
			FClothEdge Hem;
			double Trail = 0., Carry = 0., Settled = 0.;
			for (int32 I = 0; I <= 2. * Hz; ++I)
			{
				const double Time = I / Hz;
				const FVector Offset = Hem.Update(FVector(0., 80. * FMath::SmoothStep(.2, .6, Time), 95.), 1. / Hz, 4.);
				Trail = FMath::Min(Trail, Offset.Y);
				Carry = FMath::Max(Carry, Offset.Y);
				if (Time >= 1.1) Settled = FMath::Max(Settled, Offset.Size());
			}
			TestTrue(TEXT("The hem trails a step and swings past the stop"), Trail < -1.5 && Carry > 1.5);
			TestTrue(TEXT("The hem stays close"), Trail > -4. && Carry < 4.);
			TestTrue(TEXT("The hem is at rest half a second after the stop"), Settled < .25);
			TestTrue(TEXT("A cut is not a movement"), Hem.Update(FVector::ZeroVector, 1. / Hz, 4.).IsZero());
			Widest[Case++] = -Trail;
		}
		TestTrue(TEXT("The hem moves alike at any frame rate"), FMath::Abs(Widest[0] - Widest[2]) < .5);
		// The arm hanging at the side, and drawn across the chest. The shirt always gives towards the body.
		const FVector Back(0., 0., 95.), Neck(0., 0., 130.), Shoulder(0., 17., 122.);
		for (const FVector& Elbow : { FVector(4., 24., 96.), FVector(24., 8., 110.) })
		{
			const FSleeve Sleeve = FSleeve::Fit(Shoulder, Elbow, Back, Neck);
			const FVector Arm = FMath::Lerp(Shoulder, Elbow, .6);
			TestTrue(TEXT("The shirt gives towards the spine"), (Sleeve.In | (FMath::ClosestPointOnSegment(Arm, Back, Neck) - Arm)) > 5.);
			TestTrue(TEXT("It gives straight away from the arm"), FMath::Abs(Sleeve.In | Sleeve.Along) < 1.e-6);
		}
		return true;
	}
}

#endif
