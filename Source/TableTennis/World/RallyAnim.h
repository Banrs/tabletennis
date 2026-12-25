#pragma once

#include "Animation/AnimInstance.h"
#include "World/ArmKinematics.h"
#include "World/Footwork.h"
#include "World/RallyBody.h"
#include "RallyAnim.generated.h"

class ARallyPlayer;
class UAnimSequence;

namespace Rally
{
	/** What is left of a move that was cut short, joint by joint, in the parent's axes. */
	struct FPoseCarry
	{
		static constexpr int32 Num = 23;
		static constexpr double Time = .075;
		struct FBone
		{
			FTransform In = FTransform::Identity, Out = FTransform::Identity;
			FVector Turn = FVector::ZeroVector, TurnRate = FVector::ZeroVector, TurnSpeed = FVector::ZeroVector;
			FVector Move = FVector::ZeroVector, MoveRate = FVector::ZeroVector, MoveSpeed = FVector::ZeroVector;
		};
		FBone Bones[Num];
		int32 Seen = 0;
		double Left = 0.;
		bool bLive = false, bFresh = false;
	};
}

/** Hands the Anim Blueprint its clips, and the body rig its goals, sized to whatever body is wearing it. */
UCLASS()
class TABLETENNIS_API URallyAnim : public UAnimInstance
{
	GENERATED_BODY()

public:
	virtual void NativeInitializeAnimation() override;
	void ResetFooting() { bStanding = false; Relaxed = 0.f; Footwork = {}; }
	virtual void NativeUpdateAnimation(float Delta) override;

	UPROPERTY(BlueprintReadOnly, Category = "Rally") FRallyBodyPose Pose;

	UPROPERTY(BlueprintReadOnly, Category = "Rally") TObjectPtr<UAnimSequence> ReadyMove;
	UPROPERTY(BlueprintReadOnly, Category = "Rally") TObjectPtr<UAnimSequence> FirstMove;
	UPROPERTY(BlueprintReadOnly, Category = "Rally") TObjectPtr<UAnimSequence> SecondMove;
	UPROPERTY(BlueprintReadOnly, Category = "Rally") float ReadyTime = 0.f;
	UPROPERTY(BlueprintReadOnly, Category = "Rally") float FirstTime = 0.f;
	UPROPERTY(BlueprintReadOnly, Category = "Rally") float SecondTime = 0.f;
	/** Share of the second move, then how much the two cover the ready stance. */
	UPROPERTY(BlueprintReadOnly, Category = "Rally") float MoveMix = 0.f;
	UPROPERTY(BlueprintReadOnly, Category = "Rally") float MoveWeight = 0.f;

	int32 StepsLanded() const { return Footwork.Landed; }
	/** Error at the rubber centre, independent of rotation around its normal. */
	double GripGap() const;
	double WristBend(bool bPlaying = true) const;

	Rally::FFootwork Footwork;
	/** Measured in the actual game skin. The shared animation skeleton has longer feet. */
	FVector AnkleToBall[2] = {};
	double SoleHeight[2] = {};
	double Leg = 85., UpperArm = 28., LowerArm = 24.;
	FVector ForearmAxis = FVector::ForwardVector;
	FVector FreeForearmAxis = FVector::ForwardVector;
	FVector Fingers = FVector::ZeroVector, PalmUp = FVector::UpVector;
	/** Centre of the playing surface in the mesh's axes. */
	FVector TableTop = FVector::ZeroVector;
	/** Last completed component-space pose, captured before the worker starts. */
	FVector PreviousPelvis = FVector::ZeroVector;
	FVector PreviousHead = FVector::ZeroVector;
	FVector PreviousUpper = FVector::ZeroVector;
	FQuat PreviousGrip = FQuat::Identity;
	/** Seconds since the last pose, whether to start afresh, and how many moves have been cut short so far. */
	double Step = 0.;
	bool bRestart = true;
	int32 Cuts = 0;
	/** Written by the rig alone, once a frame, while the game thread waits. */
	mutable Rally::FArmEase ArmEase;
	mutable Rally::FPoseCarry PoseCarry;
	double FreeTurn = 2.;
	double HipInertia = 0.;
	double HipRiseLimit = 0.;
	double Service = 0.;
	double ContactWeight = 0., ToContact = 10.;
	double FreeArc = 1.;
	TOptional<FVector> ImpactCentre;
	double RollStep = 0.;
	double ForehandLoad = 0.;
	double Counterbalance = 0.;
	double FreeArmSpread = 0., HighLoop = 0.;
	double Opening = 0.;
	double HighBackhand = 0.;

private:
	void Measure();

	UPROPERTY(Transient)
	TObjectPtr<ARallyPlayer> Player;
	/** The paddle as held, relative to the hand bone. */
	FTransform PaddleInHand;
	FVector LastPlace = FVector::ZeroVector, LastVelocity = FVector::ZeroVector, Push = FVector::ZeroVector;
	float Relaxed = 0.f;
	bool bMeasured = false, bStanding = false;
};
