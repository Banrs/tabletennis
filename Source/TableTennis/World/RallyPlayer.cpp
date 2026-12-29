#include "World/RallyPlayer.h"

#include "AnimationRuntime.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "World/Glide.h"
#include "World/RallyAnim.h"
#include "World/RallyMoves.h"

using namespace Rally;

namespace
{
	/** Grip to the centre of the blade, and the centre of the ball to the middle of the wood. Centimetres. */
	constexpr double BladeCentre = 100. * Court::GripToBlade;
	constexpr double BallToWood = 100. * Court::ContactOffset;
	/** How quickly one move fades into another, and into and out of the ready stance. Seconds. */
	constexpr double MixTime = 0.090, RiseTime = 0.080, RestTime = 0.12;

	FStrokeTiming Timing(const FRallyClip& Clip, EStroke Kind = EStroke::Auto, bool bOpening = false)
	{
		return { Clip.Backswing, Clip.Contact, Clip.Follow, Clip.Length, Kind, bOpening };
	}

	FName ClipName(const FPlayerBody& State, bool bForehand, bool bLunge, bool bStruck, bool bLoadCut = false)
	{
		static const FName Forehand[] = { TEXT("fh_drive"), TEXT("fh_loop"), TEXT("fh_block"), TEXT("fh_push"),
			TEXT("fh_smash"), TEXT("serve"), TEXT("fh_chop"), TEXT("fh_flick"), TEXT("fh_lob") };
		static const FName Backhand[] = { TEXT("bh_drive"), TEXT("bh_loop"), TEXT("bh_block"), TEXT("bh_push"),
			TEXT("bh_smash"), TEXT("serve"), TEXT("bh_chop"), TEXT("bh_flick"), TEXT("bh_lob") };
		static_assert(UE_ARRAY_COUNT(Forehand) == int32(EStroke::Auto) && UE_ARRAY_COUNT(Forehand) == UE_ARRAY_COUNT(Backhand));
		EStroke Stroke = State.Stroke;
		if ((!bStruck && Stroke == EStroke::Serve) || Stroke == EStroke::Auto) Stroke = EStroke::Drive;
		if (bLoadCut || (State.bOpening && (Stroke == EStroke::Loop || Stroke == EStroke::Drive)))
		{
			const double X = State.Meeting.bValid ? State.Meeting.Position.X :
				bStruck ? State.StrikePoint.X : State.Plan.Position.X;
			if (FMath::Abs(X) < Court::HalfLength - .02) return bForehand ? TEXT("fh_flick") : TEXT("bh_flick");
			return bForehand ? TEXT("fh_open_loop") : TEXT("bh_open_loop");
		}
		if (bLunge && bForehand && Stroke == EStroke::Drive) return TEXT("fh_lunge");
		return (bForehand ? Forehand : Backhand)[int32(Stroke)];
	}

	FVector BladeOf(const FTransform& Grip) { return Grip.GetLocation() + Grip.GetUnitAxis(EAxis::Z) * BladeCentre; }

	// A changing target can pass the half-turn during the flight of the
	// hand. Both arcs end on the same rubber. Near that ambiguity keep
	// travelling on the arc already in progress, including on recovery.
	FQuat TurnGrip(const FQuat& Start, const FQuat& End, double Alpha, const FQuat& Previous)
	{
		const FQuat Short = FQuat::Slerp(Start, End, Alpha);
		const double Dot = Start | End;
		if (FMath::Abs(Dot) >= .37) return Short;
		const FQuat Long = FQuat::SlerpFullPath(Start, Dot > 0. ? End * -1. : End, Alpha);
		return FMath::Abs(Previous | Long) > FMath::Abs(Previous | Short) ? Long : Short;
	}

	// Work in player axes about the rubber centre. A late change of wing
	// blends the two drawn poses before we take over for the swept hit.
	FTransform ShapeGrip(FName Name, const FRallyClip& Clip, double Time, const FTransform& Grip,
		const FQuat& Axes, double Scale, double Power)
	{
		const bool bOpening = Name == TEXT("fh_open_loop");
		const bool bLoop = bOpening || Name == TEXT("fh_loop");
		const bool bDrive = Name == TEXT("fh_drive") || Name == TEXT("fh_lunge");
		const bool bBackLoop = Name == TEXT("bh_open_loop") || Name == TEXT("bh_loop");
		const bool bBackSmash = Name == TEXT("bh_smash");
		if (Name == TEXT("bh_chop"))
		{
			// Chamber outside the cheek, keeping the high edge in front
			// of the chin until the forearm starts cutting down.
			const double Up = FMath::SmoothStep(.04, double(Clip.Backswing) - .04, Time)
				* (1. - FMath::SmoothStep(double(Clip.Backswing) + .04, double(Clip.Contact), Time));
			FTransform Raised = Grip;
			Raised.AddToTranslation(Axes.RotateVector(FVector(16., -10., 0.)) * (Scale * Up));
			return Raised;
		}
		const bool bFlick = Name == TEXT("bh_flick");
		const bool bOut = bBackLoop || bFlick || Name == TEXT("bh_drive");
		if (!(bLoop || bDrive || bOut || bBackSmash)) return Grip;

		const double Back = Clip.Backswing, Hit = Clip.Contact, Finish = Clip.Follow;
		const double Draw = FMath::SmoothStep(.18 * Back, .93 * Back, Time)
			* (1. - FMath::SmoothStep(Back - .036, Hit - .018, Time));
		const double Fold = FMath::SmoothStep(Hit, Finish, Time)
			* (1. - FMath::SmoothStep(Finish, double(Clip.Length) - .04, Time));
		const double Return = FMath::SmoothStep(Finish, Finish + .105, Time)
			* (1. - FMath::SmoothStep(Finish + .105, double(Clip.Length), Time));
		FVector Offset;
		FQuat Turn;
		if (bLoop || bDrive)
		{
			// Turn the hitting shoulder over the rear leg with the tip
			// trailing the hand. The forearm folds across the brow later.
			const FVector Load = bOpening ? FVector(-25., 7., -3.) :
				bLoop ? FVector(-17., 2., -3.) : FVector(-10., 3., 0.);
			const FVector Wrap = bLoop ? FVector(-2., bOpening ? -12. : -17., 1.) : FVector(-4., -11., -6.);
			// A harder stroke comes from further back and finishes further round, up by the other shoulder.
			// The loop against backspin already winds up all the way.
			const double More = bOpening ? .25 * Power : Power;
			Offset = Draw * (1. + 1.1 * More) * Load + Fold * (Wrap + More * FVector(-6., -14., 12.)) + Return * FVector(-14., 5., 1.);
			if (bOpening)
			{
				// The legs drive first. Bring the hand around the hip while
				// it is still low, reserving the upward brush for the player.
				const double Lead = FMath::SmoothStep(Back - .015, Back + .10, Time)
					* (1. - FMath::SmoothStep(Back + .10, Hit, Time));
				Offset += Lead * FVector(16., -9., -5.5);
			}
			Turn = FQuat(FVector::UpVector, Draw * (bLoop ? .44 : .33) + Fold * .94);
		}
		else if (bBackSmash)
		{
			// Raise the elbow before the high ball reaches the shoulder.
			Offset = Draw * FVector(2., -11., 11.);
			Turn = FQuat::Identity;
		}
		else if (bFlick)
		{
			Offset = Fold * FVector(-4., 26., 6.);
			Turn = FQuat::Identity;
		}
		else
		{
			// Backhands unwind in front of the body from the opposite
			// hip. Leave room for the elbow to extend without reaching.
			Offset = Draw * (FVector(3., -5., bBackLoop ? -3. : 0.) + Power * FVector(0., -9., -6.))
				+ Fold * ((bBackLoop ? FVector(-20., 39., 0.) : FVector(-8., 34., -3.)) + Power * FVector(4., 8., 8.));
			Turn = FQuat(FVector::UpVector, -.25 * Draw);
		}
		const double Roll = (bLoop || bDrive) ? .66 * Fold : 0.;
		FQuat Rotation = (Axes * Turn * Axes.Inverse() * Grip.GetRotation() * FQuat(FVector::ForwardVector, Roll)).GetNormalized();
		if (bOut)
		{
			// Open out past the playing shoulder, the tip up and out and the rubber still facing the table.
			const FQuat Out = FRotationMatrix::MakeFromXZ(FVector(-.68, -.30, .66), FVector(.46, .55, .69)).ToQuat();
			Rotation = FQuat::Slerp(Rotation, Axes * Out, Fold);
		}
		return FTransform(Rotation, BladeOf(Grip) + Axes.RotateVector(Offset * Scale) - Rotation.GetAxisZ() * BladeCentre);
	}
}

ARallyPlayer::ARallyPlayer()
{
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Body = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Body"));
	Body->SetupAttachment(RootComponent);
	Body->SetRelativeRotation(FRotator(0., -90., 0.));
	Paddle = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Paddle"));
	Paddle->SetupAttachment(Body, TEXT("hand_r"));
	Paddle->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	// The body is solved after the match has moved.
	Body->PrimaryComponentTick.TickGroup = TG_PostPhysics;
	Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Body->SetCastHiddenShadow(true);
	Body->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	Body->bEnableUpdateRateOptimizations = false;
}

void ARallyPlayer::BeginPlay()
{
	Super::BeginPlay();
	// Contact has to follow the finished swing, including the last arm correction.
	Body->RegisterOnBoneTransformsFinalizedDelegate(
		FOnBoneTransformsFinalizedMultiCast::FDelegate::CreateUObject(this, &ARallyPlayer::SwingCloth));
}

void ARallyPlayer::ResetForMatch()
{
	SetClear(false, 0.f);
	// A menu cut starts a fresh pose. Keep the asset bindings and rig measurements.
	Playing[0] = Playing[1] = {};
	ReadyClip = nullptr;
	Stage = EStage::Ready;
	Now = MeetingId = LoadedMeeting = 0;
	LoadedSpeed = BladeSpeed = FVector::ZeroVector;
	PaddleTarget = FTransform::Identity;
	Mix = Weight = MixSpeed = WeightSpeed = Clock = PalmWeight = 0.;
	Crouch = Tracking = CrouchSpeed = TrackingSpeed = ApproachWindow = 0.;
	BackhandServe = ServeRate = 0.;
	ClearLane = LeanRate = FVector2D::ZeroVector;
	Power = Coil = PowerRate = CoilRate = HandFor = 0.;
	Pace = 1.;
	MixFor = MixTime;
	UntilContact = UntilPlant = LastDeadline = 10.;
	OwnSince = SinceSwing = 100.;
	ContactError = -1.;
	Gaze = GazeSpeed = PhoneOffset = PhoneRate = FVector::ZeroVector;
	ReachOffset = WeightShift = ArmLead = ShiftRate = FVector::ZeroVector;
	ForehandRoom = 0.;
	GuardOffset = GuardRate = FVector::ZeroVector;
	ForgetPull();
	PhoneTurn = FQuat::Identity;
	Hair.Reset();
	Hem = {};
	ClothTime = 0.;
	bPointOver = bLunge = bJustStruck = bCelebrate = bServing = false;
	if (URallyAnim* Anim = Cast<URallyAnim>(Body->GetAnimInstance())) Anim->ResetFooting();
}

void ARallyPlayer::ForgetPull()
{
	Pull = PullSpeed = Slip = SlipRate = PullTurn = PullTurnSpeed = SlipTurn = SlipTurnRate = FVector::ZeroVector;
	PullMeeting = 0;
}

void ARallyPlayer::SetClear(bool bClear, float Delta)
{
	const float Target = bClear && !ClearMaterials.IsEmpty() ? 1.f : 0.f;
	const float Next = Delta > 0.f ? FMath::FInterpConstantTo(ClearAmount, Target, Delta, 6.f) : Target;
	if (Next == ClearAmount) return;

	if (!ClearBody)
	{
		if (!Body->GetSkeletalMeshAsset() || ClearMaterials.Contains(nullptr)) return;
		ClearBody = NewObject<USkeletalMeshComponent>(this, TEXT("ClearBody"));
		ClearBody->SetupAttachment(Body);
		ClearBody->SetSkinnedAssetAndUpdate(Body->GetSkeletalMeshAsset());
		ClearBody->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		ClearBody->SetCastShadow(false);
		ClearBody->SetVisibleInRayTracing(false);
		ClearBody->SetOnlyOwnerSee(true);
		// The clear materials use the frontmost skin depth to suppress overlapping layers.
		ClearBody->SetRenderCustomDepth(true);
		ClearBody->SetTranslucentSortPriority(-10);
		ClearBody->SetLeaderPoseComponent(Body);
		for (UMaterialInterface* Material : ClearMaterials)
		{
			ClearLooks.Add(UMaterialInstanceDynamic::Create(Material, this));
		}
		// Match the solid skin's clearance and movement on the camera-facing copy.
		const TArray<FName> Slots = Body->GetMaterialSlotNames();
		for (int32 Slot = 0; Slot < ClearBody->GetNumMaterials(); ++Slot)
		{
			const int32 Index = FMath::Min(Slot, ClearMaterials.Num() - 1);
			UMaterialInstanceDynamic* Look = ClearLooks[Index];
			const FString Name = Slots.IsValidIndex(Slot) ? Slots[Slot].ToString() : FString();
			const bool bSkin = Name.EndsWith(TEXT("_Skin")), bHair = Name.EndsWith(TEXT("_Hair"));
			const bool bCloth = Name.EndsWith(TEXT("_Satin"));
			if (bSkin || bHair || bCloth)
			{
				Look = UMaterialInstanceDynamic::Create(ClearMaterials[Index], this);
				Look->SetScalarParameterValue(bSkin ? TEXT("SkinSlot") : bHair ? TEXT("Tail") : TEXT("ClothSlot"), 1.f);
				ClearLooks.Add(Look);
			}
			ClearBody->SetMaterial(Slot, Look);
		}
		ClearBody->RegisterComponent();
	}

	ClearAmount = Next;
	const bool bVisible = ClearAmount > 0.f;
	Body->SetOwnerNoSee(bVisible);
	ClearBody->SetVisibility(bVisible);
	for (UMaterialInstanceDynamic* Look : ClearLooks)
	{
		Look->SetScalarParameterValue(TEXT("Clear"), FMath::SmoothStep(0.f, 1.f, ClearAmount));
	}
}

void ARallyPlayer::SwingCloth()
{
	if (!Body->GetSkeletalMeshAsset()) return;
	const double Delta = Clock - ClothTime;
	ClothTime = Clock;
	const bool bSleeves = Body->GetMaterialIndex(TEXT("Teo_Satin")) != INDEX_NONE;
	const FVector Bottom = Hem.Update(Body->GetSocketLocation(TEXT("pelvis")), Delta, bSleeves ? 1.8 : 4.);
	FSleeve Left, Right;
	if (bSleeves)
	{
		const FVector Back = Body->GetSocketLocation(TEXT("spine_02")), Neck = Body->GetSocketLocation(TEXT("neck_01"));
		Left = FSleeve::Fit(Body->GetSocketLocation(TEXT("upperarm_l")), Body->GetSocketLocation(TEXT("lowerarm_l")), Back, Neck);
		Right = FSleeve::Fit(Body->GetSocketLocation(TEXT("upperarm_r")), Body->GetSocketLocation(TEXT("lowerarm_r")), Back, Neck);
	}
	// Both views read the same numbers. The first eight floats belong to the ponytail.
	for (USkeletalMeshComponent* Skin : { Body.Get(), ClearBody.Get() })
	{
		if (!Skin) continue;
		Skin->SetCustomPrimitiveDataVector3(8, Bottom);
		int32 At = 12;
		for (const FSleeve& Sleeve : { Left, Right })
		{
			for (const FVector& Value : { Sleeve.Shoulder, Sleeve.Along, Sleeve.In })
			{
				Skin->SetCustomPrimitiveDataVector3(At, Value);
				At += 4;
			}
		}
	}
}

void ARallyPlayer::SwingHair(double Delta)
{
	const USkeletalMesh* Mesh = Body->GetSkeletalMeshAsset();
	if (!Mesh) return;
	const FReferenceSkeleton& Bones = Mesh->GetRefSkeleton();
	const int32 Lower = Bones.FindBoneIndex(TEXT("spine_03")), Upper = Bones.FindBoneIndex(TEXT("spine_05"));
	if (Lower == INDEX_NONE || Upper == INDEX_NONE) return;
	// The tail hangs from the nape to the waist, held by the two ends of the chest in equal parts.
	const FTransform Binds[] = { FAnimationRuntime::GetComponentSpaceTransformRefPose(Bones, Lower), FAnimationRuntime::GetComponentSpaceTransformRefPose(Bones, Upper) };
	const FTransform Poses[] = { Body->GetSocketTransform(TEXT("spine_03")), Body->GetSocketTransform(TEXT("spine_05")) };
	const auto Held = [&](const FVector& At)
	{
		return .5 * (Poses[0].TransformPosition(Binds[0].InverseTransformPosition(At)) + Poses[1].TransformPosition(Binds[1].InverseTransformPosition(At)));
	};
	const FVector RootBind(0., -16., 145.), MiddleBind(0., -18.5, 119.), TipBind(0., -19., 97.);
	const FVector Root = Held(RootBind), Middle = Held(MiddleBind), Tip = Held(TipBind);
	const FVector Forward = (Held(FVector(0., 10., 119.)) - Held(FVector(0., -10., 119.))).GetSafeNormal();
	const FVector Level = FVector(Forward.X, Forward.Y, 0.).GetSafeNormal();
	const auto Fall = [&](const FVector& Bind, const FVector& Now)
	{
		const FVector Hang = Bind - RootBind;
		return Root + Level * Hang.Y + FVector::UpVector * Hang.Z - Now;
	};
	Hair.Update(Middle, Tip, Forward, Delta, Fall(MiddleBind, Middle), Fall(TipBind, Tip));
	for (USkeletalMeshComponent* Skin : { Body.Get(), ClearBody.Get() })
	{
		if (!Skin) continue;
		Skin->SetCustomPrimitiveDataVector3(0, Hair.Middle);
		Skin->SetCustomPrimitiveDataVector3(4, Hair.Tip);
	}
}

bool ARallyPlayer::Play(FName Name, double Time, bool bImmediate)
{
	if (!Moves) return false;
	if (!bImmediate && Weight > 0.025 && FMath::Abs(Mix - Now) * Weight > 0.06) return false;
	const FRallyClip* Clip = Moves->Find(Name);
	if (!Clip) return false;
	const double Showing = (Now == 1 ? 1. - Mix : Mix) * Weight;
	Now = 1 - Now;
	if (Playing[Now].Clip && Showing > .02) ++Cuts;
	Playing[Now] = { Clip, Name, Time };
	MixFor = MixTime;
	if (Weight < 0.025)
	{
		Mix = Now;
		MixSpeed = 0.;
	}
	return true;
}

void ARallyPlayer::Transition(FName Name, double Lead)
{
	const FPlaying Was = Playing[Now];
	if (Was.Name == Name && Stage == EStage::Prepare) return;
	if (!Play(Name, 0., Lead < 0.08)) return;
	if (Stage == EStage::Prepare && Was.Clip && Was.Clip->Contact > 0.)
	{
		// Preserve the phase of the kinetic chain if a drive develops into a loop.
		const FRallyClip& Next = *Playing[Now].Clip;
		const double Load = FMath::Clamp(Was.Time / FMath::Max(0.01f, Was.Clip->Backswing), 0., 1.);
		const double Forward = FMath::Clamp((Was.Time - Was.Clip->Backswing) / FMath::Max(0.01f, Was.Clip->Contact - Was.Clip->Backswing), 0., 1.);
		Playing[Now].Time = Next.Backswing * Load + (Next.Contact - Next.Backswing) * Forward;
	}
	MixFor = FMath::Clamp(Lead * 0.52, 0.045, 0.11);
	Stage = EStage::Prepare;
}

FFootwork::FStance ARallyPlayer::StanceIn(double Ahead) const
{
	FFootwork::FStance Result;
	Result.UntilContact = UntilPlant;
	Result.Service = Service;
	Result.Travel = ToDestination;
	if (!ReadyClip || ReadyClip->LeftFoot.IsEmpty()) return Result;
	const FTransform& Mesh = Body->GetRelativeTransform();
	const double Yaw = Mesh.Rotator().Yaw;
	// Step in with the playing foot. A wide defensive stance leaves
	// the hips too low to lean over the end of the table.
	const FVector End = GetActorTransform().InverseTransformPositionNoScale(TableTop);
	const double Step = (1. - FMath::SmoothStep(147., 178., End.X)) *
		(1. - FMath::SmoothStep(84., 124., FMath::Abs(End.Y)));
	const double Share = Now == 1 ? Mix : 1. - Mix;
	const FPlaying& New = Playing[Now];
	const FPlaying& Old = Playing[1 - Now];
	const auto Blend = [](const FVector& A, const FVector& B, double T)
	{
		return FVector(FMath::Lerp(A.X, B.X, T), FMath::Lerp(A.Y, B.Y, T), A.Z + FMath::FindDeltaAngleDegrees(A.Z, B.Z) * T);
	};
	for (int32 F = 0; F < 2; ++F)
	{
		FVector Foot = ReadyClip->FootAt(F, Clock + Ahead);
		if (Weight > 0. && New.Clip && New.Clip->LeftFoot.Num())
		{
			FVector Move = New.Clip->FootAt(F, New.Time + Ahead);
			if (Share < 1. && Old.Clip && Old.Clip->LeftFoot.Num()) Move = Blend(Move, Old.Clip->FootAt(F, Old.Time + Ahead), 1. - Share);
			Foot = Blend(Foot, Move, Weight);
		}
		// Pick the landing once. The raw clip beneath the feet continues
		// to supply the heel roll and the knee directions through the step.
		if (Ahead > 0.)
		{
			if (Service == FFootwork::EService::Open) Foot = ReadyClip->FootAt(F, Clock + Ahead);
			else if (bServing && New.Clip && New.Name == TEXT("serve")) Foot = New.Clip->FootAt(F, New.Clip->Toss);
		}
		const FVector Place = Mesh.TransformVectorNoScale(FVector(Foot.X, Foot.Y, 0.)) * Size;
		const FVector2D In = (F == 0 ? FVector2D(-16., -23.) : FVector2D(9., 23.)) * Size;
		Result.Place[F] = FMath::Lerp(FVector2D(Place.X, Place.Y), In, .90 * Step);
		Result.Yaw[F] = FMath::UnwindDegrees(Foot.Z + Yaw);
	}
	return Result;
}

FTransform ARallyPlayer::ClipPaddleAt(const FRallyClip& Clip, double Time) const
{
	FTransform Local = Clip.PaddleAt(Time);
	Local.ScaleTranslation(Size);
	return Local * Body->GetComponentTransform();
}

FTransform ARallyPlayer::ClipPaddle() const
{
	FTransform Base = ReadyClip ? ClipPaddleAt(*ReadyClip, Clock) : Body->GetComponentTransform();
	if (!Playing[Now].Clip || Weight <= 0.) return Base;
	const FPlaying& Current = Playing[Now];
	const FPlaying& Last = Playing[1 - Now];
	const auto Draw = [&](const FPlaying& Motion)
	{
		return ShapeGrip(Motion.Name, *Motion.Clip, Motion.Time, ClipPaddleAt(*Motion.Clip, Motion.Time), GetActorQuat(), Size, Power);
	};
	FTransform Move = Draw(Current);
	const double OldShare = Now == 1 ? 1. - Mix : Mix;
	if (OldShare > 0. && Last.Clip) Move.BlendWith(Draw(Last), float(OldShare));
	Base.BlendWith(Move, float(Weight));
	return Base;
}

void ARallyPlayer::UpdateMove(const FMatch& Match, int32 Player, const FPlayerInput* Own, double Behind, double Delta)
{
	const FPlayerBody& State = Match.Bodies[Player];
	const FMeeting& Meeting = State.Meeting;
	const FPlaying Before = Playing[Now];
	const int32 Slot = Now;
	const double In = Meeting.In + Behind;
	const bool bRead = Match.HasRead(Player);
	const double Until = Meeting.bValid ? In : bRead ? Match.Real(State.Plan.Time) + Behind : 10.;
	const double Draw = Own ? Own->Pose.Draw : 0.;
	const bool bPulled = Own && Draw > 0.05 && State.SinceStrike > 0.26;
	const bool bLongCut = bRead && State.Plan.bUnderspin && State.Plan.bLeavesTable &&
		FMath::Abs(State.Plan.Position.X) >= Court::HalfLength - .02 && State.Plan.Position.Z < .43;
	// A phone often sends a small forward peak as the hand drops. Do not
	// re-chamber for that provisional block while the loop is loading.
	const bool bLoadCut = bLongCut && !Meeting.bCommitted &&
		(!Meeting.bValid || (Own && (State.Stroke == EStroke::Drive || (In > .115 && State.Stroke == EStroke::Block))));
	const bool bWing = bRead || Meeting.bValid || !Own ? State.bForehand : Own->Pose.Face.X > 0.;
	const bool bOpening = bLoadCut || State.bOpening;
	const EStroke Kind = bOpening ? EStroke::Loop : State.Stroke;
	const FName Setup = ClipName(State, bWing, false, false, bLoadCut);
	// A rival commits once per read. After a missed sweep the remainder
	// of the flight is recovery, even if the ball is still above the floor.
	const bool bWaitingForSwing = bRead && !Match.ComputerPlays(Player);
	const FRallyClip* SetupClip = bWaitingForSwing || Meeting.bValid ? Moves->Find(Setup) : nullptr;
	const bool bPrepare = SetupClip && Until <= Timing(*SetupClip, Kind, bOpening).Windup() + .065;
	// A miss can leave a short part of the reach window open. Finish that
	// swing once. Only a new, committed stroke can interrupt its recovery.
	const bool bThrough = Stage == EStage::Through &&
		((!Meeting.bValid && SinceSwing < 0.32) || (Meeting.bValid && SinceSwing < 0.22 && Until > 0.28));
	// An intercept cancelled while the ball is still travelling never reached
	// the forward phase. Only finish a swing that actually started.
	const bool bMissed = MeetingId != 0 && !Meeting.bValid && LastDeadline < 0.055 && !bPointOver &&
		!(Own && Own->Swing.bWithdrawn && State.Plan.bValid);
	const double MissTime = FStrokeTiming::ThroughAfterMiss(LastDeadline, Delta);
	const bool bApproached = MeetingId != 0;
	LastDeadline = Meeting.bValid ? In : 10.;
	MeetingId = Meeting.bValid ? Meeting.Id : 0;
	double Cover = 1.;
	if (bJustStruck || bMissed)
	{
		SinceSwing = bJustStruck ? FMath::Max(0., State.SinceStrike - Behind) : MissTime;
		if (bJustStruck)
		{
			// A delayed packet or a long frame can hide the whole
			// approach. The straight line between the two drawn poses
			// then cuts across the arc and misses the ball. Show more
			// of the actual contact pose as the gap grows. This
			// affects the pose only, leaving the ball clock alone.
			const double Missed = FMath::SmoothStep(1. / 30., 1. / 20., Delta);
			SinceSwing *= bApproached ? 1. - Missed : 0.;
			// Release the planted foot with the arm. Otherwise the
			// service recovery can lift the heel on the impact pose.
			UntilPlant = -SinceSwing;
		}
		const FName Finish = ClipName(State, State.bForehand, bLunge, true);
		if (!Playing[Now].Clip || Stage != EStage::Prepare)
		{
			Play(Finish, 0., true);
		}
		else if (bJustStruck) Transition(Finish, 0.);
		FPlaying& Move = Playing[Now];
		if (Move.Clip && bJustStruck) Move.Time = Move.Clip->Contact + SinceSwing;
		Stage = EStage::Through;
	}
	else if (bServing)
	{
		if (Stage != EStage::Prepare || Playing[Now].Name != TEXT("serve"))
		{
			const bool bInitial = !Playing[Now].Clip;
			if (Play(TEXT("serve"), 0., true))
			{
				if (bPointOver) MixFor = .22;
				Stage = EStage::Prepare;
				Playing[Now].Time = FMath::Max(0., Playing[Now].Clip->Toss - FMatch::TossLead);
				if (bInitial) Weight = 1.;
			}
		}
		FPlaying& Move = Playing[Now];
		if (Move.Clip)
		{
			const FRallyClip& Clip = *Move.Clip;
			const double T = FMath::Max(0., Match.PhaseTime - Behind);
			const double Rest = Clip.Toss - FMatch::TossLead;
			Move.Wrist = {};
			if (Match.Phase == EPhase::Serve || bPointOver)
			{
				Move.Time = FMath::Clamp(Rest, Move.Time - 2. * Delta, Move.Time + Delta);
			}
			else if (T <= FMatch::TossLead)
			{
				Move.Time = Rest + T;
			}
			else
			{
				const double Air = T - FMatch::TossLead;
				const FStrokeTiming Motion = Timing(Clip);
				// An early phone gesture can be booked before the ball has
				// dropped. Keep the existing path up to the actual approach
				// instead of restarting the wrist on the new clock.
				const bool bApproaching = Meeting.bValid && In <= Motion.Contact - Motion.Back;
				const bool bBooked = Meeting.bValid && (!Own || bApproaching);
				const double Flight = bBooked ? Air + In : Match.Real(FMatch::TossFlight);
				const double ReadAhead = Own && !bBooked ? Flight - Match.EarliestBrush() : 0.;
				// Once the elbow is driving forward, a later contact has to use
				// the pose already on screen. Re-evaluating the entire toss on
				// the new deadline leaves the arm parked until it catches up.
				const double At = bApproaching && Move.Time >= Motion.Back
					? Motion.Advance(Move.Time, In, Delta, false)
					: Motion.Serve(Clip.Toss, Air, Flight, bBooked, &Move.Wrist, ReadAhead);
				Move.Time = FMath::Clamp(At, Move.Time, Move.Time + 2. * Delta);
			}
			Pace = 1.;
		}
	}
	else if (!bPointOver && !bThrough && (bPrepare || bPulled))
	{
		if (Stage != EStage::Prepare)
		{
			const double Wide = (State.Plan.Position.Y - State.Position.Y) * FMatch::Direction(Player);
			bLunge = bRead && bWing && Wide > 0.82 && Until < 0.56;
		}
		const FName Name = bLunge ? ClipName(State, bWing, true, false, bLoadCut) : Setup;
		const bool bStarting = Stage != EStage::Prepare;
		// The forecast is a comfortable contact time. On a late ball it
		// can be well behind us while the player is still changing sides.
		// Keep following the hand until the actual approach has begun.
		const bool bWaiting = Own && Own->Pose.bTracked && !Meeting.bValid;
		if (bWaiting || Until > .07 || Stage != EStage::Prepare || (Meeting.bValid && Meeting.bCommitted))
			Transition(Name, Until);
		FPlaying& Move = Playing[Now];
		if (Move.Clip && Stage == EStage::Prepare)
		{
			const FStrokeTiming Motion = Timing(*Move.Clip, Kind, bOpening);
			const double Guard = Motion.Cover(Until);
			if (Meeting.bValid && !bLoadCut && In <= Motion.Windup())
			{
				if (bStarting) Move.Time = Motion.Entry(In + Delta);
				const double Next = Motion.Advance(Move.Time, In, Delta, Meeting.bFreeSwing);
				Pace = FMath::Clamp((Next - Move.Time) / FMath::Max(Delta, 1.e-5), 0.8, 1.32);
				Move.Time = Next;
			}
			else
			{
				// Keep a sustained load on the same side of the motion curve
				// when the phone changes direction. Release it for late balls.
				const double Held = bOpening && Until > 0. ? FMath::Min(Move.Time, Motion.Back) : 0.;
				const double Pulled = bOpening ? FMath::Min(Motion.Back * Draw, Motion.Prepare(Until - .135)) : Motion.Back * Draw;
				const double At = FMath::Max3(Held, Pulled, Motion.Prepare(Until));
				Move.Time = FMath::Clamp(At, Move.Time - 1.7 * Delta, Move.Time + 2.5 * Delta);
				Cover = FMath::Max(Draw, Guard * FMath::SmoothStep(-0.22, 0., Until));
				// A deep feed can still become either a touch or a drive.
				// Wait for a draw or a swing before winding all the way back.
				if (bWing && !bOpening && !Meeting.bValid && State.Stroke == EStroke::Drive)
					Cover *= FMath::Lerp(.74, 1., FMath::SmoothStep(.05, .60, Draw));
			}
		}
	}
	else if (Stage == EStage::Prepare)
	{
		Stage = EStage::Ready;
	}

	if (Match.Phase == EPhase::GameOver && Match.PointWinner == Player)
	{
		if (Playing[Now].Name != TEXT("salute") && Play(TEXT("salute"), 0.))
		{
			Stage = EStage::Show;
			MixFor = 0.24;
			Pace = 1.;
			bCelebrate = false;
		}
	}
	else if (!bServing && bCelebrate && (Stage != EStage::Through || SinceSwing > 0.33))
	{
		const bool bWon = Match.PointWinner == Player;
		const bool bAlternate = (Match.Score[0] + Match.Score[1] + Player) % 2 == 0;
		const FName Name = bWon ? (bAlternate ? TEXT("win_1") : TEXT("win_2")) : (bAlternate ? TEXT("lose_1") : TEXT("lose_2"));
		if (Play(Name, 0.))
		{
			Stage = EStage::Show;
			MixFor = 0.14;
			Pace = 1.;
			bCelebrate = false;
		}
	}
	if (Stage == EStage::Show && !bPointOver) Stage = EStage::Ready;
	FPlaying& Move = Playing[Now];
	if (Move.Clip && (Stage == EStage::Through || Stage == EStage::Show))
	{
		// Complete the point gesture before the cut to the winner. The close-up
		// has its own continuous animation while the result card is open.
		const bool bCut = Stage == EStage::Show && Match.Phase == EPhase::PointOver && Match.PointWinner == Player && Match.IsGamePointWon();
		const double End = bCut ? .58 * Move.Clip->Length : double(Move.Clip->Length);
		if (!bJustStruck) Move.Time = Move.Clip->bLoop && End > 0. ? FMath::Fmod(Move.Time + Delta * Pace, End) : FMath::Min(End, Move.Time + Delta * Pace);
		Pace = 1. + (Pace - 1.) * FMath::Exp(-11. * Delta);
		if (Stage == EStage::Through) Cover = Timing(*Move.Clip).Recovery(Move.Time);
		if (Move.Time >= Move.Clip->Length) Stage = EStage::Ready;
	}
	// A hit that comes early or late moves the clip to its own moment.
	const double Skipped = Slot == Now && Before.Clip == Move.Clip && Move.Clip && !Move.Clip->bLoop ? Move.Time - Before.Time : 0.;
	if (Weight > .05 && Delta > 0. && (Skipped > 3.5 * Delta || Skipped < -2.5 * Delta)) ++Cuts;
	FPlaying& Last = Playing[1 - Now];
	if (Last.Clip) Last.Time = FMath::Min(double(Last.Clip->Length), Last.Time + Delta);
	Glide(Mix, MixSpeed, double(Now), MixFor, Delta);
	if (Stage == EStage::Ready) Cover = 0.;
	Glide(Weight, WeightSpeed, Cover, Cover < Weight ? RestTime : RiseTime, Delta);
	Mix = FMath::Clamp(Mix, 0., 1.);
	Weight = FMath::Clamp(Weight, 0., 1.);
}

void ARallyPlayer::UpdateCoil(const FPlayerBody& State, double Behind, double Delta)
{
	// The shoulders load and unwind with the stroke, and a harder one turns further.
	const double Seconds = State.Meeting.bValid ? -(State.Meeting.In + Behind) : Stage == EStage::Through ? SinceSwing : 10.;
	const bool bFull = State.Stroke == EStroke::Drive || State.Stroke == EStroke::Loop || State.Stroke == EStroke::Smash;
	const bool bActive = !bServing && !bPointOver && (State.Meeting.bValid || Stage == EStage::Through);
	Glide(Power, PowerRate, bActive && bFull ? FMath::SmoothStep(2.5, 9., State.Path.Velocity.Size()) : 0., .06, Delta);
	const double Load = FMath::SmoothStep(-.42, -.19, Seconds) * (1. - FMath::SmoothStep(-.15, 0., Seconds));
	const double Release = FMath::SmoothStep(-.05, .09, Seconds) * (1. - FMath::SmoothStep(.17, .42, Seconds));
	const double Turn = State.bForehand ? 14. * Load - 14. * Release : 16. * Release - 18. * Load;
	Glide(Coil, CoilRate, Power * Turn, .035, Delta);
}

void ARallyPlayer::UpdateGaze(const FMatch& Match, int32 Player, const FVector& Ball, double Delta)
{
	const FPlayerBody& State = Match.Bodies[Player];
	const FVector Local = GetActorTransform().InverseTransformPosition(Ball);
	const double Side = (Match.Bodies[1 - Player].Position.Y - State.Position.Y) * FMatch::Direction(Player);
	const FVector Watch = bPointOver ? FVector(350., Side * 100., 125.) : FVector(FMath::Max(43., Local.X), Local.Y, Local.Z);
	if (Gaze.IsZero()) Gaze = Watch;
	Glide(Gaze, GazeSpeed, Watch, bPointOver ? 0.23 : 0.055, Delta);
	LookTarget = GetActorTransform().TransformPosition(Gaze);
	const double Bearing = FMath::Atan2(Gaze.Y, Gaze.X);
	Glide(Tracking, TrackingSpeed, bPointOver || bServing ? 0. : FMath::Clamp(Bearing / 0.68, -1., 1.), 0.11, Delta);
	const double Low = 1. - FMath::SmoothStep(0.09, 0.29, State.Meeting.bValid ? State.Meeting.Position.Z : State.Plan.Position.Z);
	const bool bLowLoop = Playing[Now].Name == TEXT("fh_open_loop") || Playing[Now].Name == TEXT("bh_open_loop");
	const double Load = Match.HasRead(Player) ? (bLowLoop ? 1. - FMath::SmoothStep(.27, .72, UntilContact)
		: 1. - FMath::SmoothStep(.12, .44, UntilContact)) : 0.;
	Glide(Crouch, CrouchSpeed, Low * Load, 0.12, Delta);
}

void ARallyPlayer::MakeRoom(const FMatch& Match, int32 Player, const FTransform& CourtFrame, double Until, double Delta)
{
	// A player receiving at the elbow straightens up and gives the racket room beside the cheek.
	const FPlayerBody& State = Match.Bodies[Player];
	FVector2D Lean = FVector2D::ZeroVector;
	if (Until < .26 && !State.bOpening)
	{
		const auto Clearance = [&](const FVector& Point)
		{
			const FVector Near = GetActorTransform().InverseTransformPosition(CourtFrame.TransformPosition(100. * Point)) / Size;
			const double Height = FMath::SmoothStep(80., 114., Near.Z);
			const double Inside = 1. - FMath::SmoothStep(24., 54., FMath::Abs(Near.Y));
			const double Room = 1. - FMath::SmoothStep(51., 87., Near.X - .042 * LocalVelocity.X);
			return FVector2D(14., -11. * FMath::Tanh(Near.Y / 13.)) * (Inside * Room * Height);
		};
		Lean = Clearance(State.Meeting.bValid ? State.Meeting.Position : State.Plan.Position);
		if (State.Meeting.bValid)
		{
			// The rubber can be at eye level on the way to a waist-high cut. Make room for the approach as well.
			const FVector2D Draw = Clearance(State.Path.Sample(-.026).Centre);
			Lean = FMath::Lerp(Lean, Draw, FMath::SmoothStep(0., 4., Draw.X - Lean.X));
		}
		Lean *= 1. - FMath::SmoothStep(.09, .26, Until);
	}
	Glide(ClearLane, LeanRate, Lean, .085, Delta);
}

/**
 * The paddle of someone holding a phone, during a rally. It points where the phone points and moves as the hand moves.
 * Just before the hit it eases onto the path that meets the ball, and just after it eases back. The match has already
 * decided the shot, so nothing here can change it.
 */
void ARallyPlayer::FollowHand(const FMatch& Match, int32 Player, const FPaddlePose& Hand, const FTransform& CourtFrame, double Behind, double Delta)
{
	const FPlayerBody& State = Match.Bodies[Player];
	const FMeeting& Meeting = State.Meeting;
	const FTransform Frame = GetActorTransform();
	const auto Near = [&](const FVector& Metres) { return Frame.InverseTransformPosition(CourtFrame.TransformPosition(100. * Metres)) / Size; };

	// A relaxed guard on the side of the rubber being shown, drifting in front of the ball as it comes.
	const double Until = Meeting.bValid ? Meeting.In + Behind : UntilContact;
	const double Forehand = FMath::SmoothStep(-.5, .5, Hand.Face.X);
	const FVector Rest = FMath::Lerp(FVector(47., -7., 104.), FVector(41., 35., 101.), Forehand);
	FVector Want = Rest, Support = FVector::ZeroVector;
	if (Match.HasRead(Player))
	{
		const FVector Ball = Near(Meeting.bValid ? Meeting.Position : State.Plan.Position);
		const double Soon = 1. - FMath::SmoothStep(.12, .55, Until);
		Want.Y = FMath::Lerp(Rest.Y, FMath::Clamp(Ball.Y, -44., 74.), .85 * Soon);
		Want.Z = FMath::Lerp(Rest.Z, FMath::Clamp(Ball.Z, 80., 142.), .75 * Soon);
		// The legs and trunk take part of a long reach.
		Support = ((Ball - FVector(56., Rest.Y, 104.)) * FVector(.34, .36, .16) * (1. - FMath::SmoothStep(.04, .28, Until)));
		Support.Z = FMath::Min(2., Support.Z);
	}
	if (HandFor <= 0.) GuardOffset = Want;
	Glide(GuardOffset, GuardRate, Want, .075, Delta);
	Glide(WeightShift, ShiftRate, Frame.TransformVectorNoScale(Support.GetClampedToMaxSize(16.) * Size), .067, Delta);
	MakeRoom(Match, Player, CourtFrame, Match.HasRead(Player) ? Until : 10., Delta);

	// Centimetre for centimetre with the hand, as far as an arm can go.
	FVector Local = GuardOffset + 100. * Hand.Offset - FVector(13. * Hand.Draw, 0., 0.);
	const FVector Shoulder(0., 17., 131.);
	Local = Shoulder + (Local - Shoulder).GetClampedToMaxSize(80.);
	// Clear of the chest, and of the face when the hand is up.
	const double Chest = FMath::Lerp(28., 45., FMath::SmoothStep(108., 128., Local.Z));
	Local.X = FMath::Max(Local.X, FMath::Lerp(Chest, 2., FMath::SmoothStep(20., 44., FMath::Abs(Local.Y - 4.))));
	Local.Z = FMath::Max(Local.Z, 56.);
	FVector Centre = Frame.TransformPosition(Local * Size);
	FQuat Rotation = Frame.GetRotation() * FRotationMatrix::MakeFromXZ(Hand.Face, Hand.Along).ToQuat();

	// Ease onto the ball, and off it again.
	if (Meeting.bValid && Meeting.Id != LoadedMeeting)
	{
		LoadedMeeting = Meeting.Id;
		ApproachWindow = FMath::Clamp(Until, .035, .13);
		HandSide = 0.;
	}
	const bool bAfter = !Meeting.bValid && Stage == EStage::Through && State.SinceStrike < .4;
	const double Seconds = Meeting.bValid ? -Until : bAfter ? SinceSwing : 10.;
	const double Join = Seconds < 0. ? 1. - FMath::SmoothStep(FStrokeTiming::LeadIn, ApproachWindow, -Seconds)
		: 1. - FMath::SmoothStep(.02, .20, Seconds);
	const FVector LastPull = Pull, LastPullTurn = PullTurn;
	FVector Place = PullPlace;
	Pull = PullTurn = FVector::ZeroVector;
	if (Join > 0.)
	{
		const double At = FMath::Clamp(Seconds, -FStrokeTiming::LeadIn, FStrokeTiming::RunOut);
		const FBladePose Path = State.Path.Sample(FStrokeTiming::Travel(At));
		Place = State.Path.Sample(0.).Centre;
		// Carry on along the stroke, slowing down within a comfortable distance.
		const FVector Speed = CourtFrame.TransformVectorNoScale(State.Path.Velocity) * 100.;
		const bool bTouch = State.Stroke == EStroke::Block || State.Stroke == EStroke::Push;
		const double Room = Size * (Seconds < 0. ? 28. : bTouch ? 14. : 42.);
		const double Gone = Room * (1. - FMath::Exp(-Speed.Size() * FMath::Abs(Seconds - At) / Room));
		const FVector Strike = CourtFrame.TransformPosition(100. * Path.Centre) + Speed.GetSafeNormal() * (Seconds < 0. ? -Gone : Gone);
		Pull = (Strike - Centre) * Join;
		// Either side of the same blade makes the same shot. Keep the one being shown as the hit begins.
		const FVector Out = CourtFrame.TransformVectorNoScale(Path.Face(State.Path.bForehand));
		if (HandSide == 0.) HandSide = (Out | Rotation.GetAxisX()) < 0. ? -1. : 1.;
		// At the hit, show the face that made the shot. Only a phone held far off it, more than a wrist can turn, keeps some of its own angle.
		const FQuat Turn = FQuat::FindBetweenNormals(HandSide * Rotation.GetAxisX(), Out);
		const double Share = FMath::Lerp(1., .8, FMath::SmoothStep(.8, 1.6, Turn.GetAngle()));
		PullTurn = Turn.ToRotationVector() * (Share * Join);
	}
	// The match may move a hit it has already planned as the swing goes on. Leave the old plan behind over the time that is left.
	if (Delta > 0.)
	{
		const int32 Id = Join > 0. ? LoadedMeeting : 0;
		const bool bReplanned = HandFor > 0. && (Id != PullMeeting || (Id && (FMath::Abs(Seconds - PullAt - Delta) > .003 || FVector::Dist(Place, PullPlace) > .01)));
		if (bReplanned && !bJustStruck)
		{
			Slip += LastPull + PullSpeed * Delta - Pull;
			SlipTurn += LastPullTurn + PullTurnSpeed * Delta - PullTurn;
		}
		else
		{
			PullSpeed = HandFor > 0. ? (Pull - LastPull) / Delta : FVector::ZeroVector;
			PullTurnSpeed = HandFor > 0. ? (PullTurn - LastPullTurn) / Delta : FVector::ZeroVector;
		}
		const double Fade = Seconds < 0. ? FMath::Clamp(.28 * -Seconds, .010, .06) : .06;
		Glide(Slip, SlipRate, FVector(FVector::ZeroVector), Fade, Delta);
		Glide(SlipTurn, SlipTurnRate, FVector(FVector::ZeroVector), Fade, Delta);
		PullMeeting = Id;
		PullAt = Seconds;
		PullPlace = Place;
	}
	Centre += Pull + Slip;
	Rotation = (FQuat::MakeFromRotationVector(PullTurn + SlipTurn) * Rotation).GetNormalized();
	ContactWeight = 1. - FMath::SmoothStep(.033, .096, FMath::Abs(Seconds));
	ToContact = -Seconds;

	// Carry on smoothly from whatever was drawn when the rally took over.
	if (HandFor <= 0.)
	{
		HandFrom = PaddleTarget.Equals(FTransform::Identity) ? FVector::ZeroVector : BladeOf(PaddleTarget) - Centre;
		HandTurn = PaddleTarget.Equals(FTransform::Identity) ? FQuat::Identity : PaddleTarget.GetRotation() * Rotation.Inverse();
	}
	HandFor += Delta;
	const double Before = 1. - FMath::SmoothStep(0., .22, HandFor);
	Centre += HandFrom * Before;
	Rotation = (FQuat::Slerp(FQuat::Identity, HandTurn, Before) * Rotation).GetNormalized();

	FreeArc = FMath::SmoothStep(0., .023, FMath::Abs(Seconds) - FStrokeTiming::LeadIn);
	const FVector OnCourt = CourtFrame.InverseTransformPosition(Centre) * .01;
	Centre += CourtFrame.TransformVectorNoScale(TableClearance(OnCourt, CourtFrame.InverseTransformVectorNoScale(Rotation.GetAxisX()), 0.)) * (100. * FreeArc);
	BladeSpeed = Delta > 1.e-5 ? ((Centre - BladeOf(PaddleTarget)) / Delta).GetClampedToMaxSize(750.) : FVector::ZeroVector;
	PaddleTarget = FTransform(Rotation, Centre - Rotation.GetAxisZ() * BladeCentre);
	PhoneOffset = ReachOffset = ArmLead = FVector::ZeroVector;
	PhoneTurn = FQuat::Identity;
	ForehandRoom = 0.;
}

void ARallyPlayer::UpdatePaddle(const FMatch& Match, int32 Player, const FPlayerInput* Own,
	const FTransform& CourtFrame, double Behind, double Delta)
{
	const FPlayerBody& State = Match.Bodies[Player];
	const FMeeting& Meeting = State.Meeting;
	const FTransform Grip = ClipPaddle();
	const bool bLive = Own && Own->Pose.bTracked && !bPointOver;
	FVector Offset = FVector::ZeroVector;
	FQuat Turn = FQuat::Identity;
	if (bLive)
	{
		const double Influence = bServing ? .55 : 1.;
		const FPaddlePose& Input = Own->Pose;
		const FQuat Axes = GetActorQuat();
		// The phone's screen is the forehand face. Avoid rotating the wrist 180
		// degrees as the grip passes edge-on. The body pose switches wings first.
		const FVector Normal = Axes.RotateVector(Input.Face);
		const FVector Current = Grip.GetUnitAxis(EAxis::X);
		const double Show = FMath::SmoothStep(-0.55, 0.55, Current | Normal);
		Turn = FQuat::FindBetweenNormals(Current, Normal);
		const double Angle = FMath::UnwindRadians(Turn.GetAngle());
		const double Blend = FMath::Min(0.70, 0.43 / FMath::Max(0.01, FMath::Abs(Angle)));
		Turn = FQuat::Slerp(FQuat::Identity, Turn, Show * Influence * Blend);
		const FVector Shaft = Turn.RotateVector(Grip.GetUnitAxis(EAxis::Z));
		const FVector Axis = Turn.RotateVector(Current);
		const FVector Hand = Axes.RotateVector(Input.Along);
		const double Roll = FMath::Atan2(Axis | (Shaft ^ Hand), Shaft | Hand);
		const double Alignment = 1. - FMath::SmoothStep(1.93, UE_DOUBLE_PI, FMath::Abs(Roll));
		Turn = FQuat(Axis, Influence * Show * Alignment * FMath::Clamp(Roll, -0.36, 0.36)) * Turn;
		Offset = Axes.RotateVector(Input.Offset * FVector(24., 53., 42.)) * Influence;
	}
	// The reader already filters and predicts the pose. Do not ease
	// a fresh sample toward a target that has already moved on.
	const FVector HandStep = Offset - PhoneOffset;
	const FQuat WristStep = Turn * PhoneTurn.Inverse();
	if (bLive)
	{
		PhoneOffset = Offset;
		PhoneTurn = Turn;
		PhoneRate = FVector::ZeroVector;
	}
	else
	{
		Glide(PhoneOffset, PhoneRate, Offset, .049, Delta);
		PhoneTurn = FQuat::Slerp(PhoneTurn, Turn, 1. - FMath::Exp(-29. * Delta)).GetNormalized();
	}
	FQuat Rotation = PhoneTurn * Grip.GetRotation();
	FVector Centre = Grip.GetLocation() + PhoneOffset + Rotation.GetAxisZ() * BladeCentre;

	// Anchor the forward arc at this ball's actual height and width. When
	// the authored hit was short of the ball the shoulder must already be
	// moving before the wrist accelerates. Release that weight over the
	// recovery, independently of the much faster paddle.
	const FRallyClip* Current = Playing[Now].Clip;
	const bool bReading = Match.HasRead(Player) && Stage == EStage::Prepare && !bServing;
	const double Until = Meeting.bValid ? Meeting.In + Behind : UntilContact;
	const bool bBackServe = State.Stroke == EStroke::Serve && !State.bForehand && (Meeting.bValid || Stage == EStage::Through);
	const double Drop = Match.EarliestBrush() + FMatch::TossLead - Match.PhaseTime + Behind;
	double Reverse = 0.;
	if (bLive && bServing && Match.Phase == EPhase::Toss)
	{
		// A neutral phone can present the back rubber during the toss.
		// Read the wrist on the descent, then stay with the booked side.
		const double Roll = FVector2D(Own->Pose.Along.Y, Own->Pose.Face.Z).Size();
		const double Active = FMath::SmoothStep(.065, .32, Roll + 3. * Own->Pose.Offset.Size());
		const double Side = Meeting.bValid ? double(bBackServe) :
			FMath::Lerp(.31, FMath::SmoothStep(.17, .71, -Own->Pose.Face.X), Active);
		Reverse = Side * (1. - FMath::SmoothStep(.42, .63, Drop));
	}
	else if (bBackServe && Stage == EStage::Through)
	{
		Reverse = 1. - FMath::SmoothStep(.08, .265, SinceSwing);
	}
	Glide(BackhandServe, ServeRate, Reverse, .087, Delta);
	const FVector& LaneBall = State.Plan.Position;
	if (Current && Current->Toss > 0. && bServing && Stage == EStage::Prepare)
	{
		// Start the inward turn as the elbow comes through. This part
		// precedes the player's input and stays clear of the falling toss.
		const double At = Playing[Now].Time + Playing[Now].Wrist.Lead;
		const FStrokeTiming Motion = Timing(*Current);
		const double Guide = FMath::SmoothStep(Motion.Back - .28, Motion.Back - .17, At);
		const double Lift = FMath::SmoothStep(double(Current->Toss), Motion.Back - .23, At);
		const FVector Loaded = BladeOf(ClipPaddleAt(*Current, Motion.Back));
		const FVector OffsetFromLoad = GetActorQuat().RotateVector(Motion.Pendulum(At, Playing[Now].Wrist) * Size);
		// Apply only the change from the clip. The phone still tips the
		// face and translates the grip as the player winds up.
		Centre += FMath::Lerp(GetActorUpVector() * (10. * Size * Lift),
			Loaded + OffsetFromLoad - BladeOf(Grip), Guide);
		// While the elbow turns, a phone rolling to show the underside
		// should tip the face about the rubber, not pull the centre back
		// against the arc. The committed sweep takes over from here.
		const FVector TipShift = (Rotation.GetAxisZ() - Grip.GetUnitAxis(EAxis::Z)) * BladeCentre;
		Centre -= Guide * TipShift;
		if (BackhandServe > .001)
		{
			// Gather in front of the chest, with the elbow leading and
			// the blade pointing across the body. Unfold outwards as the
			// ball drops. Keep the last part for the actual service action.
			const double Release = FMath::SmoothStep(-.208, .078, -Drop);
			const FTransform Frame = GetActorTransform();
			const double Draw = FMath::SmoothStep(-.243, .015, -Drop);
			const FVector Start = FVector(14. + 16. * Draw, 11. + 26. * Release, 125. - 25. * Draw);
			const FVector LoadedBack = Frame.TransformPosition(Start * Size) + .48 * PhoneOffset;
			const FQuat Hold = FRotationMatrix::MakeFromXZ(FVector(-1., .57 - .66 * Release, -.23 - .28 * Release),
				FVector(-.40, -1., .045)).ToQuat();
			const double Part = FMath::SmoothStep(.04, .96, BackhandServe);
			const double Reach = Part * (.58 + .42 * Part);
			Centre = FMath::Lerp(Centre, LoadedBack, Reach);
			Centre += GetActorQuat().RotateVector(FVector(5., 0., -4.)) * (Size * 4. * Reach * (1. - Reach));
			// Pass through a neutral, tip-forward grip. Going the other
			// way around puts the tip behind the elbow during the toss.
			const FQuat Change = Frame.GetRotation() * FRotationMatrix::MakeFromXZ(
				FVector(0., -.9, .46), FVector(1., 0., -.17)).ToQuat();
			Rotation = FQuat::Slerp(FQuat::Slerp(Rotation, Change, Part),
				FQuat::Slerp(Change, Frame.GetRotation() * Hold, Part), Part);
		}
		if (bPointOver)
		{
			// Bring the paddle around the outside of the presenting
			// forearm as the player turns side-on between points.
			const double Around = 4. * PalmWeight * (1. - PalmWeight);
			Centre += GetActorQuat().RotateVector(FVector(-9., 10., 7.)) * (Size * Around);
		}
	}
	if (Current && (Meeting.bValid || bJustStruck || bReading))
	{
		const FBladePose Path = State.Path.Sample(0.);
		const bool bSwing = Meeting.bValid || bJustStruck;
		const FVector Impact = CourtFrame.TransformPosition(100. * (bSwing ? Path.Centre : LaneBall));
		const FTransform Authored = ClipPaddleAt(*Current, Current->Contact);
		const double Predict = FMath::Clamp(Until, 0., .13);
		const FVector Lead = GetActorQuat().RotateVector(LocalVelocity) * Predict;
		ReachOffset = (Impact - BladeOf(Authored) - Lead).GetClampedToMaxSize(44. * Size);
		// Anticipate the elbow as well as the blade. With an open rubber on a
		// short backhand these can travel in quite different directions.
		const FVector TurnElbow = bSwing ? (CourtFrame.TransformRotation(Path.Rotation).RotateVector(ElbowFromBlade)
			- Authored.TransformVectorNoScale(ElbowFromBlade)) : FVector::ZeroVector;
		ArmLead = ReachOffset + TurnElbow.GetClampedToMaxSize(24.) * .72;
		const double Lane = (Impact - GetActorLocation() - Lead) | GetActorRightVector();
		ForehandRoom = State.bForehand ? FMath::Clamp(.74 * (65. * Size - Lane), 0., 15.) : 0.;
	}
	const double Load = Meeting.bValid || bReading ? 1. - FMath::SmoothStep(.041, .28, Until) :
		Stage == EStage::Through ? 1. - FMath::SmoothStep(.040, .261, SinceSwing) : 0.;
	FVector Support = ArmLead * FVector(.51, .44, .26) * Load;
	if (bServing || (Stage == EStage::Through && State.Stroke == EStroke::Serve))
	{
		// The serve already carries the pelvis from rear to front foot.
		// Only compensate for variations in height and player scale.
		Support = ReachOffset.GetClampedToMaxSize(10. * Size) * (.26 * Load);
		Support += GetActorRightVector() * (15. * Size * BackhandServe);
	}
	else if (State.bForehand)
	{
		Support -= GetActorRightVector() * (ForehandRoom * Load);
		// Give the elbow room to lead when taking a low, flat ball down
		// the line. Bend from the legs and bring the shoulder forward.
		const double Forward = Load * Crouch * FMath::SmoothStep(-.28, .18,
			CourtFrame.TransformVectorNoScale(State.Path.Contact.Rotation.GetAxisX()) | GetActorRightVector());
		if (Meeting.bValid || Stage == EStage::Through)
			Support += (GetActorForwardVector() * 8. - GetActorUpVector() * 5.) * Forward;
	}
	else if (State.Stroke == EStroke::Smash)
	{
		// A fast backhand sweeps past the chest. Make room on the way in
		// so the hand needn't tuck under the chin and unfold in one frame.
		const double Gather = Stage == EStage::Through ? 0. : FMath::SmoothStep(-.02, .09, Until);
		Support += (GetActorRightVector() * 9. - GetActorForwardVector() * 6.) * (Size * Load * Gather);
	}
	Support.Z = FMath::Min(2., Support.Z);
	Support = Support.GetClampedToMaxSize(16. * Size);
	Glide(WeightShift, ShiftRate, Support, .067, Delta);
	MakeRoom(Match, Player, CourtFrame, bReading ? Until : 10., Delta);
	// Follow depth and height before a swing has been recognised. This is a
	// ready position, never a simulated strike. Keep the grip behind the ball.
	FVector Guard = FVector::ZeroVector;
	if (bReading && !Meeting.bValid)
	{
		// Shift the whole backswing towards the forecast, keeping the
		// difference between a backhand chamber and an outside forehand.
		Guard = ReachOffset.GetClampedToMaxSize(26.) * (.74 * Load);
		if (State.Plan.bLeavesTable && !State.bOpening && State.Stroke == EStroke::Drive)
		{
			// As the player waits, a fast ball can travel past the original
			// cue before the gesture arrives. Track that rising or falling
			// lane with the guard, leaving the strike to the actual input.
			const double Late = 1. - FMath::SmoothStep(-.028, .151, Until);
			const double Delay = FMath::Clamp(Match.BallSeconds(.117 - Until), 0., FMath::Max(0., State.Plan.Closes - State.Plan.Time));
			const FVector Lane = State.Plan.Position + State.Plan.Velocity * Delay;
			const FVector Gap = GetActorForwardVector() * (State.bForehand ? 21. : 14.) + GetActorUpVector() * 7.;
			// Move the guard to the forecast without cancelling the hand's
			// displacement on the very next tick.
			const FVector Reach = CourtFrame.TransformPosition(Lane * 100.) - Gap * Size - (Centre - PhoneOffset);
			Guard = FMath::Lerp(Guard, Reach.GetClampedToMaxSize(38. * Size), Late * Weight);
		}
		if (!State.bForehand)
		{
			// A forecast can move behind the planted player while we
			// wait for a late swing. Keep the backhand guard ahead of the
			// free elbow. This limits only the automatic adjustment.
			const FVector Front = GetActorForwardVector();
			Guard += Front * FMath::Max(0., -10. * Size - (Guard | Front));
		}
	}
	Glide(GuardOffset, GuardRate, Guard, .068, Delta);
	Centre += GuardOffset;
	if (bReading && !Meeting.bValid && State.bForehand && Playing[Now].Name == TEXT("fh_drive"))
	{
		// Against a short ball a compact hand in front of the elbow
		// leaves time for a flick, stop or push with either face.
		const double Length = FMath::Abs(State.Plan.Position.X) - Court::HalfLength;
		// Against a fast ball the same compact guard leaves the bat in
		// front for a block. A real draw opens up the whole forehand.
		const double Fast = FMath::SmoothStep(2.8, 6.8, FMath::Abs(State.Plan.Velocity.X));
		const double Short = 1. - FMath::SmoothStep(-.05, .16, Length);
		const double Compact = FMath::Lerp(Short, 1., Fast) * Weight
			* (1. - FMath::SmoothStep(.135, .39, Until));
		const FVector Ready = GetActorTransform().InverseTransformPosition(Centre - PhoneOffset);
		const double Front = FMath::Clamp(47. * Size - Ready.X, 0., 34. * Size);
		Centre += (GetActorForwardVector() * Front - GetActorRightVector() * (7. * Short * Size)) * Compact;
	}
	if (bReading && !Meeting.bValid && Playing[Now].Name == TEXT("bh_smash"))
	{
		// A late backhand on a high ball needs room for the elbow in
		// front of the chest. Bring the guard up on the forecast, keeping
		// the racket behind the ball until a swing actually starts.
		const double High = FMath::SmoothStep(.29, .56, State.Plan.Position.Z);
		const double Lift = High * (1. - FMath::SmoothStep(.055, .235, Until)) * Weight;
		const FTransform BodyFrame = GetActorTransform();
		FVector HighGuard = BodyFrame.InverseTransformPosition(CourtFrame.TransformPosition(100. * State.Plan.Position));
		HighGuard.X = FMath::Clamp(HighGuard.X - 14., 29. * Size, 48. * Size);
		HighGuard.Y = FMath::Clamp(HighGuard.Y - 5., -44. * Size, -9. * Size);
		HighGuard.Z = FMath::Min(HighGuard.Z, 143. * Size);
		Centre = FMath::Lerp(Centre, BodyFrame.TransformPosition(HighGuard) + PhoneOffset, Lift);
		const FQuat Closed = FRotationMatrix::MakeFromXZ(FVector(-1., .04, .32), FVector(.22, -.85, .48)).ToQuat();
		Rotation = FQuat::Slerp(Rotation, PhoneTurn * BodyFrame.GetRotation() * Closed, Lift);
	}
	if (Stage == EStage::Through)
	{
		const double Carry = 1. - FMath::SmoothStep(.03, .246, SinceSwing);
		Centre += ReachOffset * (.60 * Carry);
	}

	// At the two ends of the swept hit match the actual blade velocity.
	// Interpolating between two moving paths here brakes the wrist twice.
	const bool bApproach = Meeting.bValid && Current && (LoadedMeeting == Meeting.Id ||
		Until <= FMath::Clamp(double(Current->Contact - Current->Backswing), .11, .18));
	if (bApproach && Meeting.Id != LoadedMeeting)
	{
		LoadedMeeting = Meeting.Id;
		ApproachWindow = FMath::Max(FStrokeTiming::LeadIn + .001, Until + Delta);
		LoadedGrip = PaddleTarget;
		LoadedSpeed = BladeSpeed;
	}
	if (bApproach && bLive)
	{
		// Keep reading the hand through the backswing and approach.
		// Moving the start of the arc carries each sample immediately
		// while preserving position and velocity at the swept contact.
		LoadedGrip.AddToTranslation(HandStep);
		LoadedGrip.SetRotation((WristStep * LoadedGrip.GetRotation()).GetNormalized());
	}
	const double Seconds = Meeting.bValid ? -Until : SinceSwing;
	// On a fast backhand the straight part of the sweep can otherwise
	// reach back through the chest. Round into and out of the same contact
	// over the last few centimetres. This only times the animated arm.
	const bool bBackhand = !State.bForehand && !bServing && State.Path.Kind != EStroke::Serve;
	const double Straight = bBackhand ? FMath::Max(.003, .042 * Size /
		FMath::Max(1., State.Path.Velocity.Size())) : FStrokeTiming::LeadIn;
	const double Into = FMath::Min(Straight, FStrokeTiming::LeadIn);
	const double OutOf = FMath::Min(Straight, FStrokeTiming::RunOut);
	const bool bBefore = Seconds < -Into;
	const bool bAfter = Seconds > OutOf;
	const double Finish = Current ? FMath::Clamp(double(Current->Follow - Current->Contact), .095, .23) : 0.;
	const double ReturnTime = bBackServe ? .235 : !Current || Current->Toss > 0. ? 0. :
		FMath::Clamp(.67 * double(Current->Length - Current->Follow), .120, .255);
	const bool bThrough = Current && !Meeting.bValid && Stage == EStage::Through && SinceSwing < Finish + ReturnTime;
	ContactWeight = bApproach || bThrough ? 1. - FMath::SmoothStep(.033, .096, FMath::Abs(Seconds)) : 0.;
	ToContact = bApproach || bThrough ? -Seconds : 10.;
	// Absorb the incoming pace on a block and keep a short push near the
	// contact point. Release the hand smoothly as the player returns to guard.
	const double Touch = State.Stroke == EStroke::Block ? .48 : State.Stroke == EStroke::Push ?
		.38 * (1. - FMath::SmoothStep(3.8, 5.6, State.Path.Velocity.Size())) : 0.;
	const auto Shorten = [&](const FVector& Target, double Time)
	{
		if (Touch <= 0.) return Target;
		const FVector At = CourtFrame.TransformPosition(100. * State.Path.Sample(0.).Centre);
		const double Hold = 1. - FMath::SmoothStep(Finish, Finish + .195, Time);
		return FMath::Lerp(Target, At, Touch * Hold);
	};
	if (Stage == EStage::Through) Centre = Shorten(Centre, SinceSwing);
	if (bApproach || bThrough)
	{
		const double Boundary = FMath::Clamp(Seconds, -Into, OutOf);
		// The pace setting slows the ball, never the arm. They still meet at the same point and moment.
		const auto Sample = [&](double Time) { return State.Path.Sample(FStrokeTiming::Travel(Time)); };
		const FBladePose Path = Sample(Boundary);
		const FVector Strike = CourtFrame.TransformPosition(100. * Path.Centre);
		const FQuat Face = CourtFrame.TransformRotation(Path.Rotation);
		if (bBefore || bAfter)
		{
			const double Duration = bBefore ? ApproachWindow - Into : Finish - OutOf;
			const double T = FMath::Clamp(FMath::Abs(Seconds - Boundary) / Duration, 0., 1.);
			const double Dt = bBefore ? .002 : -.002;
			const FVector Tangent = (Strike - CourtFrame.TransformPosition(100. * Sample(Boundary + Dt).Centre)) / .002;
			FVector End = BladeOf(LoadedGrip);
			FVector Exit = -LoadedSpeed;
			FQuat EndRotation = LoadedGrip.GetRotation();
			FVector EndSpin = FVector::ZeroVector;
			if (bAfter)
			{
				const FTransform Tip = ShapeGrip(Playing[Now].Name, *Current, Current->Follow,
					ClipPaddleAt(*Current, Current->Follow), GetActorQuat(), Size, Power);
				const bool bService = Current->Toss > 0.;
				const double Carry = .60 * (1. - FMath::SmoothStep(.03, .246, Finish));
				End = Shorten(BladeOf(Tip) + ReachOffset * Carry + PhoneOffset, Finish);
				EndRotation = PhoneTurn * Tip.GetRotation();
				if (bService && bBackServe)
				{
					// Continue out toward the sideline. A pendulum finish
					// would reverse the direction of motion at the toss.
					End = Strike + GetActorQuat().RotateVector(FVector(17., 18., -6.)) * Size;
					EndRotation = FQuat(GetActorUpVector(), .66) * Face;
					Exit = GetActorQuat().RotateVector(FVector(-35., -62., 23.)) * Size;
				}
				else if (bService)
				{
					// Meet the recovering clip in motion. The grip is already
					// lifting and returning to guard at the follow-through mark.
					constexpr double Half = 1. / 120.;
					const FTransform A = ClipPaddleAt(*Current, Current->Follow - Half);
					const FTransform B = ClipPaddleAt(*Current, Current->Follow + Half);
					const double Release = .60 * (FMath::SmoothStep(.03, .246, Finish - Half)
						- FMath::SmoothStep(.03, .246, Finish + Half));
					Exit = (BladeOf(B) - BladeOf(A) + ReachOffset * Release) / (2. * Half);
					EndSpin = PhoneTurn.RotateVector((B.GetRotation() * A.GetRotation().Inverse()).ToRotationVector()) / (2. * Half);
				}
				else
				{
					const double Range = Size * FStrokeTiming::FollowDistance(State.Path.Kind,
						State.bForehand, Tangent.Size() / Size, Duration);
					// Leave space for a high backhand to come down in front of
					// the chest. A short radius there folds the wrist under the chin.
					const double High = FMath::SmoothStep(35., 55., CourtFrame.InverseTransformPosition(Strike).Z);
					const double Span = FMath::Lerp(Range, FMath::Max(Range, FVector::Dist(End, Strike)), High);
					End = Strike + (End - Strike).GetClampedToMaxSize(Span);
					// At the finish, round the corner toward guard. Carry this
					// same tangent into recovery instead of parking at a keyframe.
					const FTransform GuardPose = ClipPaddleAt(*ReadyClip, Clock);
					const FVector Ready = BladeOf(GuardPose) + PhoneOffset;
					const FVector Around = FVector::VectorPlaneProject(Ready - End, (End - Strike).GetSafeNormal());
					Exit = (2.6 * Around + .64 * (Ready - End)).GetClampedToMaxSize(136. * Size);
					if (Seconds > Finish)
					{
						// Aim for guard first. Blending straight onto the fast
						// falling part of the clip adds the two velocities.
						const double Join = FMath::SmoothStep(.28, 1., (Seconds - Finish) / ReturnTime);
						Centre = FMath::Lerp(Ready, Centre, Join);
						Rotation = FQuat::Slerp(PhoneTurn * GuardPose.GetRotation(), Rotation, Join);
					}
				}
			}
			const double Recover = Seconds > Finish && ReturnTime > 0. ? (Seconds - Finish) / ReturnTime : 0.;
			Centre = Recover > 0. ? FMath::CubicInterp(End, Exit * ReturnTime, Centre, FVector::ZeroVector, Recover)
				: FStrokeTiming::Arc(Strike, Tangent, End, Exit, Duration, T);
			// The racket wraps across the front of the body. A straight
			// chord from impact to the finish cuts back toward the nose.
			// Both end tangents, including the swept hit, stay unchanged.
			if (bAfter && State.bForehand && (State.Stroke == EStroke::Loop || State.Stroke == EStroke::Drive))
			{
				const double Bow = 16. * FMath::Square(T * (1. - T));
				const FVector Front = GetActorForwardVector();
				const double Extension = (End - Strike) | Front;
				const double Space = FMath::Clamp(2.8 - .14 * Extension, 0., 6.);
				Centre += Front * (Space * Size * Bow);
			}
			const FQuat Previous = PaddleTarget.GetRotation();
			const double Roll = FMath::SmoothStep(0., 1., T);
			const FQuat Swing = TurnGrip(Face, EndRotation, Roll, Previous);
			Rotation = TurnGrip(Swing, Rotation, FMath::SmoothStep(0., 1., Recover), Previous).GetNormalized();
			if (State.Stroke == EStroke::Serve)
			{
				// Carry the turning blade through both ends of the collision
				// interval, fading that angular velocity into the authored pose.
				const FVector Omega = CourtFrame.TransformVectorNoScale(State.Path.RotationRate);
				const double Sweep = (Seconds - Boundary) * FMath::Square(1. - T);
				const FVector Angular = Omega * Sweep + EndSpin * ((Seconds - Finish) * T * T);
				Rotation = (FQuat::MakeFromRotationVector(Angular) * Rotation).GetNormalized();
			}
			if (bBefore && State.bForehand && State.Stroke == EStroke::Loop && !State.bOpening)
			{
				// Unfold beside the hip. A straight line to the ball traps
				// the hand under the elbow and forces a late wrist flip.
				// Fade on a rushed swing, with zero speed at both joins.
				const double Curve = T + .27 * T * (1. - T);
				const double Sweep = 16. * FMath::Square(Curve * (1. - Curve)) * FMath::SmoothStep(.035, .11, Duration);
				const double Room = FMath::Clamp(69. * Size - ((Centre - GetActorLocation()) | GetActorRightVector()), 0., 6. * Size);
				Centre += GetActorRightVector() * (Room * Sweep);
				Rotation = FQuat(GetActorUpVector(), -.10 * Sweep) * Rotation;
			}
			if (bBefore && !State.bForehand && !bServing)
			{
				// A backhand arcs in front of the free elbow. A high draw
				// passes outside the face. Keep both the measured start and
				// the tangent at the collision, even on a short late cut.
				const double Room = FMath::SmoothStep(0., .032, T * Duration) *
					FMath::SmoothStep(0., .047, (1. - T) * Duration);
				const FVector Local = GetActorTransform().InverseTransformPositionNoScale(Centre) / Size;
				const double High = FMath::SmoothStep(84., 113., Local.Z);
				const double Across = High * FMath::Clamp(36. + Local.Y, 0., 21.);
				const double Front = FMath::Clamp(32. + 8. * High - Local.X, 0., 20.);
				Centre += GetActorQuat().RotateVector(FVector(Front, -Across, 0.)) * (Size * Room);
			}
			// A new packet can move the intercept forward by several
			// frames. Share the remaining turn and reach over the time
			// still available. At either boundary the physical sweep is
			// authoritative, even if the player reacts at the last moment.
			if (bLive && Delta > 0.)
			{
				const double Left = bBefore ? Boundary - Seconds : 1.;
				const double Part = Delta / (Left + Delta);
				const double Angle = Previous.AngularDistance(Rotation);
				const double Arc = FMath::Max(23. * Delta, 1.1 * Part * Previous.AngularDistance(Face));
				if (Angle > Arc) Rotation = FQuat::Slerp(Previous, Rotation, Arc / Angle);
				const FVector Last = BladeOf(PaddleTarget);
				const double Speed = FMath::Max(980. * Size, 1.08 * Tangent.Size());
				const double Step = FMath::Max(Speed * Delta, 1.1 * Part * FVector::Dist(Strike, Last));
				Centre = Last + (Centre - Last).GetClampedToMaxSize(Step);
			}
		}
		else
		{
			Centre = Strike;
			Rotation = Face;
		}
	}
	// While changing wings, blended clips can cross the quaternion
	// half-turn and pick opposite sides of the arc on consecutive frames.
	// Turn around the grip at a bounded rate. The final approach starts
	// from this pose and follows the swept rubber without filtering.
	if (!bApproach && !bThrough && !bServing && Delta > 0. && !PaddleTarget.Equals(FTransform::Identity))
	{
		// Bound the turn about the wrist, including when the incoming
		// pose and the underlying clip are changing sides together.
		const FQuat Previous = PaddleTarget.GetRotation();
		const double Arc = Previous.AngularDistance(Rotation);
		const double Limit = (bLive ? 28. : 21.) * Delta;
		if (Arc > Limit)
		{
			const FQuat Next = FQuat::Slerp(Previous, Rotation, Limit / Arc);
			Centre += (Next.GetAxisZ() - Rotation.GetAxisZ()) * BladeCentre;
			Rotation = Next;
		}
		// Carry the wrist between clips at the same rate on both sides.
		// The actual contact and follow-through keep their own velocities.
		const FVector Last = BladeOf(PaddleTarget);
		Centre = Last + (Centre - Last).GetClampedToMaxSize(760. * Size * Delta);
	}
	// The swept interval already includes table clearance. Apply it once to
	// the free portion of the arm arc, joining the simulation at each end.
	const double Free = bApproach || bThrough ?
		FMath::SmoothStep(0., .023, FMath::Max(-Into - Seconds, Seconds - OutOf)) : 1.;
	FreeArc = Free;
	if (Free > 0.)
	{
		const FVector Local = CourtFrame.InverseTransformPosition(Centre) * .01;
		const FVector Normal = CourtFrame.InverseTransformVectorNoScale(Rotation.GetAxisX());
		const double Skim = Stage == EStage::Through && (State.Path.Kind == EStroke::Chop || State.Path.Kind == EStroke::Push)
			? .030 * FMath::SmoothStep(.015, .103, SinceSwing) : 0.;
		Centre += CourtFrame.TransformVectorNoScale(TableClearance(Local, Normal, Skim)) * (100. * Free);
	}
	BladeSpeed = Delta > 1.e-5 ? ((Centre - BladeOf(PaddleTarget)) / Delta).GetClampedToMaxSize(750.) : FVector::ZeroVector;
	PaddleTarget = FTransform(Rotation, Centre - Rotation.GetAxisZ() * BladeCentre);
}

void ARallyPlayer::Follow(const FMatch& Match, int32 Player, const FPlayerInput* Own,
	const FTransform& CourtFrame, const FVector& BallOnCourt, double Behind, float Delta)
{
	if (!Moves) return;
	const FPlayerBody& State = Match.Bodies[Player];
	const double Dir = FMatch::Direction(Player);
	const FVector Blade = BladeOf(Paddle->GetComponentTransform());
	ContactError = bJustStruck ? FMath::Max(0., FMath::PointDistToSegment(StruckAt, LastBlade, Blade) - BallToWood) : -1.;
	LastBlade = Blade;

	Clock += Delta;
	TableTop = CourtFrame.GetLocation();
	if (!ReadyClip) ReadyClip = Moves->Find(TEXT("ready"));
	const FVector2D Root = State.Position - State.Velocity * Behind;
	SetActorLocationAndRotation(CourtFrame.TransformPosition(FVector(Root.X, Root.Y, Court::FloorZ) * 100.),
		CourtFrame.TransformRotation(FRotator(0., Dir > 0. ? 0. : 180., 0.).Quaternion()));
	LocalVelocity = FVector(State.Velocity.X * Dir, State.Velocity.Y * Dir, 0.) * 100.;

	bJustStruck = State.SinceStrike < OwnSince;
	OwnSince = State.SinceStrike;
	StruckAt = CourtFrame.TransformPosition(State.StrikePoint * 100.);
	UntilContact = State.Meeting.bValid ? State.Meeting.In + Behind : Match.HasRead(Player) ? Match.Real(State.Plan.Time) + Behind : -State.SinceStrike;
	UntilPlant = UntilContact;
	if (Own && Own->Pose.bTracked && Match.HasRead(Player) && !State.Meeting.bValid)
	{
		// The cue is a prediction. A receiver still moving fast can
		// take the ball later. Let the trailing foot catch up instead
		// of planting twice, first for the cue and then for the stroke.
		const double Chase = FMath::SmoothStep(165., 310., LocalVelocity.Size2D());
		UntilPlant = FMath::Max(UntilContact, .05 + .09 * Chase);
	}
	SinceSwing += Delta;
	const bool bOver = Match.Phase == EPhase::PointOver || Match.Phase == EPhase::GameOver;
	bCelebrate = bOver && !Match.Practising() && (bCelebrate || !bPointOver);
	bPointOver = bOver;
	// Seconds after a point, or after the game, when the next server gets ready.
	const double SetUp = Match.Phase == EPhase::GameOver ? .44 : 1.12;
	bServing = (Match.Server == Player && (Match.Phase == EPhase::Serve || Match.Phase == EPhase::Toss)) ||
		(Match.PreparingServe(Player) && Match.PhaseTime > SetUp);

	UpdateMove(Match, Player, Own, Behind, Delta);
	UpdateCoil(State, Behind, Delta);
	ToDestination = CourtFrame.TransformVectorNoScale(FVector(State.Destination - Root, 0.) * 100.);
	Service = FFootwork::EService::None;
	if (bServing)
	{
		Service = Match.Phase == EPhase::Toss ? FFootwork::EService::Hold : FFootwork::EService::Set;
	}
	else if (Match.Phase == EPhase::Rally && State.Stroke == EStroke::Serve && State.SinceStrike < .63)
	{
		Service = FFootwork::EService::Open;
	}
	UpdateGaze(Match, Player, CourtFrame.TransformPosition(BallOnCourt * 100.), Delta);
	SwingHair(Delta);
	if (!bServing) PalmWeight = 0.;
	else if (bPointOver)
	{
		// Present the hand before the ball appears. The previous ball may
		// still be bouncing on the floor at the opposite end of the court.
		PalmTarget = CourtFrame.TransformPosition(100. * Match.Presentation(Player));
		PalmWeight = FMath::SmoothStep(SetUp, SetUp + .35, Match.PhaseTime);
	}
	else
	{
		// Carry the toss with the same interpolation as the displayed ball.
		// After release the hand continues upwards briefly, then sweeps clear.
		const double Free = Match.Phase == EPhase::Toss ? FMath::Max(0., Match.PhaseTime - Behind - FMatch::TossLead) : 0.;
		const double Lag = 1.44 * Match.BallSeconds(Free) * Free / (.032 + Free);
		PalmTarget = CourtFrame.TransformPosition(100. * (BallOnCourt - FVector::UpVector * Lag));
		PalmWeight = Match.Phase == EPhase::Serve && Clock > Delta ?
			FMath::Max(PalmWeight, FMath::SmoothStep(0., .20, Match.PhaseTime)) :
			1. - FMath::SmoothStep(.006, .115, Free);
	}
	const bool bOwnServe = bServing || (State.Stroke == EStroke::Serve && State.SinceStrike < .30);
	if (Own && Own->Pose.bTracked && Match.Phase == EPhase::Rally && !bOwnServe) FollowHand(Match, Player, Own->Pose, CourtFrame, Behind, Delta);
	else
	{
		// The guard is kept in the body's axes for a phone and as an offset for a clip.
		if (HandFor > 0.)
		{
			GuardOffset = GuardRate = FVector::ZeroVector;
			ForgetPull();
		}
		HandFor = 0.;
		UpdatePaddle(Match, Player, Own, CourtFrame, Behind, Delta);
	}
}

FString ARallyPlayer::Describe() const
{
	static const TCHAR* Stages[] = { TEXT("guard"), TEXT("load"), TEXT("finish"), TEXT("reaction") };
	return FString::Printf(TEXT("%s %s at %.3f s, pace %.2f, weight %.2f, contact in %.3f s, speed %.0f"),
		Stages[int32(Stage)], *Playing[Now].Name.ToString(), Playing[Now].Time, Pace, Weight, UntilContact, LocalVelocity.Size());
}
