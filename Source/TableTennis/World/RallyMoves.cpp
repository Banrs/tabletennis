#include "World/RallyMoves.h"

#include "Animation/AnimSequence.h"

FTransform FRallyClip::PaddleAt(double Time) const
{
	if (Paddle.IsEmpty() || Length <= 0.f) return FTransform::Identity;
	if (bLoop) Time = FMath::Fmod(Time, double(Length));
	const double At = FMath::Clamp(Time / Length, 0., 1.) * (Paddle.Num() - 1);
	const int32 I = FMath::Min(int32(At), Paddle.Num() - 1), J = FMath::Min(I + 1, Paddle.Num() - 1);
	FTransform Result;
	Result.Blend(Paddle[I], Paddle[J], float(At - I));
	return Result;
}

FVector FRallyClip::FootAt(int32 Foot, double Time) const
{
	const TArray<FVector>& Track = Foot == 0 ? LeftFoot : RightFoot;
	if (Track.IsEmpty() || Length <= 0.f) return FVector::ZeroVector;
	if (bLoop) Time = FMath::Fmod(Time, double(Length));
	const double At = FMath::Clamp(Time / Length, 0., 1.) * (Track.Num() - 1);
	const int32 I = FMath::Min(int32(At), Track.Num() - 1), J = FMath::Min(I + 1, Track.Num() - 1);
	FVector Result = FMath::Lerp(Track[I], Track[J], At - I);
	Result.Z = Track[I].Z + FMath::FindDeltaAngleDegrees(Track[I].Z, Track[J].Z) * (At - I);
	return Result;
}

const FRallyClip* URallyMoves::Find(FName Name) const
{
	if (const FRallyClip* Clip = Clips.Find(Name)) return Clip;
	const FString Text = Name.ToString();
	if (Text.StartsWith(TEXT("fh_"))) return Clips.Find(TEXT("fh_drive"));
	if (Text.StartsWith(TEXT("bh_"))) return Clips.Find(TEXT("bh_drive"));
	if (Text == TEXT("serve")) return Clips.Find(TEXT("fh_drive"));
	return Clips.Find(TEXT("ready"));
}
