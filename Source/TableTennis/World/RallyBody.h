#pragma once

#include "Units/RigUnit.h"
#include "RallyBody.generated.h"

/** Where one foot stands. Component space, centimetres and degrees. */
USTRUCT(BlueprintType)
struct TABLETENNIS_API FRallyFoot
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Rally") FVector Ground = FVector::ZeroVector;
	/** Height of a step, and how far the foot has turned from the way the clip points it. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Rally") float Raise = 0.f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Rally") float Turn = 0.f;
};

/** What the match adds to the animated pose this frame. Component space, centimetres. */
USTRUCT(BlueprintType)
struct TABLETENNIS_API FRallyBodyPose
{
	GENERATED_BODY()

	/** Off leaves the animation as it is. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Rally") bool bActive = false;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Rally") FRallyFoot FootLeft;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Rally") FRallyFoot FootRight;
	/** Moves the hips from where the clip has them over the feet. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Rally") FVector HipShift = FVector::ZeroVector;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Rally") FQuat Lean = FQuat::Identity;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Rally") FTransform HandRight;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Rally") float HandWeight = 1.f;
	/** Rigid grip and the centre of the ball carried on the open left palm. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Rally") FTransform GripInHand;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Rally") FVector PalmTarget = FVector::ZeroVector;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Rally") float PalmWeight = 0.f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Rally") FVector Look = FVector(0., 300., 120.);
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Rally") float LookWeight = 0.f;
};

/** Reads what the player's animation wants from the body this frame. In the rig editor it gives the defaults. */
USTRUCT(meta = (DisplayName = "Rally Goals", Category = "Rally", NodeColor = "0.1 0.45 0.4"))
struct TABLETENNIS_API FRigUnit_RallyGoals : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	virtual void Execute() override;

	UPROPERTY(meta = (Output)) FRallyBodyPose Pose;
};

/** Stands the animated body on its planted feet and brings the hand close to the paddle. Full Body IK finishes the reach. */
USTRUCT(meta = (DisplayName = "Rally Stance", Category = "Rally", NodeColor = "0.1 0.45 0.4"))
struct TABLETENNIS_API FRigUnit_RallyStance : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	virtual void Execute() override;

	UPROPERTY(meta = (Input)) FRallyBodyPose Pose;
	UPROPERTY(meta = (Output)) FTransform HandRight;
	UPROPERTY(meta = (Output)) FTransform FootLeft;
	UPROPERTY(meta = (Output)) FTransform FootRight;
};

/** Spreads the twist of the wrists, shoulders, hips and ankles along the limbs, so the skin does not pinch. */
USTRUCT(meta = (DisplayName = "Rally Twist", Category = "Rally", NodeColor = "0.1 0.45 0.4"))
struct TABLETENNIS_API FRigUnit_RallyTwist : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	virtual void Execute() override;
};
