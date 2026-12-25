#include "World/RallyScenery.h"

#include "Components/InstancedStaticMeshComponent.h"

ARallyScenery::ARallyScenery()
{
	Instances = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Instances"));
	SetRootComponent(Instances);
	Instances->SetMobility(EComponentMobility::Static);
	Instances->SetCanEverAffectNavigation(false);
	Instances->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Instances->SetGenerateOverlapEvents(false);
}
