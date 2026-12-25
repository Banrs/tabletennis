#include "World/RallyFootShadows.h"

#include "Components/SkeletalMeshComponent.h"
#include "Court.h"

URallyFootShadows::URallyFootShadows(const FObjectInitializer& Initializer) : Super(Initializer)
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetGenerateOverlapEvents(false);
	SetCanEverAffectNavigation(false);
	SetCastShadow(false);
	SetVisibleInRayTracing(false);
	SetAffectDynamicIndirectLighting(false);
	SetAffectDistanceFieldLighting(false);
	SetTranslucentSortPriority(-20);
}

void URallyFootShadows::Follow(USkeletalMeshComponent* Body)
{
	if (!Body) return;
	AddTickPrerequisiteComponent(Body);
	Bodies.Add(Body);
}

void URallyFootShadows::Patch(int32 Start, const FVector& Centre, const FVector& Forward, double Length, double Width, double Amount)
{
	const FVector Across = FVector::UpVector ^ Forward;
	for (int32 I = 0; I < 4; ++I)
	{
		Points[Start + I] = Centre + Forward * (I & 1 ? Length : -Length) + Across * (I & 2 ? Width : -Width);
		Colours[Start + I] = FColor(0, 1, 3, uint8(255. * Amount));
	}
}

void URallyFootShadows::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(DeltaTime, TickType, Tick);
	if (Bodies.IsEmpty()) return;
	const int32 Total = Bodies.Num() * 16;
	const bool bCreate = Points.Num() != Total;
	if (bCreate)
	{
		Points.SetNumZeroed(Total);
		Colours.SetNumZeroed(Total);
	}
	static const FName Ankles[] = {TEXT("foot_l"), TEXT("foot_r")};
	static const FName Toes[] = {TEXT("ball_l"), TEXT("ball_r")};
	const FTransform& Court = GetComponentTransform();
	constexpr double Floor = Rally::Court::FloorZ * 100.;
	// Read the completed rig (including the split step) in the same frame
	// that it will be drawn. A lifted foot loses the tight patch first.
	for (int32 P = 0; P < Bodies.Num(); ++P)
	{
		const USkeletalMeshComponent* Body = Bodies[P].Get();
		if (!Body)
		{
			for (int32 I = 0; I < 16; ++I) Colours[16 * P + I] = FColor::Transparent;
			continue;
		}
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const FVector Heel = Court.InverseTransformPosition(Body->GetSocketLocation(Ankles[Side]));
			const FVector Toe = Court.InverseTransformPosition(Body->GetSocketLocation(Toes[Side]));
			const FVector Axis = (Toe - Heel).GetSafeNormal2D();
			const double Lift = FMath::Clamp(FMath::Min(Heel.Z - 8., Toe.Z - 3.8) - Floor, 0., 20.);
			FVector Centre = FMath::Lerp(Heel, Toe, .60);
			Centre.Z = Floor + .21;
			const int32 Start = 16 * P + 8 * Side;
			Patch(Start, Centre, Axis, 25. + Lift * .54, 17. + Lift * .57, .28 / (1. + .13 * Lift));
			Patch(Start + 4, Centre, Axis, 16.5, 8.1, .69 * (1. - FMath::SmoothStep(.1, 5., Lift)));
		}
	}
	if (bCreate)
	{
		TArray<int32> Faces;
		TArray<FVector2D> UVs;
		for (int32 I = 0; I < Total; I += 4)
		{
			Faces.Append({I, I + 2, I + 1, I + 1, I + 2, I + 3});
			UVs.Append({FVector2D(0, 0), FVector2D(1, 0), FVector2D(0, 1), FVector2D(1, 1)});
		}
		CreateMeshSection(0, Points, Faces, {}, UVs, Colours, {}, false);
	}
	else UpdateMeshSection(0, Points, {}, {}, Colours, {});
}
