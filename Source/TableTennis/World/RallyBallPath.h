#pragma once

#include "ProceduralMeshComponent.h"
#include "World/FlightTrail.h"
#include "RallyBallPath.generated.h"

/** One depth-tested mesh shared by both cameras. Samples are in court metres. */
UCLASS()
class URallyBallPath : public UProceduralMeshComponent
{
	GENERATED_BODY()
public:
	URallyBallPath(const FObjectInitializer& ObjectInitializer);
	/** The next hit. The ribbon that is there runs into the racket instead of vanishing. */
	void ResetPath()
	{
		if (!History.Num()) return;
		Past = History;
		PastAge = 0.;
		History.Reset();
	}
	void Record(const Rally::FBallState& Ball) { History.Record(Ball); }
	/** Ball is as it leaves the rubber. Metres, in the court's axes. */
	void Burst(const FVector& At, const FVector& Normal, const Rally::FBallState& Ball) { Rings[0] = Rally::FContactRing::From(At, Normal, Ball); }
	/** The ball has landed on the table. At is the middle of the ball. */
	void Ripple(const FVector& At, double LaunchSpeed);
	void DrawPath(const FVector& Centre, float Visibility, double Delta);
	/** Where the ball is drawn, in world centimetres. The trail keeps its outline clear. */
	void PlaceBall(const FVector& World);

private:
	/** Draws up to Length metres of a path behind Head. */
	void DrawRibbon(int32 First, const Rally::FFlightHistory& Path, const FVector& Head, double Length, double Opacity);
	void DrawRing(Rally::FContactRing& Ring, int32 Start, double Delta, bool bStreaks);
	void Shadow(int32 Start, const FVector& Centre, double Surface, float Visibility, bool bClipToTable);
	static constexpr int32 Steps = Rally::FFlightHistory::Capacity;
	static constexpr int32 Sides = 10;
	static constexpr int32 ShadowVertices = 8;
	static constexpr int32 RibbonVertices = (Steps + 1) * Sides;
	static constexpr int32 RingSides = 28;
	static constexpr int32 Streaks = 11;
	static constexpr int32 RingVertices = 2 * RingSides + 1 + 3 * Streaks;
	/** Seconds in which the ribbon of the last hit runs into the racket. */
	static constexpr double PastSeconds = .08;
	Rally::FFlightHistory History, Past;
	double PastAge = PastSeconds;
	/** One at the rubber, one on the table. */
	Rally::FContactRing Rings[2];
	UPROPERTY(Transient) TObjectPtr<class UMaterialInstanceDynamic> Skin;
	FVector2D Rim[Sides];
	TArray<FVector> Points, Normals;
	/** Along the path, for the soft edges of the ribbon. */
	TArray<FProcMeshTangent> Axes;
	TArray<FColor> Colours;
	TArray<FVector2D> UVs;
};
