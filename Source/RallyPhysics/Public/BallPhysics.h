#pragma once

#include "Court.h"

namespace Rally
{
	struct FBallState
	{
		FVector Position = FVector::ZeroVector;
		FVector Velocity = FVector::ZeroVector;
		/** Angular velocity. A surface point at offset R moves at Velocity + Spin x R. */
		FVector Spin = FVector::ZeroVector;
	};

	enum class EBallSurface : uint8 { Table, Net, Floor };

	struct FBallContact
	{
		EBallSurface Surface = EBallSurface::Table;
		FVector Position = FVector::ZeroVector;
		FVector Normal = FVector::UpVector;
		/** Seconds of ball time after the start of the Advance call. */
		double Time = 0.;
		double ApproachSpeed = 0.;
		/** The paddle can meet either leg of the flight in this same step.
		 * Never interpolate velocity or spin through the surface impulse. */
		FVector IncomingVelocity = FVector::ZeroVector;
		FVector IncomingSpin = FVector::ZeroVector;
		FVector OutgoingVelocity = FVector::ZeroVector;
		FVector OutgoingSpin = FVector::ZeroVector;

		FBallState Before() const { return { Position, IncomingVelocity, IncomingSpin }; }
		FBallState After() const { return { Position, OutgoingVelocity, OutgoingSpin }; }
	};

	using FBallContacts = TArray<FBallContact, TInlineAllocator<8>>;

	/** How fast a ball rolls forward along its own line of flight, rad/s. Negative is backspin. */
	inline double TopSpin(const FVector& Velocity, const FVector& Spin)
	{
		return Spin | (FVector::UpVector ^ Velocity.GetSafeNormal2D());
	}

	/** One integration step through empty air. */
	RALLYPHYSICS_API void Fly(FBallState& Ball, double Seconds);
	/** Flight with continuous collision against the table, net and floor. */
	RALLYPHYSICS_API void Advance(FBallState& Ball, double Seconds, FBallContacts* Contacts = nullptr);

	/**
	 * Impact with rubber. FaceNormal points out of the struck face, toward the ball.
	 * BladeVelocity is measured where the ball touches. Returns false if they are separating.
	 */
	RALLYPHYSICS_API bool StrikeWithRubber(FBallState& Ball, const FVector& FaceNormal, const FVector& BladeVelocity);

	/**
	 * The other way round: the face and blade velocity that turn one flight into another. Rubber cannot spin a ball about
	 * its own normal or push it without spinning it, so this is the closest one hit can come to both velocity and spin.
	 */
	RALLYPHYSICS_API bool RacketFor(const FBallState& Before, const FBallState& After, FVector& FaceNormal, FVector& BladeVelocity);
}
