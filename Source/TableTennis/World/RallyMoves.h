#pragma once

#include "Engine/DataAsset.h"
#include "RallyMoves.generated.h"

class UAnimSequence;

/** One animated move and the path its paddle takes, in the mesh's own space and centimetres. */
USTRUCT(BlueprintType)
struct TABLETENNIS_API FRallyClip
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rally") TObjectPtr<UAnimSequence> Sequence;
	/** Seconds from the start. Moves that are not strokes leave these at zero. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rally") float Backswing = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rally") float Contact = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rally") float Follow = 0.f;
	/** When the ball leaves the palm. Serves only. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rally") float Toss = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rally") float Length = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rally") bool bLoop = false;
	/** Evenly spaced over the length of the clip. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rally") TArray<FTransform> Paddle;
	/** Where the ball is in a serve, one place for each frame. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rally") TArray<FVector> Ball;

	/** Ball of each foot in mesh space. Z stores its planted heading before the animated heel turn, in degrees. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rally") TArray<FVector> LeftFoot;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rally") TArray<FVector> RightFoot;

	FTransform PaddleAt(double Time) const;
	FVector FootAt(int32 Foot, double Time) const;
};

/** Every move the cast shares. Scripts/Editor/import_motion.py fills it in. */
UCLASS(BlueprintType)
class TABLETENNIS_API URallyMoves : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rally")
	TMap<FName, FRallyClip> Clips;
	/** The paddle relative to the right hand bone, and the sizes of the body it was animated on. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rally")
	FTransform Grip;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rally")
	float HeadHeight = 160.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rally")
	float HandLength = 8.f;

	/** The clip by that name, or the nearest thing to it that exists. */
	const FRallyClip* Find(FName Name) const;
};
