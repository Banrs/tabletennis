#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Match/Match.h"

namespace Rally
{
	/** A stand-in for a person with a phone in the hand. Aims for the right moment and misses it by a bit, m/s and seconds. */
	struct FStepPerson
	{
		FRandomStream Random;
		int32 Me = 0;
		double TimingError = .08, Power = 4.6, Spread = .9;
		FPlayerInput Input;

		FStepPerson(int32 Seed, int32 InMe = 0) : Random(Seed), Me(InMe) {}

		const FPlayerInput& Step(const FMatch& Match)
		{
			Input.bMainPressed = Match.Phase == EPhase::Serve || Match.Phase == EPhase::GameOver;
			const FPlayerBody& Body = Match.Bodies[Me];
			const FIntercept& Plan = Body.Plan;
			const bool bServe = Match.Phase == EPhase::Toss && Match.Server == Me;
			const bool bReturn = Match.Phase == EPhase::Rally && Match.Hitter != Me && Plan.bValid;
			Clock += FMatch::TickSeconds;
			const bool bPacket = Clock >= Packet;
			if (bPacket)
			{
				Packet += .01;
				Input.Swing.SampleTime = Clock;
			}
			Input.Pose.bTracked = true;
			Input.HandVelocity = FVector::ZeroVector;
			Input.Pose.Face = FVector(Plan.bValid && (Plan.Position.Y - Body.Position.Y) * FMatch::Direction(Me) < 0. ? -1. : 1., 0., 0.);
			constexpr double Rise = .15;
			if (SwingTime >= 0.)
			{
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
				if (!bChosen)
				{
					Error = Bell(TimingError);
					Speed = FMath::Max(.8, Power + Bell(Spread));
					Side = Bell(.2 + 2.5 * TimingError);
					Lift = .35 + Bell(4. * TimingError);
					Tilt = Bell(5. * TimingError);
					ServeAt = Random.FRandRange(.35, .95);
					bChosen = true;
				}
				// Somebody who stands back lets the ball come to them, and in front of the table they take it sooner.
				const double Pace = FMath::Max(1., FMath::Abs(Match.Ball.Velocity.X) * Match.BallSeconds(1.));
				const double Until = Match.Real(Plan.Time) + FMath::Clamp((Input.Body.Weight * Input.Body.Back + Input.Depth) * .32 / Pace, -.06, .06);
				if ((bServe ? ServeAt - Match.PhaseTime : Until - .12 + Error) <= 0.)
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

		double SwingTime = -1., Error = 0., Speed = 0., Side = 0., Lift = 0., Tilt = 0., ServeAt = .8;
		double Clock = 1., Packet = 0.;
		int32 Swings = 0;
		bool bChosen = false;
	};
}

#endif
