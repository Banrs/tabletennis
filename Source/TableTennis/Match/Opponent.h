#pragma once

#include "BallPhysics.h"
#include "SwingReader.h"

namespace Rally
{
	enum class ERivalLevel : uint8 { Casual, Club, Expert };
	enum class ERivalStyle : uint8 { AllRound, Attacker, Blocker, Defender };
	struct FIntercept;

	/** Tactical choice from the approaching ball. Used by the demonstration and CPU. */
	EStroke ReadReturn(const FBallState& Flight, const FVector& At, double Pressure, double Choice, ERivalLevel Level);
	/** Typical hand action for a stroke, in the player's own axes and the units a phone reads, m/s. */
	FVector StrokeMotion(EStroke Stroke, double Yaw, double Effort);
	/** The face that goes with it. Slip is an error of tilt in radians. */
	FVector StrokeFace(EStroke Stroke, double Yaw, double Slip = 0.);

	/** One decision for the whole incoming flight. No access to phone samples or future user input. */
	struct FBotReply
	{
		FSwing Swing;
		/** Real seconds from the decision to the intended contact. */
		double In = 0.;
		/** Residual lateral and vertical error of the intercept, in metres. */
		FVector2D Offset = FVector2D::ZeroVector;
		double Depth = 0.;
	};

	/** Court-specific utility policy. All randomness comes from the match seed, never the render thread. */
	class FOpponent
	{
	public:
		explicit FOpponent(ERivalLevel Level, ERivalStyle Style, double RunAcceleration);
		/** Court speed (m/s), lateral reach (m) and tolerance of an early read (seconds). */
		double RunSpeed() const { return Speed; }
		double Reach() const { return Stretch; }
		double Memory() const { return Early; }
		/** Travel from rest before planting the last step, in metres. */
		double RunRange(double Seconds) const;
		double Reaction(FRandomStream& Random) const;
		FBotReply Return(const FIntercept& Ball, double LaunchSpeed, double Seconds, double Run, double OpponentY,
			bool bForehand, bool bServe, FRandomStream& Random, int32 Shots = 0);
		FBotReply Serve(FRandomStream& Random, bool bLongCut = false);
		void Reset() { LastLane = 0.; LastServe = INDEX_NONE; }

	private:
		ERivalLevel Level;
		ERivalStyle Style;
		double Acceleration;
		double Speed = 2.85;
		double Stretch = .46;
		double Early = .17;
		double LastLane = 0.;
		int32 LastServe = INDEX_NONE;
	};
}
