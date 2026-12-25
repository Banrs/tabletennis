#include "World/Footwork.h"

namespace Rally
{
	namespace
	{
		FVector Home(const FVector2D& Place, const FTransform& Body)
		{
			return Body.GetLocation() + Body.GetUnitAxis(EAxis::X) * Place.X + Body.GetUnitAxis(EAxis::Y) * Place.Y;
		}

		double Pulse(double Phase)
		{
			return FMath::Square(FMath::Sin(UE_DOUBLE_PI * Phase));
		}
	}

	void FFootwork::Reset(const FTransform& Body, const FStance& Stance)
	{
		Landed = 0;
		Transfer = FVector::ZeroVector;
		for (int32 F = 0; F < 2; ++F)
		{
			Feet[F] = {};
			Feet[F].Position = Home(Stance.Place[F], Body);
			Feet[F].Yaw = Body.Rotator().Yaw + Stance.Yaw[F];
		}
	}

	void FFootwork::Begin(FFoot& Foot, const FVector& To, double Yaw, double Speed, double Left, bool bShuffle)
	{
		Foot.bShuffle = bShuffle;
		Foot.From = Foot.Position;
		Foot.Velocity = FVector::ZeroVector;
		Foot.FromYaw = Foot.Yaw;
		Foot.To = To;
		Foot.ToYaw = Yaw;
		Foot.Progress = 0.;
		const double Distance = FVector::Dist2D(Foot.From, To);
		const double Chasse = FMath::SmoothStep(75., 275., Speed);
		Foot.Duration = FMath::Lerp(0.150, 0.105, Chasse) + FMath::Clamp(Distance * 0.0009, 0., 0.065);
		if (Left > 0.) Foot.Duration = FMath::Clamp(Left - 0.025, 0.100, Foot.Duration);
		// Keep the soles close on a side shuffle. A small adjustment
		// should not read as a succession of marching steps.
		Foot.Lift = FMath::Clamp(.68 + .061 * Distance, 1.0, 4.5);
	}

	void FFootwork::SwingFoot(int32 Index, const FVector& Right, double Width, double Remaining, double Delta)
	{
		FFoot& Foot = Feet[Index];
		// Refit a cubic from the actual position and velocity to a stationary
		// landing. Moving a landing mark never jumps the shoe along an old arc.
		// A newly earlier hit shortens the remaining stride, with room to brake.
		const double Side = Index ? 1. : -1.;
		const double Step = FMath::Max(Delta, Remaining);
		const double T = Delta / Step;
		const FVector Travel = Foot.To - Foot.Position;
		const double Forward = FMath::Max(0., Foot.Velocity | Travel.GetSafeNormal2D());
		const double Reach = Step * (535. + .25 * Forward);
		const FVector Aim = Travel.GetClampedToMaxSize2D(Reach);
		const FVector Start = Foot.Velocity;
		FVector Move = Aim * (T * T * (3. - 2. * T)) + Start * (Delta * FMath::Square(1. - T));
		const double Gap = ((Foot.Position + Move - Feet[1 - Index].Position) | Right) * Side;
		Move += Right * Side * FMath::Max(0., .34 * Width - Gap);
		Foot.Position += Move.GetClampedToMaxSize(800. * Delta);
		Foot.Velocity = (Aim * (6. * T / Step) + Start * (1. - 3. * T)) * (1. - T);
		Foot.Velocity = Foot.Velocity.GetClampedToMaxSize(800.);
	}

	void FFootwork::Update(const FTransform& Body, const FVector& Velocity, const FStance& Wanted, double Delta)
	{
		if (Delta <= 0.) return;
		// Recovery has two consecutive plants. With a long frame, carry
		// the time after the first landing into the second step instead
		// of losing the remainder of that frame. The landing marks are
		// already predicted in world space for this pair of steps.
		if (Wanted.Service == EService::Open && Delta > .034)
		{
			const int32 Count = FMath::Clamp(FMath::CeilToInt(Delta * 120.), 2, 32);
			const double Step = Delta / Count;
			FStance Stance = Wanted;
			for (int32 I = 1; I <= Count; ++I)
			{
				Stance.UntilContact = Wanted.UntilContact + Step * (Count - I);
				Advance(Body, Velocity, Stance, Step);
			}
			return;
		}
		Advance(Body, Velocity, Wanted, Delta);
	}

	void FFootwork::Advance(const FTransform& Body, const FVector& Velocity, const FStance& Wanted, double Delta)
	{
		const double Speed = Velocity.Size2D();
		const double Width = Wanted.Width();
		const double Left = Wanted.UntilContact;
		const bool bSet = Wanted.Service == EService::Set;
		const bool bHold = Wanted.Service == EService::Hold;
		const bool bOpen = Wanted.Service == EService::Open;
		const bool bPlant = Left >= -0.106 && Left <= 0.122;

		const FVector Right = Body.GetUnitAxis(EAxis::Y);
		const double Facing = Body.Rotator().Yaw;
		const double Side = Velocity | Right;
		const double Chasse = FMath::SmoothStep(85., 240., FMath::Abs(Side));
		// Land underneath the moving body. Looking a full step ahead would
		// keep extending the step even as the player begins to brake.
		const double Horizon = FMath::Clamp(Left > 0. ? Left : 0.135, 0., 0.135);
		// A receiver pushes off before the trunk reaches running speed.
		// Predict the start of that step, tapering off as the hips brake.
		const double RemainingTravel = Wanted.Travel.Size2D();
		FVector Ahead = Velocity * Horizon;
		if (RemainingTravel > 0.)
		{
			const FVector Residual = Wanted.Travel - Ahead;
			const double Push = FMath::SmoothStep(.06 * Width, .42 * Width, RemainingTravel);
			Ahead += Residual.GetClampedToMaxSize2D(635. * Horizon * Horizon) * Push;
			Ahead = Ahead.GetClampedToMaxSize2D(RemainingTravel);
		}
		const FVector Lead = bOpen ? Wanted.Travel : bSet || bHold ?
			Wanted.Travel.GetClampedToMaxSize2D(.66 * Width) : Ahead.GetClampedToMaxSize2D(.58 * Width);
		const bool bSideStep = Wanted.Service == EService::None;
		FVector Target[2];
		double Yaw[2], Distance[2];
		for (int32 F = 0; F < 2; ++F)
		{
			FFoot& Foot = Feet[F];
			Target[F] = Home(Wanted.Place[F], Body) + Lead;
			Yaw[F] = Facing + Wanted.Yaw[F];
			if (Foot.IsStepping())
			{
				// Anticipate the plant. Late wrist changes must not drag a loaded shoe.
				const double Remaining = (1. - Foot.Progress) * Foot.Duration;
				// Remaining starts at the previous pose. Left is already at
				// this pose. Counting this frame twice skips the middle of
				// a closing step at 30 Hz. Plant on the first toss frame.
				const double Allow = bHold ? Delta : Left >= -Delta ?
					FMath::Max(Delta, Left + Delta - .018) : Remaining;
				Foot.Progress = FMath::Min(1., Foot.Progress + Delta * (1. - Foot.Progress) / FMath::Max(Delta, FMath::Min(Remaining, Allow)));
				const double T = Foot.Progress;
				if (T < 0.58 && bSideStep == Foot.bShuffle)
				{
					const double Allowance = 1. - FMath::SmoothStep(0.18, 0.58, T);
					Foot.To += (Target[F] - Foot.To).GetClampedToMaxSize(355. * Delta * Allowance);
					Foot.ToYaw += FMath::FindDeltaAngleDegrees(Foot.ToYaw, Yaw[F]) * Allowance;
				}
				const double Phase = T * T * (3. - 2. * T);
				if (Foot.bShuffle)
				{
					SwingFoot(F, Right, Width, FMath::Min(Remaining, Allow), Delta);
				}
				else
				{
					Foot.To = Foot.From + (Foot.To - Foot.From).GetClampedToMaxSize(535. * Foot.Duration);
					Foot.Position = FMath::Lerp(Foot.From, Foot.To, Phase);
					if (F == 1)
					{
						// The rear shoe travels behind the lead foot as the player turns at the corner.
						const double Arc = FMath::Min(16., .16 * FMath::Abs((Foot.To - Foot.From) | Right));
						Foot.Position -= Body.GetUnitAxis(EAxis::X) * Arc * Pulse(T);
					}
				}
				Foot.Yaw = Foot.FromYaw + FMath::FindDeltaAngleDegrees(Foot.FromYaw, Foot.ToYaw) * Phase;
				Foot.Raised = Foot.Lift * Pulse(T);
				if (T >= 1. - 1.e-6)
				{
					Foot.Progress = -1.;
					Foot.Velocity = FVector::ZeroVector;
					Foot.Raised = Foot.Rested = 0.;
					++Landed;
				}
			}
			else
			{
				Foot.Rested += Delta;
			}
			const double Turn = FMath::Abs(FMath::FindDeltaAngleDegrees(Foot.Yaw, Yaw[F]));
			Distance[F] = FMath::Max(FVector::Dist2D(Foot.Position, Target[F]), Turn * Width / 135.);
		}

		// Shift onto the other leg early in a single step. A fast lateral
		// chase drives across that leg and flexes the knee on landing.
		FVector Load = FVector::ZeroVector;
		if (bSideStep)
		{
			for (int32 F = 0; F < 2; ++F)
			{
				const FFoot& Foot = Feet[F];
				if (!Foot.bShuffle) continue;
				const double T = Foot.IsStepping() ? Foot.Progress : 1. + Foot.Rested / Foot.Duration;
				const double Stride = FMath::SmoothStep(5., .57 * Width, FVector::Dist2D(Foot.From, Foot.To));
				const double Off = Pulse(FMath::Clamp(T + .16, 0., 1.));
				const double Land = Pulse(FMath::Clamp(T - .55, 0., 1.));
				Load += Right * ((F ? 1. : -1.) * Stride * (1.6 * Land - 3.3 * Off));
				Load.Z += Stride * (1.2 * Chasse * Off - 2.15 * Land);
			}
		}
		Transfer = FMath::Lerp(Transfer, Load, 1. - FMath::Exp(-Delta / .042));

		if (bHold) return;
		if (bOpen)
		{
			// Unload the rear shoe first. Its heel turns through the brush,
			// then the toe leaves the ground. The left shoe only squares
			// once the right leg is ready to accept weight.
			const int32 F = Distance[1] > 5. ? 1 : 0;
			if (-Left < .062 || Feet[F].IsStepping() || Distance[F] < 5. ||
				(F == 0 && (Feet[1].IsStepping() || -Left < .26))) return;
			FFoot& Foot = Feet[F];
			Begin(Foot, Target[F], Yaw[F], Speed, Left, false);
			Foot.Duration = F == 1 ? .294 : .165;
			Foot.Lift = F == 1 ? 5.4 : 2.4;
			return;
		}

		// Open the stance with the leading foot. A short reach needs a single step. At
		// running speed the trailing foot chases the lead, briefly unweighting together.
		int32 Next = Distance[0] > Distance[1] ? 0 : 1;
		const double Across = Lead | Right;
		if (bSideStep && FMath::Abs(Across) > .08 * Width &&
			FMath::Abs(Distance[0] - Distance[1]) < 0.22 * Width) Next = Across > 0. ? 1 : 0;
		for (int32 F : { Next, 1 - Next })
		{
			FFoot& Foot = Feet[F];
			const FFoot& Other = Feet[1 - F];
			if (Foot.IsStepping()) continue;
			const double Error = Distance[F];
			// Finish a wide shuffle before locking the stance. Only the
			// trailing foot can close the gap, and only while it has time
			// to land. A last-moment change of aim still leaves both planted.
			const double Span = FVector::Dist2D(Foot.Position, Other.Position);
			const bool bClose = bPlant && bSideStep && Left >= .070 && Span > 1.46 * Width &&
				FVector::Dist2D(Target[F], Other.Position) < Span - .34 * Width;
			if (bPlant && !bClose && (Error < .94 * Width || (Left < .070 && Left >= -.035))) continue;
			const double Start = 0.98 - 0.37 * Chasse;
			if (Other.IsStepping() && Other.Progress < (bClose ? .66 : Start) && Error < 1.10 * Width) continue;
			const double Rest = FMath::Lerp(0.070, 0.026, Chasse);
			if (Foot.Rested < Rest && Error < Width * 0.82) continue;
			const double Resting = FMath::SmoothStep(.12, .36, Foot.Rested);
			const double Going = FMath::SmoothStep(.09 * Width, .48 * Width, Lead.Size2D());
			const double Threshold = .33 - .075 * Resting - .042 * Going;
			if (Error < (bSet ? 3.0 : FMath::Max(6.0, Threshold * Width))) continue;
			Begin(Foot, Target[F], Yaw[F], Speed, Left, bSideStep);
			if (bPlant && bSideStep && Left > 0.) Foot.Duration = FMath::Min(Foot.Duration, Left - .018);
			if (bSet) Foot.Duration = FMath::Clamp(.097 + Error * .00145, .115, .30);
			break;
		}
	}
}
