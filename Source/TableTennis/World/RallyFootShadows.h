#pragma once

#include "ProceduralMeshComponent.h"
#include "RallyFootShadows.generated.h"

class USkeletalMeshComponent;

/** Soft, short range occlusion under both pairs of shoes. The moving sun
 * shadows remain independent of this, including on the transparent player. */
UCLASS()
class URallyFootShadows final : public UProceduralMeshComponent
{
	GENERATED_BODY()
public:
	URallyFootShadows(const FObjectInitializer& Initializer);
	void Follow(USkeletalMeshComponent* Body);
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick) override;

private:
	TArray<TWeakObjectPtr<USkeletalMeshComponent>> Bodies;
	TArray<FVector> Points;
	TArray<FColor> Colours;
	void Patch(int32 Start, const FVector& Centre, const FVector& Forward, double Length, double Width, double Amount);
};
