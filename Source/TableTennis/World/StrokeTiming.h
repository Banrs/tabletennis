#pragma once

#include "CoreMinimal.h"
#include "SwingReader.h"

namespace Rally
{
	/** Clip times and ball deadlines are in real seconds. A forecast can load a stroke
	 * but only a committed swing is allowed to play through contact. */
	struct FStrokeTiming
	{
		double Back, Contact, Follow, Length;
		EStroke Kind = EStroke::Auto;
		bool bOpening = false;

		/** Real seconds from the gold return cue to the predicted intercept. */
		static constexpr double CueLead = .265;
		static constexpr double LeadIn = .012;
		static constexpr double RunOut = .009;

		// Time to turn the trunk and lower the arm is separate from the short
		// forward swing. The authored markers distinguish the two wings.
		double ForwardTime() const
		{
			return FMath::Clamp(Contact - Back + (bOpening ? .040 : Kind == EStroke::Block ? -.025 : .0), .070, .220);
		}

		double Windup() const
		{
			const double Load = 1.35 * Back + ForwardTime();
			if (bOpening) return Load + .090;
			switch (Kind)
			{
			case EStroke::Block: return Load + .025;
			case EStroke::Flick: return Load + .015;
			case EStroke::Push: return Load - .040;
			case EStroke::Smash: return Load + .160;
			case EStroke::Loop: case EStroke::Chop: case EStroke::Lob: return Load + .060;
			default: return Load + .040;
			}
		}

		// Give the legs time to take the load before the racket bottoms out.
		// A draw can invite preparation earlier, but cannot play a stroke.
		double Cover(double Until) const
		{
			return 1. - FMath::SmoothStep(ForwardTime() + (bOpening ? .095 : .025), Windup() + .065, Until);
		}

		static double DriveTime(double Flight) { return FMath::Clamp(.39 * Flight, .10, .248); }

		struct FServiceWrist
		{
			double Lead = 0.;
			double TurnScale = 1.;
			double GatherCurvature = 0.;
			bool bWaitingForSensor = false;
		};

		/** Racket centre relative to the loaded grip, in local cm. The two
		 * curves share velocity and acceleration in real seconds. */
		FVector Pendulum(double At, const FServiceWrist& Wrist) const
		{
			constexpr double Span = .28;
			constexpr double Into = .67;
			const FVector Draw(28., -15., -3.), DrawSpeed(-27., 3., -11.);
			const FVector Outer(1., -3., 4.), Turn(15., 34., 11.);
			const FVector Gather(42., -12., -6.), GatherSpeed(9., -10., -8.);
			const double Rate = Wrist.TurnScale * Span / Into;
			const double RateSq = FMath::Square(Rate);
			// A common tangent alone still leaves a sharp change of
			// acceleration at full draw. Average the two accelerations in
			// the same clock, including the sensor's changing gather rate.
			// t²(1-t)³ adjusts only the acceleration at t=0.
			const FVector In = FMath::CubicInterpSecondDerivative(Draw, DrawSpeed, Outer, Turn * Rate, 1.);
			const FVector Out = FMath::CubicInterpSecondDerivative(Outer, Turn, Gather, GatherSpeed, 0.)
				+ Turn * (Into * Wrist.GatherCurvature);
			const FVector Bend = .25 * (In - RateSq * Out);
			if (At < Back)
			{
				const double T = FMath::Clamp(1. + (At - Back) / Span, 0., 1.);
				return FMath::CubicInterp(Draw, DrawSpeed, Outer, Turn * Rate, T)
					- Bend * (FMath::Square(1. - T) * FMath::Cube(T));
			}
			const double T = FMath::Clamp((At - Back) / ((Contact - Back) * Into), 0., 1.);
			FVector Centre = FMath::CubicInterp(Outer, Turn, Gather, GatherSpeed, T)
				+ Bend * (FMath::Square(T) * FMath::Cube(1. - T) / RateSq);
			// The sensor gather starts earlier. Give the hand room to keep
			// moving as the trunk slows on a later gesture. Leave the racket
			// short of the ball even at the end of an unplayed drop.
			if (Wrist.bWaitingForSensor) Centre += FVector(10., -4., -1.) * (T * T * T);
			return Centre;
		}

		/** Service clock after release. Start the elbow turn gently, then
		 * accelerate through the falling ball. Without input, ease into the
		 * space beside the toss and reserve the final brush for the player. */
		double Serve(double Release, double Air, double Flight, bool bSwing,
			FServiceWrist* Wrist = nullptr, double ReadAhead = 0.) const
		{
			const double Drive = DriveTime(Flight);
			const double Load = FMath::Max(.15, Flight - Drive - ReadAhead);
			const double Draw = FMath::Clamp(Air / Load, 0., 1.);
			const double Turn = FMath::Clamp((Air - Load) / Drive, 0., 1.);
			// The wide first part of the elbow arc covers more distance per
			// clip frame than the gathering hand. Accelerate the clip through
			// that turn. The unplayed branch peels off at matching velocity
			// and coasts to rest with the last third of the brush in reserve.
			const double Gather = bSwing ? Turn : FMath::Min(Turn, .75);
			const double Lift = FMath::Square(Gather * Gather);
			double Reach = .5 * Gather * (1. + Lift);
			double GatherCurvature = 0.;
			if (ReadAhead > 0. && !bSwing)
			{
				// Sensor recognition can arrive only 55 ms before the hit.
				// Start coming around for the earliest playable height, then
				// travel beside the ball until the regular drop. A missed
				// gesture must still leave the blade well short of contact.
				const double Window = Flight - Load;
				const double Part = FMath::Clamp((Air - Load) / Window, 0., 1.);
				const double Initial = .5 * Window / Drive;
				Reach = FMath::CubicInterp(0., Initial, .64, 0., Part);
				// Clock acceleration divided by squared speed at the turn.
				GatherCurvature = FMath::CubicInterpSecondDerivative(0., Initial, .64, 0., 0.) / FMath::Square(Initial);
			}
			else if (Turn > Gather)
			{
				const double Speed = .5 + 2.5 * Lift;
				const double Coast = Turn - Gather;
				Reach += Speed * Coast * (1. - .5 * Coast / (1. - Gather));
			}
			// A direct switch between the two clip rates halts the trunk
			// and free hand at the turn. Integrate a linear rate blend on
			// either side. Outside the blend the original clocks agree.
			const double Window = FMath::Min(.108, .53 * Drive);
			const double SlowBy = (Back - Release) / Load - .5 * (Contact - Back) / Drive;
			const double Blend = FMath::Max(0., 1. - FMath::Abs(Air - Load) / Window);
			const double Lead = .25 * SlowBy * Window * Blend * Blend;
			if (Wrist)
			{
				Wrist->Lead = Lead;
				Wrist->GatherCurvature = GatherCurvature;
				Wrist->bWaitingForSensor = ReadAhead > 0. && !bSwing;
				// Ratio of the two clip rates. The forward clip starts
				// at half speed, independently of the torso rate blend.
				Wrist->TurnScale = .5 * Load / (FMath::Max(.01, Back - Release) * Drive);
			}
			return FMath::Lerp(Release, Back, Draw) + (Contact - Back) * Reach - Lead;
		}

		static double ThroughAfterMiss(double LastDeadline, double Delta)
		{
			// The swept disk can still catch a late edge up to 21 ms after
			// zero. The arm has already travelled for that part of the swing.
			return FMath::Max(0., Delta - LastDeadline);
		}

		static double Travel(double Seconds)
		{
			// The rubber and the simulated contact agree around the strike.
			// Beyond it, turn the arm into the follow-through.
			if (Seconds < -LeadIn) return -LeadIn + .015 * FMath::Tanh((Seconds + LeadIn) / .015);
			return Seconds <= RunOut ? Seconds : RunOut + .013 * FMath::Tanh((Seconds - RunOut) / .013);
		}

		/** Join an end of the swept contact to the load or the finish.
		 * T runs outwards from contact on both sides. Velocities are cm/s
		 * in that same direction. Bound the handles for late, short touches. */
		static FVector Arc(const FVector& Rubber, const FVector& Swing, const FVector& End,
			const FVector& EndVelocity, double Seconds, double T)
		{
			const double Span = FVector::Distance(Rubber, End);
			const FVector Initial = (Seconds * Swing).GetClampedToMaxSize(2.4 * Span);
			const FVector Final = (Seconds * EndVelocity).GetClampedToMaxSize(.75 * Span);
			return FMath::CubicInterp(Rubber, Initial, End, Final, T);
		}

		/** Remaining travel of the rubber after contact, in player-scale
		 * centimetres. A compact hit must not accelerate across the body
		 * to reach a full-power finish. Preserve the lift on a slow lob. */
		static double FollowDistance(EStroke Stroke, bool bForehand, double Speed, double Seconds)
		{
			const double Travel = Speed * Seconds;
			switch (Stroke)
			{
			case EStroke::Block: return FMath::Clamp(.48 * Travel, 9., 17.);
			case EStroke::Push: return FMath::Clamp(.63 * Travel, 14., 30.);
			case EStroke::Flick: return FMath::Clamp(.62 * Travel, 18., 32.);
			case EStroke::Chop: return FMath::Clamp(.64 * Travel, 26., 50.);
			case EStroke::Drive: return FMath::Clamp(.66 * Travel, bForehand ? 30. : 42., bForehand ? 82. : 60.);
			case EStroke::Loop: return bForehand ? FMath::Clamp(.83 * Travel, 77., 98.) : FMath::Clamp(.80 * Travel, 64., 78.);
			case EStroke::Smash: return FMath::Clamp(.74 * Travel, 50., 94.);
			case EStroke::Lob: return FMath::Clamp(.82 * Travel, 42., 64.);
			default: return UE_DOUBLE_BIG_NUMBER;
			}
		}

		double Prepare(double Until) const
		{
			const double Forward = ForwardTime();
			const double Load = Back * (1. - FMath::SmoothStep(Forward, Windup(), Until));
			// Keep a low opener below the ball until the player actually brushes.
			// A compact block can move farther out of guard without overcommitting.
			const double Share = bOpening ? .60 : Kind == EStroke::Drive ? .69 : .61;
			const double Start = Forward + (bOpening ? .125 : Kind == EStroke::Drive ? .094 : .025);
			return Load + (Contact - Back) * Share * (1. - FMath::SmoothStep(0., Start, Until));
		}

		/** First available pose when a fresh move blends out of guard. Skip
		 * the unused part of the wind-up for a rushed counter. */
		double Entry(double Until) const
		{
			return FMath::Clamp(Contact - 1.26 * FMath::Max(0., Until), 0., Contact);
		}

		double Advance(double At, double Until, double Delta, bool bMiss) const
		{
			// Stretch the whole wind-up over the available time. Keep the last part
			// quick, even when the ball has a long, slow flight.
			const double Remaining = FMath::Max(0., Until) + Delta;
			const double Forward = Contact - Back;
			if (At < Back && Remaining > Forward + Delta && Contact - At < Remaining)
				return At + (Back - At) * Delta / (Remaining - Forward);
			const double Rate = (Contact - At) / FMath::Max(Remaining, 1.e-6);
			return At + Delta * (bMiss ? FMath::Min(1.6, Rate) : Rate);
		}

		double Recovery(double At) const
		{
			// Return control to the moving ready loop while the arm is still recovering.
			return 1. - FMath::SmoothStep(Follow, Length, At);
		}
	};
}
