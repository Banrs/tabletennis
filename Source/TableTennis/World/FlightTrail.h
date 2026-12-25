#pragma once

#include "BallPhysics.h"

namespace Rally
{
	/** One fixed step of the visible ball. A fast reversal must pass
	 * through the point of contact even if it falls between two ticks. */
	struct FBallFrame
	{
		struct FLeg
		{
			double Time;
			FVector Position;
			FQuat Orientation;
			FVector Spin;

			FQuat Rotation(double At) const
			{
				return (FQuat::MakeFromRotationVector(Spin * (At - Time)) * Orientation).GetNormalized();
			}
		};

		void Begin(const FBallState& Ball, const FQuat& Orientation, double Seconds)
		{
			Duration = Seconds;
			Legs.Reset();
			Legs.Add({ 0., Ball.Position, Orientation, Ball.Spin });
		}

		void Impact(double Time, const FVector& Position, const FVector& Spin)
		{
			const double At = FMath::Clamp(Time, Legs.Last().Time, Duration);
			Legs.Add({ At, Position, Legs.Last().Rotation(At), Spin });
		}

		FQuat EndRotation() const { return Legs.Last().Rotation(Duration); }

		void Sample(double Fraction, const FVector& End, FVector& Position, FQuat& Orientation) const
		{
			const double At = FMath::Clamp(Fraction, 0., 1.) * Duration;
			int32 I = Legs.Num() - 1;
			while (I > 0 && Legs[I].Time > At) --I;
			const FLeg& From = Legs[I];
			const FLeg* Next = Legs.IsValidIndex(I + 1) ? &Legs[I + 1] : nullptr;
			const double Span = (Next ? Next->Time : Duration) - From.Time;
			Position = FMath::Lerp(From.Position, Next ? Next->Position : End, Span > 0. ? (At - From.Time) / Span : 1.);
			Orientation = From.Rotation(At);
		}

	private:
		TArray<FLeg, TInlineAllocator<3>> Legs;
		double Duration = 0.;
	};

	/** What a ball mostly does as it leaves the rubber. */
	enum class ESpin : uint8 { Flat, Top, Back, Side };

	/** Radians a second, about 13 turns. A ball that spins less than this flies and bounces much like a flat one. */
	inline constexpr double LeastSpin = 80.;
	/** m/s, 43 km/h. Chops and pushes are slower. Backspin on a faster ball is left over from a smash hit downward, which is a flat shot. */
	inline constexpr double FastestSlice = 12.;

	inline ESpin SpinOf(const FBallState& Ball)
	{
		const double Top = Ball.Spin | (FVector::UpVector ^ Ball.Velocity).GetSafeNormal(), Side = Ball.Spin.Z;
		if (FMath::Square(Top) + FMath::Square(Side) < FMath::Square(LeastSpin)) return ESpin::Flat;
		if (FMath::Abs(Side) > FMath::Abs(Top)) return ESpin::Side;
		return Top > 0. ? ESpin::Top : Ball.Velocity.SizeSquared() < FMath::Square(FastestSlice) ? ESpin::Back : ESpin::Flat;
	}

	/**
	 * One solid colour each, clear of the blue table and the teal court. Topspin and backspin are opposites,
	 * so they sit across the colour wheel and one is light where the other is dark.
	 */
	inline FLinearColor SpinColour(ESpin Spin)
	{
		switch (Spin)
		{
		case ESpin::Top: return FLinearColor(1.f, .61f, .003f);
		case ESpin::Back: return FLinearColor(.075f, .004f, .50f);
		case ESpin::Side: return FLinearColor(1.f, .01f, .09f);
		default: return FLinearColor(1.f, .97f, .88f);
		}
	}

	/**
	 * What the ribbon behind the ball says about the shot. The hit decides all of it, and a bounce changes nothing.
	 * Its colour is the kind of spin and nothing else. Its length is the same for every shot, at any speed.
	 * Its width says how much the racket gave the ball, in speed and spin together.
	 * A soft touch leaves a few separate dots instead of a ribbon.
	 */
	struct FFlightTrail
	{
		/** Metres of the ball's path on show: what a typical shot covers in 0.2 s at the fast pace. */
		static constexpr double Length = 1.2;
		/** Share of what is behind that the ribbon hides at the ball. The rest shows through it like tinted glass. */
		static constexpr double Cover = .8;
		/** Where along its length it starts to narrow, and where the colour starts to thin. */
		static constexpr double Narrows = .62, Thins = .75;
		/** Metres from one dot to the next. */
		static constexpr double DotGap = .13;

		FLinearColor Tint = FLinearColor::White;
		/** Share of the ball's own width. */
		double Width = 0.;
		/** 1 for a soft touch, 0 for a real stroke. */
		double Soft = 0.;

		/** The speed at which a ball without spin would carry as much energy, m/s. The ball is a thin shell. */
		static double Strength(const FBallState& Ball)
		{
			return FMath::Sqrt(Ball.Velocity.SizeSquared() + 2. / 3. * FMath::Square(Court::BallRadius) * Ball.Spin.SizeSquared());
		}

		static FFlightTrail From(const FBallState& Ball)
		{
			const double Speed = Ball.Velocity.Size();
			const double Power = FMath::SmoothStep(6., 20., Strength(Ball));
			FFlightTrail Look;
			Look.Tint = SpinColour(SpinOf(Ball));
			Look.Width = .62 + .30 * Power;
			Look.Soft = 1. - FMath::SmoothStep(5., 7.5, Speed);
			return Look;
		}

		struct FSection { double Radius, Opacity; };

		/** Progress runs from 0 at the ball to 1 at the tail. Metres is the distance back along the path. */
		FSection Section(double Progress, double Metres) const
		{
			const double T = FMath::Clamp(Progress, 0., 1.);
			// Full width, then a round end like a long capsule: half an ellipse. Some colour stays so that the shape shows.
			const double Wide = FMath::Sqrt(FMath::Max(0., 1. - FMath::Square(FMath::Max(0., (T - Narrows) / (1. - Narrows)))));
			const double End = 1. - .7 * FMath::SmoothStep(Thins, 1., T);
			const double Dots = FMath::SmoothStep(.35, .75, .5 + .5 * FMath::Cos(UE_DOUBLE_TWO_PI * Metres / DotGap));
			const double Whole = FMath::Lerp(1., Dots, Soft);
			return { Court::BallRadius * Width * Wide * FMath::Lerp(1., .35 + .65 * Dots, Soft), End * Whole };
		}

		FColor Colour(double Opacity) const
		{
			FColor Result = Tint.ToFColor(false);
			Result.A = uint8(FMath::Clamp(255. * Cover * Opacity, 0., 255.));
			return Result;
		}
	};

	/** A flash and a ring that burst from the rubber at contact. The harder the hit, the bigger and brighter. A bounce leaves a small one on the table. */
	struct FContactRing
	{
		static constexpr double Seconds = .24;
		FVector Centre = FVector::ZeroVector, Normal = FVector::ForwardVector;
		FLinearColor Tint = FLinearColor::White;
		double Power = 0., Age = Seconds;

		static FContactRing From(const FVector& At, const FVector& Normal, const FBallState& Ball)
		{
			return { At, Normal, SpinColour(SpinOf(Ball)), FMath::SmoothStep(4., 22., Ball.Velocity.Size()), 0. };
		}

		/** Where the ball landed, flat on the surface. */
		static FContactRing Bounce(const FVector& At, double LaunchSpeed)
		{
			return { At, FVector::UpVector, SpinColour(ESpin::Flat), .10 + .30 * FMath::SmoothStep(6., 24., LaunchSpeed), 0. };
		}

		bool IsLive() const { return Age < Seconds; }
		/** Outer and inner radius in metres, and opacity. */
		FVector Shape() const
		{
			const double T = FMath::Clamp(Age / Seconds, 0., 1.);
			const double Open = 1. - FMath::Cube(1. - T);
			const double Outer = .035 + (.06 + .30 * Power) * Open;
			return { Outer, Outer * FMath::Lerp(.30, .86, Open), (.55 + .45 * Power) * (1. - T * T) };
		}
		/** Opacity of the white flash in the middle. Over in a few frames. */
		double Flash() const { return (.25 + .75 * Power) * FMath::Square(1. - FMath::Clamp(Age / .10, 0., 1.)); }
	};

	/** One ring of fixed-step positions shared by the two views. */
	struct FFlightHistory
	{
		/** Half a second of steps, so that a slow ball fills its ribbon too. */
		static constexpr int32 Capacity = 120;
		void Reset() { Count = 0; }
		void Record(const FBallState& Ball)
		{
			if (!Count) Signature = FFlightTrail::From(Ball);
			Head = (Head + Capacity - 1) % Capacity;
			Path[Head] = Ball.Position;
			Count = FMath::Min(Count + 1, Capacity);
		}
		int32 Num() const { return Count; }
		const FVector& At(int32 I) const { return Path[(Head + I) % Capacity]; }
		const FFlightTrail& Look() const { return Signature; }

	private:
		FVector Path[Capacity];
		FFlightTrail Signature{};
		int32 Head = 0, Count = 0;
	};
}
