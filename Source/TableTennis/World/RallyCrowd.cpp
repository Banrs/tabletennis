#include "World/RallyCrowd.h"

namespace Rally
{
	FHighlight FHighlight::From(const FMatch& Match)
	{
		FHighlight Point;
		if (Match.PointReason == EPointReason::None || Match.Practising()) return Point;
		const bool bWon = Match.Hitter == Match.PointWinner;
		const int32 Top = FMath::Max(Match.Score[0], Match.Score[1]);
		// A winner is worth more the harder it was hit. A mistake after a long rally still earns applause.
		const double Struck = bWon ? FMath::SmoothStep(9., 22., Match.LaunchSpeed) : 0.;
		const double Lasted = FMath::SmoothStep(3., 14., double(Match.RallyLength));
		if (bWon && Match.RallyLength > 1 && Match.Bodies[Match.PointWinner].Stroke == EStroke::Smash) Point.Kind = EHighlight::Smash;
		else if (Match.RallyLength >= Long) Point.Kind = EHighlight::LongRally;
		else if (bWon && Match.RallyLength == 1) Point.Kind = EHighlight::Ace;
		Point.Thrill = .15 + .34 * Struck + .48 * Lasted;
		if (Point.Kind == EHighlight::Smash) Point.Thrill += .22;
		if (Point.Kind == EHighlight::Ace) Point.Thrill += .22;
		if (Top >= Match.TargetScore() - 1) Point.Thrill += .12;
		if (Match.PointReason == EPointReason::ServiceFault) Point.Thrill = .1;
		Point.Thrill = FMath::Clamp(Point.Thrill, 0., 1.);
		return Point;
	}

	FCrowd::ESound FCrowd::Hear(const FMatch& Match, const FMatchEvent& Event)
	{
		if (Event.Kind == EMatchEvent::Point)
		{
			const double Thrill = FHighlight::From(Match).Thrill;
			const bool bUp = Thrill > .62;
			ClapShare = .45 + .55 * Thrill;
			ClapLeft = .7 + 1.5 * Thrill;
			CheerShare = bUp ? FMath::SmoothStep(.40, .90, Thrill) : 0.;
			CheerLeft = bUp ? .7 + .8 * Thrill : 0.;
			Loudness = .25 + .75 * Thrill;
			return bUp ? ESound::Cheer : ESound::Clap;
		}
		if (Event.Kind == EMatchEvent::Game)
		{
			ClapShare = CheerShare = Loudness = 1.;
			CheerLeft = 4.2;
			ClapLeft = 8.;
			return ESound::Cheer;
		}
		// A drawn breath when a real smash comes back, or when the ball clips the net and carries on.
		const bool bSaved = Event.Kind == EMatchEvent::Strike && Match.RallyLength > 2 &&
			Match.Bodies[1 - Event.Player].Stroke == EStroke::Smash;
		const bool bClipped = Event.Kind == EMatchEvent::NetTouch && Match.Phase == EPhase::Rally && Match.RallyLength > 1;
		if ((bSaved || bClipped) && SinceGasp > 3.5)
		{
			SinceGasp = 0.;
			Loudness = bSaved ? .8 : .45;
			return ESound::Gasp;
		}
		return ESound::None;
	}

	void FCrowd::Update(const FMatch& Match, double Delta)
	{
		SinceGasp += Delta;
		// Quiet, please.
		if (Match.Phase == EPhase::Toss || Match.Phase == EPhase::Rally) ClapLeft = CheerLeft = 0.;
		ClapLeft = FMath::Max(0., ClapLeft - Delta);
		CheerLeft = FMath::Max(0., CheerLeft - Delta);
		const auto Ease = [Delta](double& Value, double Goal, double Rise, double Fall)
		{
			Value = FMath::Lerp(Goal, Value, FMath::Exp(-Delta * (Goal > Value ? Rise : Fall)));
		};
		Ease(Clapping, ClapLeft > 0. ? ClapShare : 0., 7., 2.6);
		Ease(Cheering, CheerLeft > 0. ? CheerShare : 0., 8., 3.2);
	}
}
