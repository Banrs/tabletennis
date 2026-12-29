#include "SwingReader.h"

namespace Rally
{
	namespace
	{
		/**
		 * Speed through the ball. Forward speed counts in full. Going up or down counts as brush, as
		 * long as the racket is also getting somewhere. Raising it on the spot is not a stroke, and
		 * an edge-on racket is only half of one. Whether a small movement was meant is not decided
		 * here: the match lets a stronger swing take over from it.
		 */
		double ApproachSpeed(const FVector& V, const FVector& Face)
		{
			const double Forward = FMath::Max(0., V.X);
			const double Brush = .6 * FMath::Abs(V.Z) * FMath::SmoothStep(.10, .45, Forward / FMath::Max(.1, FMath::Abs(V.Z)));
			return FMath::Sqrt(Forward * Forward + Brush * Brush) * FMath::Lerp(.5, 1., FMath::SmoothStep(.10, .40, FMath::Abs(Face.X)));
		}
	}

	double FSwing::Pressure() const
	{
		return ApproachSpeed(Velocity, Face);
	}

	void FSwingReader::ReadLine(FSwing& Stroke) const
	{
		// Look back from the peak to where the swing was at about nine tenths of its speed on the way up. Neighbouring samples
		// share it, so the answer moves smoothly while the swing is still growing.
		constexpr double At = .88, Spread = .07, Longest = .12;
		const double Top = Stroke.Velocity.Size();
		FVector Way = FVector::ZeroVector, Facing = FVector::ZeroVector;
		for (int32 I = MomentCount - 1; I >= FMath::Max(0, MomentCount - Kept); --I)
		{
			const FMoment& M = Moments[I % Kept];
			const double Speed = M.Blade.Size();
			// The backswing and the other side of the racket belong to something else.
			if (Stroke.PeakTime - M.Time > Longest || Speed < .5 * Top || (M.Blade | Stroke.Velocity) < 0. || (M.Face | Stroke.Face) < 0.) break;
			const double Share = FMath::Exp(-.5 * FMath::Square((Speed / Top - At) / Spread)) + 1.e-4;
			Way += M.Blade * (Share / Speed);
			Facing += M.Face * Share;
		}
		Stroke.Line = Way.GetSafeNormal();
		Stroke.LineFace = Facing.GetSafeNormal();
	}

	void FSwingReader::ResetMotion()
	{
		MomentCount = 0;
		Velocity = Offset = Blade = FVector::ZeroVector;
		Busy = 0.;
		TravelLine = FVector2D::ZeroVector;
		FaceTravel = 0.;
		Current = Candidate = {};
		Peak = CandidatePeak = Travel = DrawDistance = Retreat = StillFor = 0.;
		bSwinging = false;
		bArmed = true;
		bForehand = false;
		bRecovering = false;
	}

	bool FSwingReader::Recentre()
	{
		if (!bStarted) return false;
		// Project the back of the phone onto the horizontal plane. Gravity, not grip tilt, defines up.
		const FVector Back = Smooth.RotateVector(-FVector::ZAxisVector);
		if (FMath::Abs(Back.Z) > 0.85) return false;
		Forward = FVector(Back.X, Back.Y, 0.).GetSafeNormal();
		Right = Forward ^ FVector::UpVector;
		ResetMotion();
		bCentred = true;
		return true;
	}

	void FSwingReader::Disarm()
	{
		TravelLine = FVector2D::ZeroVector;
		FaceTravel = 0.;
		bRecovering = false;
		Current = Candidate = {};
		Peak = CandidatePeak = Travel = Retreat = 0.;
		bSwinging = false;
		bArmed = Blade.X < 0.5 * Tuning.StartSpeed;
	}

	void FSwingReader::Add(const FPaddleSample& Sample, double Arrival, bool bServing)
	{
		const double Step = Sample.Time - Last.Time;
		if ((bStarted && Step < 0.001) || !FMath::IsFinite(Sample.Time) || !FMath::IsFinite(Arrival) ||
			!Sample.Attitude.IsNormalized() || Sample.Acceleration.ContainsNaN() || Sample.RotationRate.ContainsNaN()) return;
		Clock.Observe(Sample.Time, Arrival);
		// A fast circular finish can brake at 30 g across several axes.
		// Clipping the resultant at 16 g loses more of the braking impulse
		// than the drive and leaves a fictitious forward velocity.
		const FVector Next = Sample.Attitude.RotateVector(Sample.Acceleration.GetClampedToMaxSize(32.)) * Court::Gravity;
		const FVector Rate = Sample.Attitude.RotateVector(Sample.RotationRate.GetClampedToMaxSize(48.));
		if (!bStarted || Step > 0.1)
		{
			// Restarting Core Motion may choose a new horizontal reference axis.
			if (Step > 0.25) bCentred = false;
			ResetMotion();
			Smooth = Sample.Attitude;
			SmoothRate = FVector::ZeroVector;
			Acceleration = Next;
			bStarted = true;
			Last = Sample;
			return;
		}

		// Speed-adaptive filtering (Casiez et al., CHI 2012). Gyro supplies the derivative.
		// Smoothing is deliberately independent of stroke recognition.
		const double TurnRate = Rate.Size();
		const double Moving = FMath::SmoothStep(.6, 5., TurnRate);
		SmoothRate = FMath::Lerp(SmoothRate, Rate, 1. - (1. - Moving) * FMath::Exp(-100. * Step));
		const double Cutoff = Tuning.RestCutoff + Tuning.TurnCutoff * SmoothRate.Size();
		// Carry the orientation with the gyro before blending the new
		// sample. Keep the same noise rejection at rest.
		const FQuat Carried = FQuat::MakeFromRotationVector(SmoothRate * (Step * Moving)) * Smooth;
		Smooth = FQuat::Slerp(Carried, Sample.Attitude, 1. - FMath::Exp(-UE_DOUBLE_TWO_PI * Cutoff * Step)).GetNormalized();

		StillFor = TurnRate < 0.25 && Sample.Acceleration.Size() < 0.04 ? StillFor + Step : 0.;
		// Forgetting protects a quiet hand from drift. In the middle of a stroke it would only make a long swing read
		// slower than a short one, and drift has no time to build up there.
		// At its fastest point a hand neither speeds up nor slows down, so a slow push looks quiet just when it matters.
		// Stay busy for a moment after the last hard push.
		const double Pushing = FMath::Max(FMath::SmoothStep(.20, .80, Sample.Acceleration.Size()), FMath::SmoothStep(2., 6., TurnRate));
		Busy = FMath::Max(Pushing, Busy * FMath::Exp(-Step / Tuning.BusyMemory));
		const double Memory = StillFor > 0.15 ? 0.045 : FMath::Lerp(Tuning.VelocityMemory, Tuning.StrokeMemory, Busy);
		Velocity = (Velocity + 0.5 * (Acceleration + Next) * Step) * FMath::Exp(-Step / Memory);
		Acceleration = Next;
		Offset = ((Offset + Velocity * Step) * FMath::Exp(-Step / Tuning.OffsetMemory)).GetClampedToMaxSize(0.35);
		Last = Sample;

		// Velocity at the centre of the rubber is v(sensor) + omega x r.
		// Both inputs are in the same right-handed reference frame. Keep
		// the distance fixed through a wrist snap.
		const FVector Tip = Sample.Attitude.RotateVector(FVector::YAxisVector) * Tuning.Lever;
		const FVector Hand = ToGame(Velocity);
		Blade = Hand + ToGame(Rate ^ Tip);
		if (bCentred) Detect(Sample.Time, Step, Hand, ToGame(Sample.Attitude.RotateVector(FVector::ZAxisVector)), Rate, bServing);
	}

	void FSwingReader::Detect(double Time, double Step, const FVector& Hand, const FVector& Face, const FVector& Rate, bool bServing)
	{
		const double TurnRate = Rate.Size();
		Moments[MomentCount++ % Kept] = { Time, Blade, Face };
		// A descending hand presents the upper rubber to a low ball.
		// Read the face along that inclined line, so a slight change of
		// heading on a steep cut cannot swap it for the back of the bat.
		const double Down = FMath::SmoothStep(.30, 1.40, -Hand.Z) *
			FMath::SmoothStep(.13, .64, -Blade.Z / FMath::Max(.15, Blade.Size()));
		const double FaceLine = Face.X + (bServing ? 0. : .56 * Down * Face.Z);
		if (bServing && FMath::Abs(Face.Z) > .80 && FMath::Abs(Face.X) < .35) bForehand = Face.Z > 0.;
		else if (FMath::Abs(FaceLine) > .16) bForehand = FaceLine > 0.;
		const double Pull = FMath::Sign(Hand.X) * FMath::Max(0., FMath::Abs(Hand.X) - 0.09);
		DrawDistance = FMath::Clamp(DrawDistance * FMath::Exp(-Step / 0.85) - Pull * Step, 0., 0.34);
		Retreat = FMath::Clamp(Retreat - Pull * Step, 0., 0.1);
		if (Current.Id)
		{
			Current.Recovery = FMath::Max(Current.Recovery, Retreat);
			if (Retreat > 0.035) Current.bWithdrawn = true;
		}

		const double Open = bForehand ? Face.Z : -Face.Z;
		const double Facing = FMath::Abs(Face.X);
		const double Across = FMath::Abs(Blade.Y);
		// Keep a short, distance-weighted history of the hand and playing
		// face going into contact. Wrist velocity still enters the raw
		// blade speed and spin at the peak. There is no look-ahead.
		const double Keep = FMath::Exp(-Step / .035);
		const double Weight = Step * FMath::SmoothStep(.04, .40, Hand.X / FMath::Max(.1, Hand.Size2D()));
		TravelLine = TravelLine * Keep + FVector2D(Hand.X, Hand.Y) * Weight;
		FaceTravel = FaceTravel * Keep + Hand.X * Weight * Face.Y * (bForehand ? 1. : -1.) *
			FMath::SmoothStep(.10, .60, Facing);
		double StrokeSpeed;
		bool bBrush, bEligible;
		if (bServing)
		{
			// On a descending toss either the forward drive or a sweep
			// across the ball can supply the service motion.
			const bool bCut = Open > .5 && Blade.Z < -.45 && Hand.X > .18;
			const bool bSide = TurnRate > 3. && Across > 1.35 && FMath::Abs(Hand.Y) > .65 &&
				Facing > .52 && FMath::Abs(Face.Z) < .52 && Hand.X > -.32 * Across && Blade.Z < .65 * Across;
			bBrush = bCut || bSide;
			StrokeSpeed = bSide ? FMath::Max(Blade.X, 0.8 * Across) :
				bCut ? FVector2D(FMath::Max(0., Blade.X), Blade.Z * 0.68).Size() : Blade.X;
			const bool bDrive = (Facing > .31 || Hand.X > .66 * Hand.Size()) && Hand.X > .16 && Blade.X > .30 * Blade.Size();
			const bool bGather = Blade.Z > FMath::Max(.8, 1.35 * StrokeSpeed) ||
				(Blade.X < 1.8 && (Open > .22 || (Open > -.25 && DrawDistance > .095)) && Blade.Z > FMath::Max(.105, .18 * Blade.X));
			bEligible = bBrush || (bDrive && !bGather && (Blade.Z >= -.74 * Blade.Size() || Open >= .08));
			bRecovering = false;
		}
		else
		{
			// The hand has to be going through as well, or it is only a turn of the wrist. In a chop
			// the hand goes mostly down, with the face open.
			const double Chop = .25 * FMath::Max(0., -Hand.Z) * FMath::SmoothStep(-.08, .18, Open);
			const double Palm = FMath::SmoothStep(.04, .28, Hand.X + Chop);
			StrokeSpeed = ApproachSpeed(Blade, Face) * Palm;
			bBrush = Open > .1 && Hand.Z < -.5 && -Blade.Z > .75 * Blade.Size2D();
			// A wrapping follow-through can expose the opposite rubber.
			// A new forward acceleration can start a counter immediately.
			if (Peak > 6. && Time - Current.PeakTime < .30 && Hand.X < -3.) bRecovering = true;
			if (bRecovering && (Hand.Size() < .55 || Hand.X > .75 * Hand.Size() ||
				(Hand.X > .35 && ToGame(Acceleration).X > 4. * Court::Gravity)))
				bRecovering = false;
			if (bRecovering)
			{
				// A fast change of wing has its own impulse even if it
				// starts during recovery. Discount the fraction explained by
				// the previous stroke as the hand comes back across the body.
				const double Previous = Current.Velocity.SizeSquared() + FMath::Square(Tuning.Lever * Current.TurnRate);
				const double Motion = Blade.SizeSquared() + FMath::Square(Tuning.Lever * TurnRate);
				StrokeSpeed *= FMath::SmoothStep(.20, .50, Motion / FMath::Max(1., Previous));
			}
			bEligible = StrokeSpeed > 0.;
		}
		// The travel speed tells us when the arm has stopped. The
		// pressure profile tells us which sample should power contact.
		const double Speed = FMath::Max(StrokeSpeed, Blade.X);

		const auto RecordPeak = [&](FSwing& Stroke, double& Best)
		{
			Best = StrokeSpeed;
			Stroke.Velocity = Blade;
			Stroke.SampleTime = Stroke.PeakTime = Time;
			Stroke.Face = Face;
			Stroke.TurnRate = TurnRate;
			Stroke.Travel = TravelLine;
			Stroke.FaceTravel = FaceTravel;
			ReadLine(Stroke);
			Stroke.Intent = EStroke::Auto;
			Stroke.bForehand = bForehand;
			Stroke.bBrush = bBrush;
		};
		if (bSwinging)
		{
			Current.SampleTime = Time;
			// The grip can keep travelling through an entire load with the
			// blade edge-on. Remember a trough in hitting pressure so expiry
			// of a tentative stroke cannot lock out the following drive.
			// A continuous push never re-arms on elapsed time alone.
			if (!bServing && Time - Current.PeakTime >= .18 && StrokeSpeed < Tuning.EndShare * Peak)
				bArmed = true;
			// A brief roll still belongs to the same motion. A fresh
			// acceleration after that trough can start a separate gesture.
			if (Speed < Tuning.EndShare * Peak || Current.bWithdrawn || Time - Current.StartTime > 0.55 ||
				(bArmed && StrokeSpeed > Peak))
			{
				Current.bFinished = true;
				bSwinging = false;
				bArmed = bArmed || Speed < 0.5 * Tuning.StartSpeed || Current.bWithdrawn;
			}
			else if (StrokeSpeed > Peak && bEligible)
			{
				RecordPeak(Current, Peak);
			}
			return;
		}

		// A shallow dip in forward speed as the wrist turns can finish a
		// tentative touch just before the real acceleration. Refine that same
		// swing during the re-arm interval, without firing a second hit.
		// A service gather can turn directly into a downward or sideways
		// brush without stopping. It is still the same toss and gesture.
		const bool bSweep = bServing && bBrush && TurnRate > 4.;
		if (Current.bFinished && !Current.bWithdrawn && (bSweep || bForehand == Current.bForehand) &&
			Time - Current.PeakTime < (bSweep ? .38 : .18) && Step <= .05 && Peak < (bSweep ? 2.5 : 1.5) &&
			bEligible && StrokeSpeed > FMath::Max(1.6, 1.5 * Peak))
		{
			RecordPeak(Current, Peak);
			Current.bFinished = false;
			bSwinging = true;
			bArmed = false;
			return;
		}

		// A flick can change direction while the hand is still moving toward the net.
		// Arm on a local trough too, so the stronger downswing can replace a lift.
		if (Speed < 0.5 * Tuning.StartSpeed || Current.bWithdrawn ||
			(Current.bFinished && Time - Current.PeakTime > 0.11 && Speed < 0.50 * Peak)) bArmed = true;
		const bool bReset = !Current.Id || Current.bWithdrawn || Time - Current.PeakTime >= 0.18;
		if (!bArmed || !bReset || !bEligible || StrokeSpeed < Tuning.StartSpeed || Step > 0.05)
		{
			CandidatePeak = Travel = 0.;
			return;
		}
		if (CandidatePeak == 0.)
		{
			Candidate = {};
			Candidate.StartTime = Time;
			Candidate.Draw = DrawDistance;
		}
		if (StrokeSpeed > CandidatePeak) RecordPeak(Candidate, CandidatePeak);
		// Require distance as well as time. A deliberate push can be very slow. Backdate to onset.
		Travel += StrokeSpeed * FMath::Min(Step, 0.012);
		// The grip leads the tip in a short flick. Count travel already
		// measured on the approach when the hand is accelerating and
		// presenting a face. A shake or a single sample from rest still
		// needs independent evidence before it can start a stroke.
		const double Prior = TravelLine.X - Hand.X * Weight;
		const double Drive = ToGame(Acceleration).X;
		// Less grip travel precedes a sharp reversal than a long drive.
		// Still require an earlier, independent sample moving forward.
		const double Impulse = FMath::SmoothStep(16., 52., Drive);
		const double Lead = bServing ? 0. : FMath::SmoothStep(.001, .009 - .006 * Impulse, Prior) *
			FMath::SmoothStep(.24, .84, Hand.X) * FMath::SmoothStep(.22, .68, Facing) *
			FMath::SmoothStep(3., 16., Drive);
		const double Soft = Candidate.bBrush ? 0. : 1. - FMath::SmoothStep(.72, .95, CandidatePeak);
		const double Distance = .018 - .002 * Soft - (.008 + .004 * Impulse) * Lead;
		const double Duration = (.009 + .015 * Soft) * (1. - Lead);
		// The approach is already in progress when the wrist catches up.
		// Count at most one prior sample of forward grip travel, in
		// proportion to the measured acceleration and face presentation.
		const double Approach = FMath::Min(.004, FMath::Max(0., Prior)) * Lead;
		if (Travel + Approach < Distance || Time - Candidate.StartTime + FMath::Min(Step, .012) * Lead < Duration) return;
		// A turned wrist can expose the rubber halfway through a decelerating
		// reset. For a slow onset, require either a new peak or sustained
		// motion. A jab that accelerates even for one sample stays immediate.
		if (!bServing && Lead < .8 && CandidatePeak < 1.5 && Candidate.PeakTime == Candidate.StartTime &&
			(Time - Candidate.StartTime < .075 || Speed < .9 * CandidatePeak)) return;
		// What only slows down after a long stroke is the end of that stroke. A new one has to speed up first.
		if (Current.Id && !Current.bWithdrawn && bForehand == Current.bForehand && Candidate.PeakTime == Candidate.StartTime &&
			Time - Current.PeakTime < .45 && Speed < .9 * CandidatePeak) return;
		Current = Candidate;
		Current.SampleTime = Time;
		Current.Id = ++Swings;
		bRecovering = false;
		Peak = CandidatePeak;
		CandidatePeak = Travel = Retreat = 0.;
		bSwinging = true;
		bArmed = false;
	}

	FPaddlePose FSwingReader::Pose(double Lead) const
	{
		const double Rate = SmoothRate.Size();
		const double Horizon = FMath::Clamp(Lead, 0., 0.045);
		const FQuat Turn = Rate > 1.e-3 ? FQuat(SmoothRate / Rate, FMath::Min(Rate * Horizon, 0.48)) : FQuat::Identity;
		const FQuat Ahead = Turn * Smooth;
		FPaddlePose Result;
		Result.bTracked = bCentred;
		Result.Draw = FMath::SmoothStep(0.012, 0.31, DrawDistance - ToGame(Velocity).X * Horizon);
		Result.Along = ToGame(Ahead.RotateVector(FVector::YAxisVector));
		Result.Face = ToGame(Ahead.RotateVector(FVector::ZAxisVector));
		const FVector Drift = Velocity - Offset / Tuning.OffsetMemory;
		const FVector Prediction = (Drift * Horizon).GetClampedToMaxSize(0.07);
		Result.Offset = ToGame((Offset + Prediction).GetClampedToMaxSize(0.35));
		return Result;
	}
}
