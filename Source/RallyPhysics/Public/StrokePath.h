#pragma once

#include "BallPhysics.h"
#include "PaddleContact.h"
#include "SwingReader.h"

namespace Rally
{
	/** One strike in court space. Sample this curve for both collision and the right-hand IK target. */
	struct RALLYPHYSICS_API FStrokePath
	{
		FBladePose Contact;
		FVector Velocity = FVector::ZeroVector;
		FVector RotationRate = FVector::ZeroVector;
		double Aim = 0.;
		/** Service controls in the player's aiming frame, before adding the
		 * forearm sweep. The two-bounce assist reads pressure and spin here. */
		FVector ServeInput = FVector::ZeroVector;
		/** Under-brush read before the sweep applies its minimum closing speed. */
		double ServeCut = 0.;
		double ServeBrushDown = 0.;
		/** Offset of the first swept touch from the original stroke origin, in ball seconds. */
		double ContactPhase = 0.;
		bool bForehand = true;
		EStroke Kind = EStroke::Drive;

		/** Fit the handle to the reaching arm without reinterpreting a phone gesture. */
		void FitGrip(bool bUseForehand);

		/** Ball seconds relative to the nominal contact. Negative during acceleration. */
		FBladePose Sample(double Time) const;
	};

	/** Unit vector toward the end that Direction points to, +1 or -1. Heading is toward +Y and elevation up, in radians. */
	inline FVector DirectionAt(double Heading, double Elevation, double Direction)
	{
		const double Flat = FMath::Cos(Elevation);
		return FVector(Direction * Flat * FMath::Cos(Heading), Flat * FMath::Sin(Heading), FMath::Sin(Elevation));
	}

	/** Translation along the rubber to clear the tabletop, in court metres. */
	RALLYPHYSICS_API FVector TableClearance(const FVector& Centre, const FVector& Normal, double Margin = 0.);

	/** Put the racket behind the ball with this face, and give the wrist its turn through the hit.
	 * Slope is the rise of the swing in radians and Speed is the racket's, in m/s. */
	RALLYPHYSICS_API void PlaceBlade(FStrokePath& Path, const FBallState& Incoming, const FVector& Normal, double Direction,
		double Timing, double Slope, double Speed);

	/** The sweep that meets a falling toss with this action. Never changes the ball. Returns are planned in PhoneStroke.h. */
	RALLYPHYSICS_API FStrokePath PlanServe(const FBallState& Incoming, const FSwing& Swing, double Direction, bool bPhone);

	/** Direct the serve through two legal bounces, keeping the sweep's handedness, pace and spin. */
	RALLYPHYSICS_API FBallState AssistServe(const FBallState& Incoming, const FSwing& Swing, const FStrokePath& Stroke,
		double Direction);
}
