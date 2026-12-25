#pragma once

#include "CoreMinimal.h"

namespace Rally
{
	/** Working range for the racket rig. Flexion is measured from straight.
	 * Wrist bend is the cone angle from the skinned hand's neutral forearm,
	 * independent of pronation. All author-facing angles are degrees. */
	struct FArmLimits
	{
		static constexpr double MinFlex = 10.;
		static constexpr double MaxFlex = 144.;
		static constexpr double MaxWrist = 58.;
		static constexpr double MaxShoulder = 160.;

		static double Span(double Upper, double Lower, double Flex)
		{
			return FMath::Sqrt(Upper * Upper + Lower * Lower +
				2. * Upper * Lower * FMath::Cos(FMath::DegreesToRadians(Flex)));
		}
	};

	/** Component-space lengths in centimetres. The last joint is the wrist, not the grip. */
	struct FArm
	{
		FVector Shoulder;
		FVector ElbowPole;
		FVector ForearmInHand;
		double Upper, Lower;
		/** Out of the ribs towards the playing side, in the current pose. */
		FVector Out = FVector::ZeroVector;
		FVector Forward = FVector::ZeroVector;
		FVector LastUpper = FVector::ZeroVector;
		double FreeTurn = 2.;
		/** Share of the pendulum action, where the elbow leads above the wrist. */
		double Service = 0.;
		double LastRoll = 0., RollStep = UE_PI;
		FVector LastShaft = FVector::ZeroVector;
		/** Weight of a driving forehand before the forearm folds up. */
		double ForehandLoad = 0.;
		/** Short interval in which the forearm leads the racket on a low opening loop. */
		double Opening = 0.;
		/** Player's right in the court frame, independent of torso rotation. */
		FVector CourtRight = FVector::ZeroVector;
		/** Direction from elbow to hand in the hand's axes on the preceding pose. */
		FVector LastWrist = FVector::ZeroVector;
		/** Zero in free motion, one during the actual sweep. */
		double ContactWeight = 0.;
		/** Seconds until the racket meets the ball, negative just after, or large when nothing is planned. */
		double ToContact = 10.;
		/** Surface centre in the same mesh coordinates as the shoulder. */
		TOptional<FVector> TableTop = {};
		/** Ball centre at the swept hit in mesh space, only on the frame containing it. */
		TOptional<FVector> ImpactCentre = {};
	};

	struct FReach
	{
		FTransform Hand;
		FVector ElbowPole;
		double Bend;
	};

	/** The disc can rotate in its own plane without changing the face or the point of impact.
	 * Use that freedom to share movement between the elbow, radius and wrist.
	 */
	FReach FitPlayingArm(const FArm& Arm, const FTransform& Hand, const FTransform& GripInHand);
	FVector ShoulderGlide(const FArm& Arm, FReach& Reach, double StepIn = 0.);
	/** Finish the wrist and elbow fit at impact. Returns the shoulder
	 * translation needed for the resulting constrained hand pose. */
	FVector SupportRacket(const FArm& Arm, FReach& Reach, const FTransform& GripInHand, double StepIn, const FQuat& Previous);

	/** Palm and middle knuckle offsets from the rubber centre, in centimetres. */
	FVector FreeHandClearance(const FVector& Wrist, const FVector& Knuckle, const FVector& Normal);
	double TableLift(const FVector& Point, const FVector& Surface, double Clearance);

	/** Project a residual unreachable goal into the rig's working range.
	 * Apply after trying the contact-preserving handle rolls. */
	void LimitArm(const FArm& Arm, FTransform& Goal, const FVector& Pole);

	/** Gives the fitted arm some weight from frame to frame. Two very different elbows can suit a racket equally well, and the fit
	 * may swap between them at any moment. Only the fit's own choices are eased, never the racket it was asked for, so the
	 * racket is not late. */
	struct FArmEase
	{
		/** What the fit chose last, before easing, so that it keeps following its own course. */
		FVector FitUpper = FVector::ZeroVector, FitWrist = FVector::ZeroVector;
		FQuat FitGrip = FQuat::Identity;
		double FitRoll = 0.;

		void Reset() { *this = FArmEase(); }
		bool IsLive() const { return bLive; }
		/** Asked is the hand before fitting. Reach and Slide, the shift of the shoulder, are the fit and become what to draw. */
		void Settle(const FArm& Arm, const FTransform& Asked, const FTransform& GripInHand, FReach& Reach, FVector& Slide, double Delta);

	private:
		bool bLive = false;
		FVector Pole = FVector::ZeroVector;
		double PoleRate = 0., Roll = 0., RollRate = 0., Yield = 0., YieldRate = 0.;
		FVector Gap = FVector::ZeroVector, GapRate = FVector::ZeroVector;
		FVector Tilt = FVector::ZeroVector, TiltRate = FVector::ZeroVector;
		FVector Shift = FVector::ZeroVector, ShiftRate = FVector::ZeroVector;
	};
}
