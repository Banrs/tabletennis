#pragma once

#include "CoreMinimal.h"

namespace Rally
{
	/** Left and right are the person's own. */
	enum class EJoint : uint8
	{
		Head, Neck, Root, LeftShoulder, RightShoulder, LeftHip, RightHip,
		LeftElbow, RightElbow, LeftWrist, RightWrist, LeftKnee, RightKnee, LeftAnkle, RightAnkle, Num
	};

	struct FSeenJoint
	{
		/** In picture heights from the middle of the picture. X to the right, Y up. */
		FVector2D At = FVector2D::ZeroVector;
		/** 0 means the joint was not found. */
		double Confidence = 0.;
	};

	/** One person in one picture. */
	struct FSeenBody
	{
		FSeenJoint Joints[int32(EJoint::Num)];
		/** Average brightness and colour of the shirt, each 0 to 1. Tells two people apart after one hid the other. */
		FVector Shirt = FVector::ZeroVector;
		bool bShirt = false;

		const FSeenJoint& operator[](EJoint Joint) const { return Joints[int32(Joint)]; }
		FSeenJoint& operator[](EJoint Joint) { return Joints[int32(Joint)]; }
	};

	/** All that is kept of a picture. The picture itself never leaves the camera code. */
	struct FSeenFrame
	{
		/** When it was taken and when the poses were ready, on the clock of FPlatformTime::Seconds. */
		double Taken = 0., Ready = 0.;
		/** Width of the picture in heights. */
		double Width = 16. / 9.;
		/** Average brightness, 0 to 1. */
		double Light = .5;
		TArray<FSeenBody, TInlineAllocator<4>> Bodies;
	};
}
