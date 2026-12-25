#include "BallPhysics.h"

namespace Rally
{
	using namespace Court;

	namespace
	{
		// Conti et al. 2026, arXiv:2606.28805, tables I to III. The paper does not say
		// how the Magnus rows are joined, so both tables are interpolated over speed.
		struct FDragRow { double Speed; double SpinRatio[6]; double Value[6]; };
		constexpr FDragRow DragRows[] = {
			{ 2.5,  { 0., 0.3, 0.70, 0.95, 1.5, 2. }, { 0.55, 0.55, 0.55, 0.55, 0.55, 0.55 } },
			{ 7.5,  { 0., 0.4, 0.75, 1.10, 1.3, 2. }, { 0.49, 0.49, 0.55, 0.48, 0.53, 0.53 } },
			{ 12.5, { 0., 0.4, 0.62, 0.95, 1.3, 2. }, { 0.47, 0.47, 0.53, 0.41, 0.48, 0.48 } },
			{ 17.5, { 0., 0.4, 0.50, 0.84, 1.2, 2. }, { 0.47, 0.47, 0.51, 0.37, 0.45, 0.45 } },
		};

		struct FMagnusRow { double Speed, Slope, Offset, Break, A, B, C; };
		constexpr FMagnusRow MagnusRows[] = {
			{ 2.0,  0.,       0.080, 150., -1.852e-7, -1.296e-4, 0.0983 },
			{ 3.5,  -1.1e-3,  0.310, 200., -1.667e-7, -3.333e-5, 0.1 },
			{ 7.5,  -8.0e-4,  0.370, 350., -2.000e-7, 1.700e-4,  0.0587 },
			{ 10.5, -6.58e-4, 0.375, 440., -2.604e-7, 3.646e-4,  -0.0225 },
			{ 13.5, -5.6e-4,  0.383, 550., -3.571e-7, 5.357e-4,  -0.0893 },
			{ 17.0, -4.48e-4, 0.371, 650., -1.000e-7, 2.300e-4,  -0.0375 },
		};

		double DragAt(const FDragRow& Row, double SpinRatio)
		{
			for (int32 I = 1; I < 6; ++I)
			{
				if (SpinRatio <= Row.SpinRatio[I])
				{
					const double Alpha = (SpinRatio - Row.SpinRatio[I - 1]) / (Row.SpinRatio[I] - Row.SpinRatio[I - 1]);
					return FMath::Lerp(Row.Value[I - 1], Row.Value[I], Alpha);
				}
			}
			return Row.Value[5];
		}

		double MagnusAt(const FMagnusRow& Row, double Spin)
		{
			const double Value = Spin <= Row.Break ? Row.Slope * Spin + Row.Offset : (Row.A * Spin + Row.B) * Spin + Row.C;
			return FMath::Max(0., Value);
		}

		/** Drag coefficient of a 40 mm ball. SpinRatio = radius * spin / speed. */
		double DragCoefficient(double Speed, double SpinRatio)
		{
			constexpr int32 Last = UE_ARRAY_COUNT(DragRows) - 1;
			if (Speed <= DragRows[0].Speed) return DragAt(DragRows[0], SpinRatio);
			int32 Row = 1;
			while (Row < Last && Speed > DragRows[Row].Speed) ++Row;
			const FDragRow& Low = DragRows[Row - 1];
			const FDragRow& High = DragRows[Row];
			// The paper extrapolates above 17.5 m/s, up to about 30 m/s.
			const double Alpha = (FMath::Min(Speed, 30.) - Low.Speed) / (High.Speed - Low.Speed);
			return FMath::Max(0.3, FMath::Lerp(DragAt(Low, SpinRatio), DragAt(High, SpinRatio), Alpha));
		}

		/** Spin in rad/s. */
		double MagnusCoefficient(double Speed, double Spin)
		{
			constexpr int32 Last = UE_ARRAY_COUNT(MagnusRows) - 1;
			if (Speed <= MagnusRows[0].Speed) return MagnusAt(MagnusRows[0], Spin);
			if (Speed >= MagnusRows[Last].Speed) return MagnusAt(MagnusRows[Last], Spin);
			int32 Row = 1;
			while (Speed > MagnusRows[Row].Speed) ++Row;
			const double Alpha = (Speed - MagnusRows[Row - 1].Speed) / (MagnusRows[Row].Speed - MagnusRows[Row - 1].Speed);
			return FMath::Lerp(MagnusAt(MagnusRows[Row - 1], Spin), MagnusAt(MagnusRows[Row], Spin), Alpha);
		}

		FVector Acceleration(const FVector& Velocity, const FVector& Spin)
		{
			constexpr double Area = UE_DOUBLE_PI * FlightRadius * FlightRadius;
			constexpr double Volume = 4. / 3. * UE_DOUBLE_PI * FlightRadius * FlightRadius * FlightRadius;
			const double Speed = Velocity.Size();
			FVector Result(0., 0., -Gravity);
			if (Speed > 1e-4)
			{
				const double SpinRate = Spin.Size();
				Result -= Velocity * (0.5 * DragCoefficient(Speed, FlightRadius * SpinRate / Speed) * AirDensity * Area * Speed / BallMass);
				Result += (Spin ^ Velocity) * (MagnusCoefficient(Speed, SpinRate) * AirDensity * Volume / BallMass);
			}
			return Result;
		}
	}

	void Fly(FBallState& Ball, double Seconds)
	{
		// Quadratic spin drag. A heavy brush loses a larger fraction of its
		// rotation than a block (Dittrich §5.3, table 5.4). Use the analytic
		// update for the spin and the mid-step rate for the Magnus force.
		constexpr double SpinDrag = .00026;
		const double Loss = SpinDrag * Ball.Spin.Size() * Seconds;
		const FVector HalfSpin = Ball.Spin / (1. + .5 * Loss);
		const FVector Middle = Ball.Velocity + Acceleration(Ball.Velocity, Ball.Spin) * (0.5 * Seconds);
		Ball.Position += Middle * Seconds;
		Ball.Velocity += Acceleration(Middle, HalfSpin) * Seconds;
		Ball.Spin /= 1. + Loss;
	}
}
