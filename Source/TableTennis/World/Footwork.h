#pragma once

#include "CoreMinimal.h"

namespace Rally
{
	/**
	 * Keeps each foot still on the ground until the body has moved far enough to need a step.
	 * World space, centimetres. The left foot is 0 and the right foot is 1.
	 */
	struct TABLETENNIS_API FFootwork
	{
		enum class EService { None, Set, Hold, Open };
		/** Yaw of each foot from straight ahead when a move does not say. */
		static constexpr double ReadyYaw[2] = { -14., 20. };

		struct FFoot
		{
			FVector Position = FVector::ZeroVector;
			double Yaw = 0.;
			/** Height above the ground and how far the step has come, 0 to 1. Not stepping when negative. */
			double Raised = 0., Progress = -1.;
			FVector From = FVector::ZeroVector, To = FVector::ZeroVector;
			/** World velocity of the travelling forefoot, zero when loaded. */
			FVector Velocity = FVector::ZeroVector;
			double FromYaw = 0., ToYaw = 0., Duration = 0.2, Lift = 4.;
			double Rested = 0.;
			/** A sideways shuffle and a turn into service have different paths.
			 * Keep the path chosen at takeoff through the landing. */
			bool bShuffle = true;
			bool IsStepping() const { return Progress >= 0.; }
		};

		/** Forefoot contact points ahead and to the right of the body in centimetres, and planted shoe headings. */
		struct FStance
		{
			FVector2D Place[2] = { FVector2D(5., -30.), FVector2D(-12., 30.) };
			double Yaw[2] = { ReadyYaw[0], ReadyYaw[1] };
			/** Seconds to our stroke, negative during recovery. No deadline while in guard. */
			double UntilContact = 10.;
			EService Service = EService::None;
			/** World offset to the landing centre, independent of the moving hips. */
			FVector Travel = FVector::ZeroVector;
			double Width() const { return FMath::Max(20., FVector2D::Distance(Place[0], Place[1])); }
		};

		FFoot Feet[2];
		/** Translation of the pelvis as a shoe unloads, lands, and accepts weight. */
		FVector Transfer = FVector::ZeroVector;
		/** How many steps have landed so far. */
		int32 Landed = 0;
		void Reset(const FTransform& Body, const FStance& Stance);
		/** The stance may change from frame to frame. A foot steps once its place has moved far enough away. */
		void Update(const FTransform& Body, const FVector& Velocity, const FStance& Stance, double Delta);

	private:
		void Advance(const FTransform& Body, const FVector& Velocity, const FStance& Wanted, double Delta);
		void Begin(FFoot& Foot, const FVector& To, double Yaw, double Speed, double Left, bool bShuffle);
		void SwingFoot(int32 Index, const FVector& Right, double Width, double Remaining, double Delta);
	};
}
