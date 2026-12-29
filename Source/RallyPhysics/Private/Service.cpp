#include "StrokePath.h"

namespace Rally
{
	namespace
	{
		struct FServiceProbe
		{
			double First = 0.;
			double Second = 0.;
			double Across = 0.;
			double Clearance = -1.;
		};

		// Evaluate with the same flight and friction as the match. Use larger integration steps
		// away from the table. Only the two impacts and the tape need full collision resolution.
		bool ProbeService(FBallState State, double Direction, FServiceProbe& Out)
		{
			int32 Bounces = 0;
			for (int32 I = 0; I < 180; ++I)
			{
				const FVector Old = State.Position;
				const double Step = 1. / 120.;
				FBallContacts Contacts;
				if (Old.Z > Court::BallRadius + FMath::Max(0., -State.Velocity.Z) * Step + 0.004 &&
					FMath::Abs(Old.X) > Court::BallRadius + FMath::Abs(State.Velocity.X) * Step + 0.006)
				{
					Fly(State, Step);
				}
				else
				{
					Advance(State, Step, &Contacts);
				}
				if (Old.X * Direction < 0. && State.Position.X * Direction >= 0.)
				{
					const double Alpha = -Old.X / (State.Position.X - Old.X);
					Out.Clearance = FMath::Lerp(Old.Z, State.Position.Z, Alpha) - Court::NetHeight - Court::BallRadius;
				}
				for (const FBallContact& Contact : Contacts)
				{
					if (Contact.Surface != EBallSurface::Table || Contact.Normal.Z < 0.99) return false;
					if (++Bounces == 1)
					{
						Out.First = -Direction * Contact.Position.X;
						if (Out.First < 0.08 || Out.First > Court::HalfLength - 0.045) return false;
					}
					else
					{
						Out.Second = Direction * Contact.Position.X;
						Out.Across = Contact.Position.Y;
						return Out.Second > 0.10 && Out.Second < Court::HalfLength - 0.04 &&
							FMath::Abs(Out.Across) < Court::HalfWidth - 0.045 && Out.Clearance > 0.018;
					}
				}
				if (State.Position.Z < 0. || Direction * State.Position.X > Court::HalfLength || Direction * State.Velocity.X <= 0.) return false;
			}
			return false;
		}
	}

	FBallState AssistServe(const FBallState& Incoming, const FSwing& Swing, const FStrokePath& Stroke, double Direction)
	{
		const FVector Velocity = Stroke.ServeInput;
		const double Brush = FMath::Abs(Velocity.Y);
		const double Cut = Stroke.ServeCut;
		// Separate pressure into the table from speed along the rubber. A
		// lively wrist can produce a very short serve with a lot of rotation.
		const double Pressure = FMath::Clamp((Velocity.X * Direction + .12 * Brush - 2.35) / 4.15, 0., 1.);
		// Cut and length are independent. A genuinely forward stroke can
		// still skid all the way through the end line carrying underspin.
		const double Drive = FMath::SmoothStep(.32, .87, Pressure);
		const double Power = Pressure * (1. - .59 * Cut * (1. - Drive));
		// A low, heavily cut ball loses most of its forward speed at the
		// bounce. Leave space to play over the net and reach the second hop.
		// Keep a light wrist-only brush short enough to bounce twice.
		// More forward pressure needs a deeper target as the cut checks.
		const double Carry = FMath::SmoothStep(.08, .42, Pressure);
		const double Check = Cut * Carry * (1. - FMath::SmoothStep(.15, .27, Incoming.Position.Z));
		const double Depth = FMath::Lerp(.515 + .125 * Check, 1.22, Power);
		const double First = FMath::Lerp(.49 + .08 * Check, 1.21, Power);
		const double Across = .55 * FMath::Tanh(2.55 * Stroke.Aim);
		const double Pace = FMath::Lerp(4.4, 9.1, Power);
		// When a low brush can clear the tape on two different arcs,
		// preserve length on the receiving side through that transition.
		const double LengthWeight = 1. + 3.5 * Cut * (1. - Drive);
		// Include the measured wrist speed before the reach limiter clips
		// the blade path. Two hard cuts should still differ at full extension.
		const double BrushDown = .64 * Stroke.ServeBrushDown + .50 * FMath::Max(0., -Swing.Velocity.Z)
			+ .26 * Cut * Velocity.Size2D();
		const double Under = 42. + 335. * FMath::Tanh(.181 * BrushDown);
		// A pushed serve is nearly flat. One that is driven has topspin, or it could not come down in time: 15 to 25
		// turns a second. Good players put about 45 on a serve.
		const double Top = FMath::Lerp(30. + 110. * FMath::Sqrt(Pressure) + 32. * Velocity.Z, -Under, Cut);
		const double Side = -249. * FMath::Tanh(Velocity.Y * Direction * .252);
		const double Turn = FMath::Atan2(Across - Incoming.Position.Y, Depth - Direction * Incoming.Position.X)
			- Direction * Side * .00039;
		const FVector Forward(Direction * FMath::Cos(Turn), FMath::Sin(Turn), 0.);
		const FVector Spin = (FVector::UpVector ^ Forward) * Top + FVector::UpVector * Side;
		// Met low, a serve either drops softly over the net or drives low across it, because between them no
		// legal one is left. Below 15 cm that takes away 4 to 5 m/s even with topspin, and below 25 cm 4 to 6 without.
		// The hand decides which. The height of the toss must not, so the other kind is only played when this
		// one cannot land. Topspin closes the gap from about 25 cm up, and the speed rises evenly there.
		const double Between = FMath::Lerp(5., 4.7, Cut);
		FBallState Best = Incoming;
		double BestCost = TNumericLimits<double>::Max();
		double BestAngle = 0.;
		double BestSpeed = Pace;

		const auto Try = [&](double Speed, double Angle)
		{
			FBallState Trial = Incoming;
			Trial.Spin = Spin;
			Trial.Velocity = Speed * (Forward * FMath::Cos(Angle) + FVector::UpVector * FMath::Sin(Angle));
			FServiceProbe Result;
			if (!ProbeService(Trial, Direction, Result)) return;
			const double Cost = LengthWeight * FMath::Square(Result.Second - Depth) + .65 * FMath::Square(Result.Across - Across)
				+ .17 * FMath::Square(Result.First - First) + 5. * FMath::Square(Result.Clearance - .045)
				+ .022 * FMath::Square(Speed - Pace)
				+ ((Speed < Between) == (Pace < Between) ? 0. : 1.);
			if (Cost < BestCost)
			{
				Best = Trial;
				BestCost = Cost;
				BestAngle = Angle;
				BestSpeed = Speed;
			}
		};

		const double Drop = FMath::Max(0., Incoming.Position.Z - Court::BallRadius);
		if (Drop < .15)
		{
			// At low contact the fast branch is only a few tenths of a
			// degree wide. Seed it by distance to the first bounce.
			for (const double Speed : { 7., 8., 9., 10., 11., 12., 13.5 })
			{
				for (int32 I = 0; I < 15; ++I)
				{
					const double Run = (-Direction * Incoming.Position.X - Court::HalfLength + .046 + .032 * I) /
						FMath::Max(.5, Direction * Forward.X);
					Try(Speed, FMath::Atan2(.5 * Court::Gravity * FMath::Square(Run / Speed) - Drop, Run));
				}
			}
		}
		// Contact below the tape leaves two families of legal flight. A quick
		// serve drives down close to the baseline. A slower one rises slightly
		// before bouncing near the net. Seed the latter by the vertical speed
		// needed to clear the tape on the rebound. Otherwise an angular search
		// can miss the narrow short-serve window altogether.
		if (Drop < .245 && (Power < .58 || BestCost == TNumericLimits<double>::Max()))
		{
			const double Rise = FMath::Sqrt(2. * Court::Gravity * FMath::Max(0., .225 - Drop));
			for (double Horizontal : { 2.65, 3., 3.35, 3.7, 4.05, 4.4, 4.75 })
			{
				for (int32 I = -2; I <= 3; ++I)
				{
					const double Up = Rise + I * .13;
					Try(FMath::Sqrt(Horizontal * Horizontal + Up * Up), FMath::Atan2(Up, Horizontal));
				}
			}
		}
		for (const double Scale : { 1., .87, 1.14, .74, 1.30, .61, 1.49 })
		{
			const double Speed = Pace * Scale;
			const double Centre = FMath::Atan2(0.5 * Court::Gravity * FMath::Square(0.77 / Speed) - Drop, 0.77);
			for (int32 I = -14; I <= 14; ++I) Try(Speed, Centre + FMath::DegreesToRadians(1.6 * I));
			if (BestCost < .026) break;
		}
		if (BestCost == TNumericLimits<double>::Max())
		{
			// Unreachable combination of contact height and spin. Still send the physical ball.
			StrikeWithRubber(Best, Stroke.Contact.Face(Stroke.bForehand), Velocity);
			return Best;
		}
		for (double Radius : { 1.2, .60, .30, .15, .075 })
		{
			const double Angle = BestAngle;
			const double Speed = BestSpeed;
			for (int32 I = -1; I <= 1; ++I)
			{
				const double V = Speed + I * Radius * .29;
				if (I) Try(V, Angle);
				Try(V, Angle - FMath::DegreesToRadians(Radius));
				Try(V, Angle + FMath::DegreesToRadians(Radius));
			}
		}
		return Best;
	}
}
