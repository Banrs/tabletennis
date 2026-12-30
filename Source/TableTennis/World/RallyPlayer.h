#pragma once

#include "GameFramework/Pawn.h"
#include "Match/Match.h"
#include "World/ClothEdge.h"
#include "World/HairSwing.h"
#include "World/Footwork.h"
#include "World/StrokeTiming.h"
#include "RallyPlayer.generated.h"

class UMaterialInstanceDynamic;
class UMaterialInterface;
class URallyMoves;
class USkeletalMeshComponent;
class UStaticMeshComponent;
struct FRallyClip;

/** One athlete: an animated body holding the one paddle that is both drawn and used to hit. */
UCLASS(Blueprintable)
class TABLETENNIS_API ARallyPlayer : public APawn
{
	GENERATED_BODY()

public:
	ARallyPlayer();
	void ResetForMatch();

	/**
	 * Court is the transform of the table's centre. Own is this player's phone, if they have one. Behind is how far the moment being
	 * drawn lies before the match's last step, and Delta is the real time since the last frame.
	 */
	void Follow(const Rally::FMatch& Match, int32 Player, const Rally::FPlayerInput* Own, const FTransform& Court, const FVector& BallOnCourt, double Behind, float Delta);

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Rally")
	TObjectPtr<USkeletalMeshComponent> Body;

	/** Held in the right hand. The mesh's origin is the grip point, its blade points along +Z and the forehand rubber faces +X. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Rally")
	TObjectPtr<UStaticMeshComponent> Paddle;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Rally")
	TObjectPtr<URallyMoves> Moves;

	/** Body materials seen from this player's camera. The last entry covers remaining slots. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Rally")
	TArray<TObjectPtr<UMaterialInterface>> ClearMaterials;
	void SetClear(bool bClear, float Delta);
	/** Lets long hair trail the body. Both skins bend it in their material. */
	void SwingHair(double Delta);

	/** A move on its way through. Two of them let one move fade into the next. */
	struct FPlaying
	{
		const FRallyClip* Clip = nullptr;
		FName Name;
		double Time = 0.;
		Rally::FStrokeTiming::FServiceWrist Wrist = {};
	};
	FPlaying Playing[2];
	Rally::FHairSwing Hair;
	/** The ready stance underneath. */
	const FRallyClip* ReadyClip = nullptr;
	/** Share of the second move, and how much either one covers the ready stance. */
	double Mix = 0., Weight = 0.;
	/** Counts the times a visible move was cut short. The rig carries its pose into the next one. */
	int32 Cuts = 0;

	/** Where the animation and the ball together want the paddle, in world space. */
	FTransform PaddleTarget = FTransform::Identity;
	FVector LookTarget = FVector::ZeroVector;
	FVector TableTop = FVector::ZeroVector;
	/** Portion of the reach taken by the stance before and after impact, in world cm. */
	FVector WeightShift = FVector::ZeroVector;
	/** Resting elbow relative to the centre of the rubber in paddle space. */
	FVector ElbowFromBlade = FVector::ZeroVector;
	/** Centimetres per second in the body's own axes. */
	FVector LocalVelocity = FVector::ZeroVector;
	FVector ToDestination = FVector::ZeroVector;
	Rally::FFootwork::EService Service = Rally::FFootwork::EService::None;
	/** How far to sink for a low ball, 0 to 1. */
	double Crouch = 0.;
	/** Watch the developing angle of the rally, in the player's axes. */
	double Tracking = 0.;
	/** Trunk pitch and roll in degrees to clear a shoulder-high return. */
	FVector2D ClearLane = FVector2D::ZeroVector;
	/** Where the current moves want the feet, this many seconds from now. */
	Rally::FFootwork::FStance StanceIn(double Ahead) const;
	bool bPointOver = false;
	/** Size compared with the body the moves were animated on. */
	double Size = 1.;
	double Clock = 0.;

	/** Moves the left hand under the ball until it is tossed. World space. The ball itself belongs to the match alone. */
	FVector PalmTarget = FVector::ZeroVector;
	double PalmWeight = 0.;
	FString Describe() const;

	/** How far the drawn blade passed from the ball as it struck it, or a negative number. */
	double ContactError = -1.;
	const FVector* ContactCentre() const { return bJustStruck ? &StruckAt : nullptr; }
	/** Weight of the swept contact in the playing-arm solve. */
	double ContactWeight = 0., ToContact = 10.;
	double FreeArc = 1.;
	/** Weight of the backhand draw during a live service toss. */
	double BackhandServe = 0.;
	/** How hard the current stroke is, 0 to 1, and the extra turn of the shoulders for it in degrees. */
	double Power = 0., Coil = 0.;
	/** The ball is wide enough to need a lunge. Decided once for each stroke. */
	bool bLunge = false;

private:
	virtual void BeginPlay() override;
	void SwingCloth();
	double ClothTime = 0.;
	Rally::FClothEdge Hem;

	/** Shares the animated pose. The solid mesh still casts shadows and holds the paddle. */
	UPROPERTY(Transient)
	TObjectPtr<USkeletalMeshComponent> ClearBody;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> ClearLooks;
	float ClearAmount = 0.f;

	enum class EStage : uint8 { Ready, Prepare, Through, Show };
	void UpdateMove(const Rally::FMatch& Match, int32 Player, const Rally::FPlayerInput* Own, double Behind, double Delta);
	void UpdatePaddle(const Rally::FMatch& Match, int32 Player, const Rally::FPlayerInput* Own, const FTransform& Court, double Behind, double Delta);
	void FollowHand(const Rally::FMatch& Match, int32 Player, const Rally::FPaddlePose& Hand, const FTransform& Court, double Behind, double Delta);
	/** Lifts the blade clear of the table on the free part of the swing, then puts the paddle there. Centre is the middle of the rubber. */
	void PlacePaddle(FVector Centre, const FQuat& Rotation, const FTransform& Court, double Skim, double Delta);
	/** Drops what is left of the last hit, so that the next one starts from the hand. */
	void ForgetPull();
	void UpdateCoil(const Rally::FPlayerBody& State, double Behind, double Delta);
	void MakeRoom(const Rally::FMatch& Match, int32 Player, const FTransform& Court, double Until, double Delta);
	void UpdateGaze(const Rally::FMatch& Match, int32 Player, const FVector& Ball, double Delta);
	bool Play(FName Name, double Time, bool bImmediate = false);
	void Transition(FName Name, double Lead);
	FTransform ClipPaddle() const;
	FTransform ClipPaddleAt(const FRallyClip& Clip, double Time) const;

	EStage Stage = EStage::Ready;
	int32 Now = 0;
	double MixSpeed = 0., WeightSpeed = 0.;
	double Pace = 1.;
	double MixFor = 0.095;
	double UntilContact = 10., OwnSince = 100.;
	double UntilPlant = 10.;
	double SinceSwing = 100., ApproachWindow = 0., LastDeadline = 10.;
	int32 MeetingId = 0;
	/** Capture the loaded racket once per committed swing. */
	int32 LoadedMeeting = 0;
	FTransform LoadedGrip = FTransform::Identity;
	FVector LoadedSpeed = FVector::ZeroVector, BladeSpeed = FVector::ZeroVector;
	double TrackingSpeed = 0., CrouchSpeed = 0., PowerRate = 0., CoilRate = 0.;
	FVector2D LeanRate = FVector2D::ZeroVector;
	double ServeRate = 0.;
	FVector Gaze = FVector::ZeroVector, GazeSpeed = FVector::ZeroVector;
	FVector LastBlade = FVector::ZeroVector, StruckAt = FVector::ZeroVector;
	FVector PhoneOffset = FVector::ZeroVector, PhoneRate = FVector::ZeroVector;
	FVector ReachOffset = FVector::ZeroVector, ArmLead = FVector::ZeroVector, ShiftRate = FVector::ZeroVector;
	double ForehandRoom = 0.;
	FVector GuardOffset = FVector::ZeroVector, GuardRate = FVector::ZeroVector;
	FQuat PhoneTurn = FQuat::Identity;
	/** Seconds the phone has been in charge of the paddle, and what was left to ease away when it took over. */
	double HandFor = 0.;
	/** 1 when the phone hits with the forehand rubber, -1 with the backhand. 0 until the hit begins. */
	double HandSide = 0.;
	FVector HandFrom = FVector::ZeroVector;
	FQuat HandTurn = FQuat::Identity;
	/** How far the hit draws the paddle away from the hand, its speed, and what is left of an earlier plan for the same hit. */
	FVector Pull = FVector::ZeroVector, PullSpeed = FVector::ZeroVector, Slip = FVector::ZeroVector, SlipRate = FVector::ZeroVector;
	FVector PullTurn = FVector::ZeroVector, PullTurnSpeed = FVector::ZeroVector, SlipTurn = FVector::ZeroVector, SlipTurnRate = FVector::ZeroVector;
	/** The plan behind it: which hit, seconds from it, and where it meets the ball. */
	int32 PullMeeting = 0;
	double PullAt = 10.;
	FVector PullPlace = FVector::ZeroVector;
	bool bJustStruck = false, bCelebrate = false, bServing = false;
};
