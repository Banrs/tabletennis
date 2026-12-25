#pragma once

#if !UE_BUILD_SHIPPING

#include "BodyFrame.h"
#include "Math/RandomStream.h"

namespace Rally
{
	/**
	 * A made-up person in front of a made-up camera, for tests and for looking at the menus without one.
	 * Metres and radians. Side is to the person's own right, Away is the distance from the camera.
	 */
	struct FScriptedBody
	{
		double Side = 0., Away = 2.3;
		double Height = 1.72;
		/** Shoulders turned to the person's left, hips follow a third of the way. */
		double Turn = 0.;
		/** Bent forward from the hips, and tipped to the person's right. */
		double Bend = .25, Tip = 0.;
		/** Bent knees, metres. */
		double Low = .08;
		/** The racket arm, from hanging down to straight ahead at half a turn. */
		double Arm = .6;
		FVector Shirt = FVector(.5, .5, .5);
		/** Joints up to here are hidden, as by a table. Metres above the floor. */
		double Hidden = 0.;
	};

	struct FScriptedCamera
	{
		double Lens = 1.32, Height = .95, Tilt = .10;
		bool bMirrored = false;
		/** Spread of each joint in picture heights, new in every picture and slowly wandering. */
		double Noise = .003, Wander = .003;
		double Width = 16. / 9.;
		double Light = .5;
	};

	/** Takes pictures of them. */
	class FScriptedView
	{
	public:
		FScriptedCamera Camera;
		explicit FScriptedView(int32 Seed = 1) : Random(Seed) {}

		FSeenFrame Take(double Time, TArrayView<const FScriptedBody> People, double Delay = .06)
		{
			FSeenFrame Frame;
			Frame.Taken = Time;
			Frame.Ready = Time + Delay;
			Frame.Width = Camera.Width;
			Frame.Light = Camera.Light;
			const double Fade = Previous < 0. ? 0. : FMath::Exp(-(Time - Previous) / .35);
			Previous = Time;
			Drift.SetNum(People.Num());
			for (int32 I = 0; I < People.Num(); ++I)
			{
				for (FVector2D& D : Drift[I].At)
					D = D * Fade + FVector2D(Bell(), Bell()) * (Camera.Wander * FMath::Sqrt(1. - Fade * Fade));
				FSeenBody Body;
				if (Draw(People[I], I, Body)) Frame.Bodies.Add(Body);
			}
			return Frame;
		}

	private:
		struct FDrift { FVector2D At[int32(EJoint::Num)] = {}; };

		double Bell()
		{
			// Twelve even draws are close enough to a normal spread of one.
			double Sum = -6.;
			for (int32 I = 0; I < 12; ++I) Sum += Random.FRand();
			return Sum;
		}

		bool Draw(const FScriptedBody& P, int32 Index, FSeenBody& Body)
		{
			// The person's own axes: X to their right, Y toward the camera, Z up. Shares of height after Winter.
			const double H = P.Height;
			const FVector Pelvis(0., 0., .53 * H - P.Low);
			const FQuat Trunk = FQuat(FVector::YAxisVector, P.Tip) * FQuat(FVector::XAxisVector, -P.Bend) * FQuat(FVector::ZAxisVector, P.Turn);
			const FQuat Hips(FVector::ZAxisVector, P.Turn / 3.);
			const FVector Neck = Pelvis + Trunk.RotateVector(FVector(0., 0., .288 * H));
			FVector At[int32(EJoint::Num)];
			const auto Put = [&At](EJoint Joint, const FVector& Place) { At[int32(Joint)] = Place; };
			Put(EJoint::Root, Pelvis);
			Put(EJoint::Neck, Neck);
			Put(EJoint::Head, Neck + Trunk.RotateVector(FVector(0., .06, .11 * H)));
			for (double Hand : { -1., 1. })
			{
				const bool bRight = Hand > 0.;
				const FVector Shoulder = Neck + Trunk.RotateVector(FVector(Hand * .105 * H, 0., -.01));
				const FVector Hip = Pelvis + Hips.RotateVector(FVector(Hand * .058 * H, 0., 0.));
				const double Swing = bRight ? P.Arm : .5;
				const FVector Down = Trunk.RotateVector(FVector(Hand * .25, FMath::Sin(Swing), -FMath::Cos(Swing)).GetSafeNormal());
				const FVector Elbow = Shoulder + Down * (.186 * H);
				const FVector Knee = Hip + FVector(Hand * .06, .05 + .9 * P.Low, -.245 * H + .5 * P.Low);
				Put(bRight ? EJoint::RightShoulder : EJoint::LeftShoulder, Shoulder);
				Put(bRight ? EJoint::RightHip : EJoint::LeftHip, Hip);
				Put(bRight ? EJoint::RightElbow : EJoint::LeftElbow, Elbow);
				Put(bRight ? EJoint::RightWrist : EJoint::LeftWrist, Elbow + (Down + Trunk.RotateVector(FVector(0., .8, .2))).GetSafeNormal() * (.146 * H));
				Put(bRight ? EJoint::RightKnee : EJoint::LeftKnee, Knee);
				Put(bRight ? EJoint::RightAnkle : EJoint::LeftAnkle, FVector(Knee.X + Hand * .03, -.04, .039 * H));
			}
			const FQuat Tilted(FVector::XAxisVector, -Camera.Tilt);
			int32 Inside = 0;
			for (int32 J = 0; J < int32(EJoint::Num); ++J)
			{
				// Facing the camera. Its own right is the person's left.
				const FVector Seen = Tilted.RotateVector(FVector(-(P.Side + At[J].X), P.Away - At[J].Y, At[J].Z - Camera.Height));
				if (Seen.Y < .1) continue;
				FVector2D Place = FVector2D(Seen.X, Seen.Z) * (Camera.Lens / Seen.Y);
				if (Camera.bMirrored) Place.X = -Place.X;
				if (FMath::Abs(Place.X) > .5 * Camera.Width || FMath::Abs(Place.Y) > .5) continue;
				if (At[J].Z < P.Hidden) continue;
				++Inside;
				Body.Joints[J].At = Place + Drift[Index].At[J] + FVector2D(Bell(), Bell()) * Camera.Noise;
				Body.Joints[J].Confidence = .82;
			}
			Body.Shirt = P.Shirt;
			Body.bShirt = true;
			return Inside > 3;
		}

		FRandomStream Random;
		TArray<FDrift> Drift;
		double Previous = -1.;
	};
}

#endif
