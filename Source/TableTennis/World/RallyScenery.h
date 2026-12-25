#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RallyScenery.generated.h"

class UInstancedStaticMeshComponent;

/** A set of repeated court props. The level owns the transforms, including in the editor. */
UCLASS(NotBlueprintable)
class TABLETENNIS_API ARallyScenery final : public AActor
{
	GENERATED_BODY()

public:
	ARallyScenery();

	UPROPERTY(VisibleAnywhere, Category = "Court")
	TObjectPtr<UInstancedStaticMeshComponent> Instances;
};
