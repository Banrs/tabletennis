#include "World/RallyBallPath.h"

#include "Court.h"
#include "Materials/MaterialInstanceDynamic.h"

URallyBallPath::URallyBallPath(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetGenerateOverlapEvents(false);
	SetCanEverAffectNavigation(false);
	SetCastShadow(false);
	SetVisibleInRayTracing(false);
	SetAffectDynamicIndirectLighting(false);
	SetAffectDistanceFieldLighting(false);
	for (int32 I = 0; I < Sides; ++I)
		FMath::SinCos(&Rim[I].Y, &Rim[I].X, UE_DOUBLE_TWO_PI * I / Sides);
}

void URallyBallPath::Shadow(int32 Start, const FVector& Centre, double Surface, float Visibility, bool bClipToTable)
{
	using namespace Rally::Court;
	const double Height = FMath::Max(0., Centre.Z - Surface - BallRadius);
	const double Radius = BallRadius * (1.45 + FMath::Min(Height, 1.5) * 1.35);
	const uint8 Opacity = uint8(225. * Visibility / (1. + 1.8 * Height));
	for (int32 I = 0; I < 4; ++I)
	{
		double X = Centre.X + ((I & 1) ? Radius : -Radius);
		double Y = Centre.Y + ((I & 2) ? Radius : -Radius);
		if (bClipToTable)
		{
			X = FMath::Clamp(X, -HalfLength, HalfLength);
			Y = FMath::Clamp(Y, -HalfWidth, HalfWidth);
		}
		// Two millimetres clear of the painted lines. Clip before computing disc UVs.
		Points[Start + I] = 100. * FVector(X, Y, Surface + .002);
		UVs[Start + I] = FVector2D(X - Centre.X, Y - Centre.Y) / (2. * Radius) + FVector2D(.5, .5);
		Colours[Start + I] = FColor(0, 0, 1, Opacity);
	}
}

void URallyBallPath::Ripple(const FVector& At, double LaunchSpeed)
{
	// Just clear of the painted lines and the ball's shadow.
	Rings[1] = Rally::FContactRing::Bounce(FVector(At.X, At.Y, .004), LaunchSpeed);
}

void URallyBallPath::DrawRing(Rally::FContactRing& Ring, int32 Start, double Delta, bool bStreaks)
{
	Ring.Age += Delta;
	const FVector Shape = Ring.IsLive() ? Ring.Shape() : FVector::ZeroVector;
	const FVector Across = (FVector::UpVector ^ Ring.Normal).GetSafeNormal(1.e-6, FVector::ForwardVector);
	const FVector Up = Ring.Normal ^ Across;
	FColor Edge = Ring.Tint.ToFColor(false), Fade = Edge;
	Edge.A = uint8(255. * FMath::Clamp(Shape.Z, 0., 1.));
	Fade.A = 0;
	for (int32 I = 0; I < RingSides; ++I)
	{
		double Sin, Cos;
		FMath::SinCos(&Sin, &Cos, UE_DOUBLE_TWO_PI * I / RingSides);
		const FVector Spoke = Across * Cos + Up * Sin;
		// A bright rim that fades toward the middle.
		Points[Start + 2 * I] = 100. * (Ring.Centre + Spoke * Shape.X);
		Points[Start + 2 * I + 1] = 100. * (Ring.Centre + Spoke * Shape.Y);
		Colours[Start + 2 * I] = Edge;
		Colours[Start + 2 * I + 1] = Fade;
	}
	const int32 Middle = Start + 2 * RingSides;
	Points[Middle] = 100. * Ring.Centre;
	Colours[Middle] = FMath::Lerp(Ring.Tint, FLinearColor::White, .7f).ToFColor(false);
	Colours[Middle].A = uint8(255. * (Ring.IsLive() ? FMath::Clamp(Ring.Flash(), 0., 1.) : 0.));
	// Streaks fly out ahead of the ring. A gentle touch has none.
	const double Life = FMath::Clamp(Ring.Age / Rally::FContactRing::Seconds, 0., 1.);
	const double Long = bStreaks ? Shape.X * (1. - Life) * FMath::SmoothStep(.12, .5, Ring.Power) : 0.;
	for (int32 I = 0; I < Streaks; ++I)
	{
		// Uneven, so it does not look like a gear.
		const double Vary = .5 + .5 * FMath::Sin(2.4 * I * I + 1.);
		double Sin, Cos;
		FMath::SinCos(&Sin, &Cos, UE_DOUBLE_TWO_PI * (I + .5 * Vary) / Streaks);
		const FVector Spoke = Across * Cos + Up * Sin, Beside = Up * Cos - Across * Sin;
		const FVector Root = Ring.Centre + Spoke * Shape.X * 1.12;
		const int32 At = Middle + 1 + 3 * I;
		Points[At] = 100. * (Root + Beside * .07 * Long);
		Points[At + 1] = 100. * (Root - Beside * .07 * Long);
		Points[At + 2] = 100. * (Root + Spoke * Long * (.55 + .75 * Vary));
		for (int32 K = 0; K < 3; ++K) Colours[At + K] = Edge;
	}
}

void URallyBallPath::DrawRibbon(int32 First, const Rally::FFlightHistory& Path, const FVector& Head, double Length, double Opacity)
{
	// A circular section works from either end of the table and leaves the bounce in its original location.
	const auto& Look = Path.Look();
	const int32 Count = Opacity > 0. && Length > 1.e-3 ? Path.Num() : 0;
	FVector Tangent = FVector::ForwardVector, Right = FVector::RightVector;
	// Just after the hit there is less flight than the ribbon could show. It still closes to a point.
	double Whole = 0.;
	for (int32 I = 0; I < Count && Whole < Length; ++I) Whole += (Path.At(I) - (I ? Path.At(I - 1) : Head)).Size();
	Whole = FMath::Max(1.e-4, FMath::Min(Whole, Length));
	// Rings sit closer together toward the tail, so that the round end is smooth however fast the ball flies.
	double Passed = 0.;
	int32 Leg = 0;
	FVector From = Head;
	for (int32 I = 0; I <= Steps; ++I)
	{
		const int32 Start = First + I * Sides;
		const double Along = FMath::Sin(UE_DOUBLE_HALF_PI * I / Steps), Metres = Along * Whole;
		FVector Here = From;
		while (Leg < Count)
		{
			const FVector& To = Path.At(Leg);
			const double Long = (To - From).Size();
			if (Long > 1.e-6) Tangent = (From - To) / Long;
			if (Long > 1.e-6 && Passed + Long >= Metres)
			{
				Here = FMath::Lerp(From, To, (Metres - Passed) / Long);
				break;
			}
			Passed += Long;
			Here = From = To;
			++Leg;
		}
		Right = (FVector::UpVector ^ Tangent).GetSafeNormal(1.e-12, Right);
		const FVector Up = Tangent ^ Right;
		const auto Section = Look.Section(Along, Metres);
		const FColor Shade = Look.Colour(Count ? Section.Opacity * Opacity : 0.);
		for (int32 J = 0; J < Sides; ++J)
		{
			Normals[Start + J] = Right * Rim[J].X + Up * Rim[J].Y;
			Axes[Start + J].TangentX = Tangent;
			Points[Start + J] = 100. * (Here + (Count ? Section.Radius : 0.) * Normals[Start + J]);
			Colours[Start + J] = Shade;
		}
	}
}

void URallyBallPath::PlaceBall(const FVector& World)
{
	if (!Skin) Skin = CreateDynamicMaterialInstance(0);
	if (Skin) Skin->SetVectorParameterValue(TEXT("Ball"), FLinearColor(World.X, World.Y, World.Z, 100. * Rally::Court::BallRadius));
}

void URallyBallPath::DrawPath(const FVector& Centre, float Visibility, double Delta)
{
	using namespace Rally::Court;
	// Topology stays fixed. Only positions, spin colours and opacity change.
	const bool bCreate = Points.IsEmpty();
	if (bCreate)
	{
		const int32 Vertices = ShadowVertices + 2 * RibbonVertices + 2 * RingVertices;
		Points.SetNumUninitialized(Vertices);
		Colours.SetNumUninitialized(Vertices);
		UVs.Init(FVector2D(.5, .5), Vertices);
		Normals.Init(FVector::UpVector, Vertices);
		Axes.Init(FProcMeshTangent(), Vertices);
		// Tells the material which part is the ribbon.
		for (int32 I = 0; I < 2 * RibbonVertices; ++I) UVs[ShadowVertices + I].X = 2.5;
	}
	const double Edge = FMath::Max(FMath::Abs(Centre.X) - HalfLength, FMath::Abs(Centre.Y) - HalfWidth);
	const float Outside = Centre.Z < 0. ? 1.f : float(FMath::SmoothStep(-.035, .035, Edge));
	Shadow(0, Centre, 0., Centre.Z >= 0. ? Visibility : 0.f, true);
	Shadow(4, Centre, FloorZ, Visibility * Outside, false);

	// The head is exactly the interpolated ball position.
	DrawRibbon(ShadowVertices, History, Centre, Rally::FFlightTrail::Length, Visibility);
	PastAge = FMath::Min(PastSeconds, PastAge + Delta);
	const double Left = 1. - PastAge / PastSeconds;
	DrawRibbon(ShadowVertices + RibbonVertices, Past, Past.Num() ? Past.At(0) : Centre, Rally::FFlightTrail::Length * Left, Left > 0. ? 1. : 0.);

	const int32 RingStart = ShadowVertices + 2 * RibbonVertices;
	for (int32 I = 0; I < 2; ++I) DrawRing(Rings[I], RingStart + I * RingVertices, Delta, I == 0);

	if (bCreate)
	{
		TArray<int32> Faces = {0, 2, 1, 1, 2, 3, 4, 6, 5, 5, 6, 7};
		Faces.Reserve(12 + 2 * Steps * Sides * 6 + 2 * (RingSides * 9 + Streaks * 3));
		for (const int32 First : { ShadowVertices, ShadowVertices + RibbonVertices })
			for (int32 I = 0; I < Steps * Sides; ++I)
			{
				const int32 A = First + I, B = I % Sides == Sides - 1 ? A + 1 - Sides : A + 1;
				Faces.Append({A, B, A + Sides, B, B + Sides, A + Sides});
			}
		for (const int32 Start : { RingStart, RingStart + RingVertices })
		{
			const int32 Middle = Start + 2 * RingSides;
			for (int32 I = 0; I < RingSides; ++I)
			{
				const int32 A = Start + 2 * I, B = Start + 2 * ((I + 1) % RingSides);
				Faces.Append({A, B, A + 1, B, B + 1, A + 1, A + 1, B + 1, Middle});
			}
			for (int32 I = 0; I < Streaks; ++I) Faces.Append({Middle + 1 + 3 * I, Middle + 2 + 3 * I, Middle + 3 + 3 * I});
		}
		CreateMeshSection(0, Points, Faces, Normals, UVs, Colours, Axes, false);
	}
	else UpdateMeshSection(0, Points, Normals, UVs, Colours, Axes);
}
