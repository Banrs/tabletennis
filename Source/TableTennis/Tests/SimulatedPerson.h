#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Async/ParallelFor.h"
#include "HAL/PlatformMisc.h"
#include "Match/Match.h"

#include <atomic>

namespace Rally
{
	/** Plays matches that have nothing to do with each other a few at a time, and leaves half of the Mac to whoever is using it. */
	template <typename F>
	void SideBySide(int32 Count, const F& Play)
	{
		std::atomic<int32> Next = 0;
		ParallelFor(FMath::Max(2, FPlatformMisc::NumberOfCores() / 2), [&](int32) { for (int32 I; (I = Next++) < Count;) Play(I); });
	}

	/** A stand-in for a person with a phone in the hand. Aims for the right moment and misses it by a bit. Speeds are what a phone reads, m/s. */
	struct FSimulatedPerson
	{
		FRandomStream Random;
		/** Spread of the timing error in real seconds, and the usual and extra swing speed. */
		double TimingError, Power, Spread;
		/** Which end they play from. */
		int32 Me;
		/** Returns every ball with a small push instead of a swing, at this speed in m/s. */
		double Push = 0.;
		/** Plays everything with one side of the racket: 1 forehand, -1 backhand. 0 chooses. */
		int32 Wing = 0;
		/** Never just watches a ball go by. */
		bool bAttentive = false;
		/** Body and Depth are left alone, for a test to fill in. */
		FPlayerInput Input;

		FSimulatedPerson(int32 Seed, double InTiming = .08, double InPower = 4.6, double InSpread = .9, int32 InMe = 0)
			: Random(Seed), TimingError(InTiming), Power(InPower), Spread(InSpread), Me(InMe) {}

		const FPlayerInput& Step(const FMatch& Match)
		{
			Input.bMainPressed = Match.Phase == EPhase::Serve || Match.Phase == EPhase::GameOver;
			const FPlayerBody& Body = Match.Bodies[Me];
			const FIntercept& Plan = Body.Plan;
			const bool bServe = Match.Phase == EPhase::Toss && Match.Server == Me;
			const bool bReturn = Match.Phase == EPhase::Rally && Match.Hitter != Me && Plan.bValid;
			Clock += FMatch::TickSeconds;
			// A phone has news a hundred times a second, not on every step of the physics.
			const bool bPacket = Clock >= Packet;
			if (bPacket)
			{
				Packet += .01;
				Input.Swing.SampleTime = Clock;
			}
			Input.Pose.bTracked = true;
			Input.HandVelocity = FVector::ZeroVector;
			Input.Pose.Face = FVector(Plan.bValid && (Plan.Position.Y - Body.Position.Y) * FMatch::Direction(Me) < 0. ? -1. : 1., 0., 0.);
			if (Wing && !bServe) Input.Pose.Face.X = Wing;
			constexpr double Rise = .15;
			if (SwingTime >= 0.)
			{
				// Forward speed climbs to its peak over 150 ms and then falls away.
				SwingTime += FMatch::TickSeconds;
				const double Shape = SwingTime < Rise ? FMath::Sin(UE_DOUBLE_HALF_PI * SwingTime / Rise) : FMath::Max(0., 1. - (SwingTime - Rise) / .12);
				Input.HandVelocity = FVector(1., Side, Lift) * Speed * Shape;
				if (bPacket && Speed * Shape > Input.Swing.Velocity.X)
				{
					Input.Swing.Velocity = Input.HandVelocity;
					Input.Swing.PeakTime = Clock;
				}
				if (SwingTime > Rise && Shape < .5)
				{
					Input.Swing.bFinished = true;
					Input.bSwinging = false;
					SwingTime = -1.;
				}
			}
			else if (bServe || bReturn)
			{
				if (!bChosen) Choose();
				if (Push > 0. && bReturn) { Speed = Push; Side = Lift = 0.; }
				// Somebody who stands back lets the ball come to them, and in front of the table they take it sooner.
				const double Pace = FMath::Max(1., FMath::Abs(Match.Ball.Velocity.X) * Match.BallSeconds(1.));
				const double Until = Match.Real(Plan.Time) + FMath::Clamp((Input.Body.Weight * Input.Body.Back + Input.Depth) * .32 / Pace, -.06, .06);
				if ((bServe ? ServeAt - Match.PhaseTime : Until - .12 + Error) <= 0. && (bServe || !bWatches))
				{
					Input.Swing = {};
					Input.Swing.Id = ++Swings;
					Input.Swing.bForehand = Input.Pose.Face.X > 0.;
					Input.Swing.Face = Input.Pose.Face.X * FVector(FMath::Cos(Tilt), 0., FMath::Sin(Tilt));
					Input.Swing.StartTime = Input.Swing.PeakTime = Input.Swing.SampleTime = Clock;
					Input.bSwinging = true;
					SwingTime = 0.;
				}
			}
			if (!bServe && !bReturn) bChosen = false;
			return Input;
		}

	private:
		double Bell(double Wide) { return Wide * (Random.FRand() + Random.FRand() + Random.FRand() - 1.5) * 2.; }

		void Choose()
		{
			Error = Bell(TimingError);
			Speed = FMath::Max(.8, Power + Bell(Spread));
			// The less sure the timing, the less sure the path and the face, and the more balls just watched.
			Side = Bell(.2 + 2.5 * TimingError);
			Lift = .35 + Bell(4. * TimingError);
			Tilt = Bell(5. * TimingError);
			bWatches = !bAttentive && Random.FRand() < .5 * TimingError;
			// People swing at a toss anywhere from its rise to the last moment.
			ServeAt = Random.FRandRange(.35, .95);
			bChosen = true;
		}

		double SwingTime = -1., Error = 0., Speed = 0., Side = 0., Lift = 0., Tilt = 0., ServeAt = .8;
		double Clock = 1., Packet = 0.;
		int32 Swings = 0;
		bool bChosen = false, bWatches = false;
	};
}

#endif
