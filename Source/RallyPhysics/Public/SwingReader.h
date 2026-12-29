#pragma once

#include "Court.h"

namespace Rally
{
	/** The kind of stroke, for the stance, the animation and the computer's choices. Auto leaves it to the measured motion. */
	enum class EStroke : uint8 { Drive, Loop, Block, Push, Smash, Serve, Chop, Flick, Lob, Auto };

	/** A sample in physical units. Attitude turns device axes into a frame with Z up. */
	struct FPaddleSample
	{
		double Time = 0.;
		FQuat Attitude = FQuat::Identity;
		/** rad/s about the device axes. */
		FVector RotationRate = FVector::ZeroVector;
		/** Kinematic acceleration in g along the device axes, gravity removed. */
		FVector Acceleration = FVector::ZeroVector;

		/** Keep the wire format in Core Motion units. In the labelled iPhone data,
		 * userAcceleration is opposite the second derivative of phone position.
		 * Convert here once, before any filtering, for live and recorded inputs. */
		static FPaddleSample FromCoreMotion(double Time, const FQuat& Attitude, const FVector& Rate, const FVector& UserAcceleration)
		{
			return { Time, Attitude.GetNormalized(), Rate, -UserAcceleration };
		}
	};

	/** What is drawn. Directions are in game axes: X to the opponent, Y right, Z up. */
	struct FPaddlePose
	{
		/** From the hand to the tip of the blade. */
		FVector Along = FVector::UpVector;
		/** Out of the forehand rubber, which is the screen side of the phone. */
		FVector Face = -FVector::ForwardVector;
		/** Short-lived movement of the hand, in metres. Always drifts back to zero. */
		FVector Offset = FVector::ZeroVector;
		/** How far the player has drawn the paddle back, from guard to full load. */
		double Draw = 0.;
		bool bTracked = false;
	};

	struct FSwing
	{
		int32 Id = 0;
		double StartTime = 0.;
		double PeakTime = 0.;
		/** Blade velocity in game axes at the fastest forward moment so far, in m/s. */
		FVector Velocity = FVector::ZeroVector;
		FVector Face = FVector::ForwardVector;
		/** Which way the blade was going and facing just before that, where a real ball would have been. A phone meets nothing, so
		 * its fastest moment comes late, when the arm is already wrapping round. Zero for a swing that has no such record. */
		FVector Line = FVector::ZeroVector, LineFace = FVector::ZeroVector;
		bool bForehand = true;
		bool bFinished = false;
		/** During a toss, a deliberate tangential sweep can serve without a forward drive. */
		bool bBrush = false;
		/** The player has pulled the hand back again since this stroke. */
		bool bWithdrawn = false;
		/** Grip travel back from the forward sweep, in metres. */
		double Recovery = 0.;
		/** Keyboard and simulated players can show their load early. Sensors use the measured path. */
		EStroke Intent = EStroke::Auto;
		/** Angular speed at the same instant as the velocity sample, rad/s. */
		double TurnRate = 0.;
		/** Approach averaged by forward travel, in the player's own axes.
		 * The last few degrees of wrist roll contribute spin without
		 * dictating the direction of the entire stroke. */
		FVector2D Travel = FVector2D::ZeroVector;
		double FaceTravel = 0.;
		/** How far back the hand was at the start of this forward stroke, metres. */
		double Draw = 0.;
		/** Last device observation in this gesture, including after the peak. */
		double SampleTime = 0.;

		/** Speed through the ball, discounting the lifting and lowering of the guard. */
		RALLYPHYSICS_API double Pressure() const;
	};

	struct FSwingTuning
	{
		/** Forward blade speed, in m/s, that counts as swinging. Recorded backhand blocks peak near 0.5. A phone held still stays under 0.06. */
		double StartSpeed = 0.4;
		/** The swing is over when forward speed falls to this share of its peak. */
		double EndShare = 0.5;
		/** Seconds over which accelerometer drift is forgotten. */
		double VelocityMemory = 0.45;
		/** The same while the hand is clearly swinging. */
		double StrokeMemory = 1.2;
		/** How long the hand still counts as swinging after its last hard push. */
		double BusyMemory = .15;
		double OffsetMemory = 0.18;
		/** The sensor represents the centre of the grip. Distance to the virtual sweet spot, in metres. */
		double Lever = Court::GripToBlade;
		/** Pose filter: smoothing at rest in Hz, and how much turning fast opens it up. */
		double RestCutoff = 2.5;
		double TurnCutoff = 4.;
	};

	/** The two monotonic clocks have different origins. The fastest observed delivery
	 * gives a baseline, so extra Wi-Fi delay is visible without a clock sync or buffer. */
	struct FPaddleClock
	{
		void Observe(double Sample, double Arrival)
		{
			const double Step = Sample - Last;
			if (bStarted && Step <= 0.) return;
			const double Offset = Arrival - Sample;
			// Allow slow relative clock drift. Rebase on reconnect or after sleep.
			Base = !bStarted || Step > 0.5 ? Offset : FMath::Min(Offset, Base + 0.001 * Step);
			Last = Sample;
			bStarted = true;
		}

		double Age(double Now) const { return bStarted ? FMath::Max(0., Now - (Last + Base)) : 0.; }
		double Since(double Sample, double Now) const { return FMath::Max(0., Last - Sample) + Age(Now); }

	private:
		bool bStarted = false;
		double Base = 0., Last = 0.;
	};

	/**
	 * Turns phone motion into a steady paddle pose and swings. The pose is filtered for
	 * drawing. Swings are read from the raw samples, so smoothing never weakens a stroke.
	 */
	class RALLYPHYSICS_API FSwingReader
	{
	public:
		explicit FSwingReader(const FSwingTuning& InTuning = {}) : Tuning(InTuning) {}

		/** Call while the player holds the phone upright with the screen facing them. */
		bool Recentre();
		/** Drop active and incomplete gestures. Keep tracking and wait for a new forward motion. */
		void Disarm();
		bool IsReady() const { return bCentred; }
		void Add(const FPaddleSample& Sample, double Arrival = 0., bool bServing = false);
		double SampleTime() const { return Last.Time; }
		double SampleAge(double Now) const { return Clock.Age(Now); }
		double SwingAge(double Now) const { return Clock.Since(Current.StartTime, Now); }
		/** The filtered pose carried Lead seconds past the last sample, to hide delay. */
		FPaddlePose Pose(double Lead) const;
		const FSwing& Swing() const { return Current; }
		bool IsSwinging() const { return bSwinging; }
		double ForwardSpeed() const { return Blade.X; }
		FVector HandVelocity() const { return ToGame(Velocity); }
		double TurnRate() const { return SmoothRate.Size(); }

	private:
		/** One reading of the blade. */
		struct FMoment { double Time = 0.; FVector Blade, Face; };

		FVector ToGame(const FVector& Reference) const { return { Reference | Forward, Reference | Right, Reference.Z }; }
		void ReadLine(FSwing& Stroke) const;
		void Detect(double Time, double Step, const FVector& Hand, const FVector& Face, const FVector& Rate, bool bServing);
		void ResetMotion();

		FSwingTuning Tuning;
		FPaddleClock Clock;
		int32 Swings = 0;
		FPaddleSample Last;
		FQuat Smooth = FQuat::Identity;
		FVector SmoothRate = FVector::ZeroVector;
		FVector Forward = FVector::ForwardVector, Right = -FVector::RightVector;
		FVector Acceleration = FVector::ZeroVector, Velocity = FVector::ZeroVector, Offset = FVector::ZeroVector;
		FVector Blade = FVector::ZeroVector;
		FVector2D TravelLine = FVector2D::ZeroVector;
		double FaceTravel = 0.;
		FSwing Current, Candidate;
		double StillFor = 0., Peak = 0., CandidatePeak = 0., Travel = 0.;
		double Busy = 0.;
		double DrawDistance = 0., Retreat = 0.;
		/** The last quarter of a second or so, in a ring. */
		static constexpr int32 Kept = 32;
		FMoment Moments[Kept];
		int32 MomentCount = 0;
		bool bForehand = false, bRecovering = false;
		bool bCentred = false, bStarted = false, bSwinging = false, bArmed = true;
	};
}
