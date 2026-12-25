#include "BodyTracker.h"

namespace Rally
{
	namespace
	{
		/** Seconds of standing still before the middle is set. */
		constexpr double StandTime = 1.0;
		/** A step in the setup ends at least this far from the middle, and the player stops there. Metres, seconds and m/s. */
		constexpr double LeastStep = .22, StepHold = .35, StepStill = .30;
		/** The second step has to be about as long as the first, so that coming back past the middle does not count. */
		constexpr double LeftShare = .60;
		/** How far the middle may wander from the one the setup found, metres. Further, and one side would run out of room. */
		constexpr double MiddleDrift = .12;
		/** How hard people push off, as noise for the filters. m/s2. */
		constexpr double SidePush = 5.5, BackPush = 3.2;
		/** Spread of one measurement in metres, sideways and front to back, at a trusted pose. */
		constexpr double SideNoise = .014, BackNoise = .060;
		/** A joint below the first is not used. Above the second it is trusted fully. */
		constexpr double FaintJoint = .15, ClearJoint = .50;
		/** Seconds without a pose before the camera starts to lose its say, and how long that takes. */
		constexpr double Patience = .25, FadeOut = .35, FadeIn = .60;
		/** Room around the resting place that does nothing, metres. A sway of the hips stays inside it. */
		constexpr double StillSide = .05, StillBack = .10;
		/** Full scale front to back, metres. */
		constexpr double FullBack = .50, FullIn = .42;
		/** A reading only moves once the player has left this much room, so noise never reaches the feet. */
		constexpr double SlackSide = .012, SlackBack = .035;
		/** Nobody moves faster than this. m/s. */
		constexpr double Quickest = 2.8;

		double Clear(double Confidence) { return FMath::SmoothStep(FaintJoint, ClearJoint, Confidence); }

		double Median(TArray<double>& Values)
		{
			Values.Sort();
			return Values.IsEmpty() ? 0. : Values[Values.Num() / 2];
		}

		double Shape(double Metres, double Still, double Full)
		{
			// Start gently at the edge of the still zone. The slope never exceeds that of the rest.
			constexpr double Bend = .06;
			const double Moved = FMath::Max(0., FMath::Abs(Metres) - Still);
			const double Eased = Moved < Bend ? .5 * Moved * Moved / Bend : Moved - .5 * Bend;
			return FMath::Sign(Metres) * FMath::Min(1., Eased / FMath::Max(.05, Full - Still - .5 * Bend));
		}

		/** The larger of the two, without a corner where they cross. */
		double Larger(double A, double B)
		{
			constexpr double Blend = .03;
			return .5 * (A + B + FMath::Sqrt(FMath::Square(A - B) + Blend * Blend));
		}
	}

	void FBodyAxis::Begin(double Value)
	{
		At = Value;
		Speed = Mixed = 0.;
		Spread = .0025;
		SpeedSpread = .25;
	}

	void FBodyAxis::Advance(double T, double Push)
	{
		if (T <= 0.) return;
		At += Speed * T;
		const double Q = Push * Push * T;
		Spread += T * (2. * Mixed + T * SpeedSpread) + Q * T * T / 3.;
		Mixed += T * SpeedSpread + .5 * Q * T;
		SpeedSpread += Q;
	}

	void FBodyAxis::Correct(double Value, double Noise)
	{
		const double Total = Spread + Noise * Noise;
		const double Gain = Spread / Total, SpeedGain = Mixed / Total;
		const double Error = Value - At;
		At += Gain * Error;
		Speed += SpeedGain * Error;
		SpeedSpread -= SpeedGain * Mixed;
		Mixed *= 1. - Gain;
		Spread *= 1. - Gain;
	}

	void FBodyTracker::Begin(int32 InPlayers)
	{
		Players = FMath::Clamp(InPlayers, 1, MaxPlayers);
		Frame = {};
		for (FTrack& Track : Tracks) Track = {};
		BeginSetup(false);
	}

	void FBodyTracker::BeginSetup(bool bGuided)
	{
		Stage = EBodySetup::Stand;
		bSteps = bGuided;
		for (FStill& S : Still) S = {};
		for (FTrack& Track : Tracks)
		{
			Track.Reached[0] = Track.Reached[1] = Track.Held = 0.;
			Track.Body = INDEX_NONE;
			Track.Trust = 0.;
		}
	}

	FBodyTracker::FTrunk FBodyTracker::Trunk(const FSeenBody& Body, int32 Index, const FTrack* Known) const
	{
		FTrunk T;
		T.Body = Index;
		const FSeenJoint& Root = Body[EJoint::Root], & Neck = Body[EJoint::Neck];
		const FSeenJoint& LH = Body[EJoint::LeftHip], & RH = Body[EJoint::RightHip];
		const FSeenJoint& LS = Body[EJoint::LeftShoulder], & RS = Body[EJoint::RightShoulder];
		// The middle of the pelvis stays put when the body turns above it. One hip alone does not.
		const double Pair = FMath::Min(LH.Confidence, RH.Confidence);
		const double Hips = FMath::Max(Root.Confidence, Pair);
		const double Chest = FMath::Max(Neck.Confidence, FMath::Min(LS.Confidence, RS.Confidence));
		if (Hips > FaintJoint)
		{
			const double A = Clear(Root.Confidence) + UE_SMALL_NUMBER, B = Clear(Pair);
			T.Hips = (Root.At * A + .5 * (LH.At + RH.At) * B) / (A + B);
			T.bHips = true;
		}
		if (Chest > FaintJoint)
		{
			T.Neck = Neck.Confidence > FaintJoint ? Neck.At : .5 * (LS.At + RS.At);
		}
		if (FMath::Min(LS.Confidence, RS.Confidence) > FaintJoint) T.Shoulders = FVector2D::Distance(LS.At, RS.At);
		if (T.bHips && Chest > FaintJoint)
		{
			T.Torso = FVector2D::Distance(T.Neck, T.Hips);
			T.Trust = FMath::Min(Clear(Hips), Clear(Chest));
		}
		else if (!T.bHips && Chest > FaintJoint && Known)
		{
			// A chair or the edge of the picture hides the hips. The neck stands in for them for a while.
			T.Hips = T.Neck - Known->Upright;
			T.Trust = .5 * Clear(Chest);
		}
		return T;
	}

	double FBodyTracker::Size(const FTrack& Track, const FTrunk& T) const
	{
		if (Track.HomeTorso <= 0.) return 1.;
		// A bend shortens the trunk and a turn narrows the shoulders. Neither ever makes them look larger,
		// so whichever has shrunk less is nearer the truth.
		const double Length = T.Torso / Track.HomeTorso;
		const double Breadth = Track.HomeShoulders > 0. && T.Shoulders > 0. ? T.Shoulders / Track.HomeShoulders : Length;
		if (T.Torso <= 0.) return Breadth > 0. ? Breadth / Track.HomeSize : 1.;
		return Larger(Length, FMath::Min(Breadth, 2. * Length)) / Track.HomeSize;
	}

	double FBodyTracker::Across(const FTrack& Track, const FTrunk& T, double Seen) const
	{
		const double Metre = FMath::Max(.02, Track.HomeTorso * Seen / TorsoMetres);
		// Facing the camera, the player's right is on the left of the picture.
		return (bMirrored ? 1. : -1.) * T.Hips.X / Metre;
	}

	double FBodyTracker::Away(const FTrack& Track, const FTrunk& T, double Seen) const
	{
		const double Hips = Lens * TorsoMetres / FMath::Max(.01, Track.HomeTorso) * (1. / FMath::Clamp(Seen, .3, 3.) - 1.);
		if (Track.HomeShoulders <= 0. || T.Shoulders <= 0. || T.Torso <= 0.) return Hips;
		// Somebody who bends down brings their shoulders to the camera, not their hips. A short trunk below
		// shoulders of the usual width gives it away.
		const double Short = 1. - T.Torso / Track.HomeTorso * Track.HomeShoulders / T.Shoulders;
		return Hips + .85 * TorsoMetres * FMath::Sqrt(FMath::Clamp(Short - .06, 0., .6));
	}

	void FBodyTracker::See(const FSeenFrame& Next)
	{
		if (Next.Taken <= Frame.Taken) return;
		const double Seconds = Frame.Taken > 0. ? FMath::Min(.25, Next.Taken - Frame.Taken) : 0.;
		Frame = Next;
		TArray<FTrunk> Trunks;
		for (int32 I = 0; I < Frame.Bodies.Num(); ++I)
		{
			const FTrunk T = Trunk(Frame.Bodies[I], I, nullptr);
			if (T.bHips || Stage != EBodySetup::Stand) Trunks.Add(T);
		}
		if (Stage == EBodySetup::Stand)
		{
			// The steps start from here, so the middle needs a good view with room on both sides.
			if (bSteps && Sight(Frame.Taken) != EBodySight::Good) Trunks.Reset();
			Stand(Trunks);
		}
		else
		{
			Follow(Trunks);
			if (Stage != EBodySetup::Done) CheckSteps(Seconds);
		}
	}

	void FBodyTracker::Stand(const TArray<FTrunk>& Trunks)
	{
		// Take the nearest people. Somebody on the sofa behind them looks smaller.
		TArray<FTrunk> Near;
		for (const FTrunk& T : Trunks) if (T.Trust > .6 && T.Torso > .06) Near.Add(T);
		Near.Sort([](const FTrunk& A, const FTrunk& B) { return A.Torso > B.Torso; });
		if (Near.Num() < Players)
		{
			for (FStill& S : Still) S = {};
			for (FTrack& Track : Tracks) Track.Body = INDEX_NONE;
			return;
		}
		Near.SetNum(Players);
		// Player 0 stands on the left as the players see it.
		const double Right = bMirrored ? 1. : -1.;
		Near.Sort([Right](const FTrunk& A, const FTrunk& B) { return A.Hips.X * Right < B.Hips.X * Right; });
		bool bStill = true;
		for (int32 P = 0; P < Players; ++P)
		{
			FStill& S = Still[P];
			const FTrunk& T = Near[P];
			Tracks[P].Body = T.Body;
			Tracks[P].LastSeen = Frame.Taken;
			Tracks[P].Trust = T.Trust;
			if (S.Since < 0.) S.Since = Frame.Taken;
			// Measured from the first place, so a slow walk does not count as standing.
			if (!S.Samples.IsEmpty() && FVector2D::Distance(S.Samples[0].Hips, T.Hips) > .16 * T.Torso) S = { Frame.Taken, {} };
			if (S.Samples.Num() == 96) S.Samples.RemoveAt(1);
			S.Samples.Add(T);
			bStill &= Frame.Taken - S.Since >= StandTime && S.Samples.Num() >= 8;
		}
		if (!bStill) return;
		for (int32 P = 0; P < Players; ++P)
		{
			SetHome(Tracks[P], Still[P].Samples);
			const FSeenBody& Body = Frame.Bodies[Tracks[P].Body];
			Tracks[P].Shirt = Body.Shirt;
			Tracks[P].bShirt = Body.bShirt;
			Still[P] = {};
		}
		Stage = bSteps ? EBodySetup::Right : EBodySetup::Done;
	}

	void FBodyTracker::SetHome(FTrack& Track, const TArray<FTrunk, TInlineAllocator<96>>& Samples)
	{
		TArray<double> Torso, Shoulders, Place;
		for (const FTrunk& T : Samples)
		{
			Torso.Add(T.Torso);
			if (T.Shoulders > 0.) Shoulders.Add(T.Shoulders);
			Track.Upright = FMath::Lerp(Track.Upright, T.Neck - T.Hips, .3);
		}
		Track.HomeTorso = Median(Torso);
		Track.HomeShoulders = Median(Shoulders);
		// Noise and the soft maximum both make the size read a little large. Take the same amount off for good.
		Track.HomeSize = 1.;
		TArray<double> Sizes;
		for (const FTrunk& T : Samples) Sizes.Add(Size(Track, T));
		Track.HomeSize = FMath::Max(.5, Median(Sizes));
		for (const FTrunk& T : Samples) Place.Add(Across(Track, T, 1.));
		Track.Home = Median(Place);
		Track.HomeBack = 0.;
		Track.Side.Begin(Track.Home);
		Track.Back.Begin(0.);
		Track.Told = FVector2D::ZeroVector;
		Track.bTold = false;
	}

	void FBodyTracker::Follow(const TArray<FTrunk>& Trunks)
	{
		struct FSight { FTrunk Trunk; double Size = 1., Side = 0., Back = 0., Cost = 0.; bool bOK = false; };
		const int32 Count = FMath::Min(Trunks.Num(), 8);
		TArray<FSight, TInlineAllocator<8>> Sights[MaxPlayers];
		for (int32 P = 0; P < Players; ++P)
		{
			FTrack& Track = Tracks[P];
			const double Gone = Frame.Taken - Track.LastSeen;
			for (int32 I = 0; I < Count; ++I)
			{
				FSight S;
				S.Trunk = Trunk(Frame.Bodies[Trunks[I].Body], Trunks[I].Body, &Track);
				S.Size = Size(Track, S.Trunk);
				S.Back = Away(Track, S.Trunk, S.Size);
				// The smoothed distance of the hips sets the scale, so a bent back does not look like a step.
				const double Middle = Lens * TorsoMetres / FMath::Max(.01, Track.HomeTorso);
				const double Near = Gone > .60 ? S.Back : FMath::Lerp(Track.Back.At, S.Back, .15);
				S.Side = Across(Track, S.Trunk, Middle / FMath::Max(.3 * Middle, Middle + Near));
				const double Age = FMath::Min(Gone, .30);
				const double Off = FMath::Abs(S.Side - Track.Side.At - Track.Side.Speed * Age);
				const double Depth = FMath::Abs(S.Back - Track.Back.At);
				// How far somebody can have got since they were last seen.
				const double Reach = .40 + 2.2 * Gone;
				S.Cost = FMath::Square(Off / (.12 + .5 * Gone)) + FMath::Square(Depth / (.45 + .6 * Gone));
				const FSeenBody& Body = Frame.Bodies[S.Trunk.Body];
				const double Shirt = Track.bShirt && Body.bShirt ? FVector::Distance(Track.Shirt, Body.Shirt) : 0.;
				S.Cost += FMath::Min(16., FMath::Square(Shirt / .045));
				// After a long absence anybody standing there is the player, but let a stranger pass first.
				const bool bStranger = Shirt > .13 && Gone < 3.;
				S.bOK = S.Trunk.Trust > .05 && (Off < Reach || Gone > 1.5) && (!bStranger || Gone < .1);
				Sights[P].Add(S);
			}
		}

		// Every way to share out the people in view, and the cheapest of them.
		constexpr double Nobody = 30.;
		int32 Best[MaxPlayers] = { INDEX_NONE, INDEX_NONE };
		double Least = TNumericLimits<double>::Max();
		const bool bCrossed = Players == 2 && FMath::Min(Tracks[0].LastSeen, Tracks[1].LastSeen) < Frame.Taken - .25;
		for (int32 A = -1; A < Count; ++A)
		{
			if (A >= 0 && !Sights[0][A].bOK) continue;
			for (int32 B = -1; B < (Players == 2 ? Count : 0); ++B)
			{
				if (B >= 0 && (B == A || !Sights[1][B].bOK)) continue;
				double Cost = (A < 0 ? Nobody : Sights[0][A].Cost) + (Players < 2 ? 0. : B < 0 ? Nobody : Sights[1][B].Cost);
				// After one hid the other, and with nothing else to go by, people are still on their own side.
				if (bCrossed && A >= 0 && B >= 0 && Sights[0][A].Side > Sights[1][B].Side) Cost += 4.;
				if (Cost >= Least) continue;
				Least = Cost;
				Best[0] = A;
				Best[1] = B;
			}
		}

		const bool bCrowded = Players == 2 && FMath::Abs(Tracks[0].Side.At - Tracks[1].Side.At) < .42;
		for (int32 P = 0; P < Players; ++P)
		{
			FTrack& Track = Tracks[P];
			const double Gone = Frame.Taken - Track.LastSeen;
			Track.Body = INDEX_NONE;
			if (Best[P] < 0) continue;
			const FSight& S = Sights[P][Best[P]];
			Track.Body = S.Trunk.Body;
			Track.LastSeen = Frame.Taken;
			Track.Trust = S.Trunk.Trust;
			if (Gone > .60)
			{
				Track.Side.Begin(S.Side);
				Track.Back.Begin(S.Back);
			}
			else
			{
				Track.Side.Advance(Gone, SidePush);
				Track.Back.Advance(Gone, BackPush);
				const double Doubt = 1. + 3. * (1. - S.Trunk.Trust);
				Track.Side.Correct(S.Side, SideNoise * Doubt * (1. + .8 * Track.Swing));
				// A trunk that suddenly looks small has usually bent and turned, not left.
				const double Shrunk = FMath::SmoothStep(.10, .35, S.Back - Track.Back.At);
				Track.Back.Correct(S.Back, BackNoise * Doubt * (1. + 5. * Track.Swing) * (1. + 1.5 * Shrunk));
			}
			if (S.Trunk.bHips && S.Trunk.Torso > 0.) Track.Upright = FMath::Lerp(Track.Upright, S.Trunk.Neck - S.Trunk.Hips, .08);
			const FSeenBody& Body = Frame.Bodies[Track.Body];
			if (Body.bShirt && !bCrowded && S.Trunk.Trust > .6)
			{
				Track.Shirt = Track.bShirt ? FMath::Lerp(Track.Shirt, Body.Shirt, .03) : Body.Shirt;
				Track.bShirt = true;
			}
		}
	}

	double FBodyTracker::Offset(int32 Player) const
	{
		if (Player < 0 || Player >= Players || Tracks[Player].HomeTorso <= 0.) return 0.;
		const double Off = Tracks[Player].Side.At - Tracks[Player].Home;
		return Stage == EBodySetup::Right ? FMath::Abs(Off) : Off;
	}

	double FBodyTracker::Goal(int32 Player) const
	{
		return Stage == EBodySetup::Left ? FMath::Max(LeastStep, LeftShare * Tracks[Player].Reached[0]) : LeastStep;
	}

	void FBodyTracker::CheckSteps(double Seconds)
	{
		const int32 Way = Stage == EBodySetup::Right ? 0 : 1;
		bool bAll = true;
		int32 Agree = 0;
		for (int32 P = 0; P < Players; ++P)
		{
			FTrack& Track = Tracks[P];
			const double Off = Track.Side.At - Track.Home;
			// They may still be on their way out when the first step counts.
			if (Way == 1) Track.Reached[0] = FMath::Max(Track.Reached[0], Off);
			const double Out = Way == 0 ? Offset(P) : -Offset(P);
			const bool bThere = Out > Goal(P) && FMath::Abs(Track.Side.Speed) < StepStill && Frame.Taken - Track.LastSeen < .1;
			Track.Held = FMath::Max(0., Track.Held + (bThere ? Seconds : -Seconds));
			if (bThere) Track.Reached[Way] = Off;
			bAll &= Track.Held >= StepHold;
			Agree += Off > 0. ? 1 : -1;
		}
		if (!bAll || (Way == 0 && FMath::Abs(Agree) != Players)) return;
		if (Way == 0)
		{
			if (Agree < 0)
			{
				// Everybody stepped to their right and it looked like left, so the picture is a mirror.
				bMirrored = !bMirrored;
				for (FTrack& Track : Tracks)
				{
					Track.Side.At = -Track.Side.At;
					Track.Side.Speed = -Track.Side.Speed;
					Track.Side.Mixed = -Track.Side.Mixed;
					Track.Home = -Track.Home;
					Track.Reached[0] = -Track.Reached[0];
					Track.bTold = false;
				}
				if (Players == 2) Swap(Tracks[0], Tracks[1]);
			}
			for (FTrack& Track : Tracks) Track.Held = 0.;
			Stage = EBodySetup::Left;
			return;
		}
		for (int32 P = 0; P < Players; ++P)
		{
			Step[P] = FMath::Clamp(.5 * (Tracks[P].Reached[0] - Tracks[P].Reached[1]), .28, .60);
			Tracks[P].Held = 0.;
			Tracks[P].Middle = Tracks[P].Home;
		}
		Stage = EBodySetup::Done;
	}

	double FBodyTracker::Progress() const
	{
		double Least = 1.;
		for (int32 P = 0; P < Players; ++P)
		{
			if (Stage == EBodySetup::Stand)
				Least = FMath::Min(Least, Still[P].Since < 0. ? 0. : (Frame.Taken - Still[P].Since) / StandTime);
			else if (Stage != EBodySetup::Done)
			{
				const double Out = Stage == EBodySetup::Right ? Offset(P) : -Offset(P);
				Least = FMath::Min(Least, .7 * FMath::Clamp(Out / Goal(P), 0., 1.) + .3 * Tracks[P].Held / StepHold);
			}
		}
		return FMath::Clamp(Least, 0., 1.);
	}

	FBodyReading FBodyTracker::Read(int32 Player, double Now)
	{
		FBodyReading R;
		if (Player < 0 || Player >= Players) return R;
		FTrack& Track = Tracks[Player];
		const double Seconds = Track.ReadAt < 0. ? 0. : FMath::Clamp(Now - Track.ReadAt, 0., .1);
		Track.ReadAt = Now;
		const double Age = FMath::Max(0., Now - Track.LastSeen);
		const double Trusted = Stage == EBodySetup::Done && Age < Patience ? Track.Trust : 0.;
		Track.Weight = Trusted > Track.Weight ? FMath::Min(Trusted, Track.Weight + Seconds / FadeIn) :
			FMath::Max(Trusted, Track.Weight - Seconds / FadeOut);
		if (Track.HomeTorso <= 0.) return R;

		// Go on at the last speed for about as long as a picture takes to get here, then ease to a stop.
		const auto Ahead = [Age](double Tail) { return Tail * (1. - FMath::Exp(-FMath::Min(Age, .25) / Tail)); };
		const FVector2D Place(Track.Side.At + Track.Side.Speed * Ahead(.08) - Track.Home,
			Track.Back.At + Track.Back.Speed * Ahead(.05) - Track.HomeBack);
		if (!Track.bTold || Track.Weight <= 0.)
		{
			Track.Told = Place;
			Track.bTold = true;
		}
		else
		{
			const auto Drag = [Seconds](double Told, double To, double Slack)
			{
				const double Want = FMath::Clamp(Told, To - Slack, To + Slack);
				return Told + FMath::Clamp(Want - Told, -Quickest * Seconds, Quickest * Seconds);
			};
			Track.Told.X = Drag(Track.Told.X, Place.X, SlackSide);
			Track.Told.Y = Drag(Track.Told.Y, Place.Y, SlackBack);
		}
		R.Metres = Track.Told;
		R.Side = Shape(Track.Told.X, StillSide, Step[Player]);
		R.Back = Shape(Track.Told.Y, StillBack, Track.Told.Y > 0. ? FullBack : FullIn);
		R.Weight = Track.Weight;
		return R;
	}

	void FBodyTracker::SetSwing(int32 Player, double Amount)
	{
		if (Player >= 0 && Player < MaxPlayers) Tracks[Player].Swing = FMath::Clamp(Amount, 0., 1.);
	}

	void FBodyTracker::Settle(FTrack& Track, double Home) const
	{
		// Setting the grip or waiting at one side must not turn that side into the middle.
		Track.Home = bSteps ? FMath::Clamp(Home, Track.Middle - MiddleDrift, Track.Middle + MiddleDrift) : Home;
	}

	void FBodyTracker::Recentre(int32 Player)
	{
		if (Player < 0 || Player >= Players || Stage != EBodySetup::Done) return;
		FTrack& Track = Tracks[Player];
		if (Frame.Taken - Track.LastSeen > .5) return;
		Settle(Track, Track.Side.At);
		Track.HomeBack = Track.Back.At;
	}

	void FBodyTracker::Rest(int32 Player, double Seconds)
	{
		if (Player < 0 || Player >= Players || Stage != EBodySetup::Done) return;
		FTrack& Track = Tracks[Player];
		if (Track.Weight < .5 || FMath::Abs(Track.Side.Speed) > .15 || FMath::Abs(Track.Back.Speed) > .25) return;
		const double Share = 1. - FMath::Exp(-Seconds / 7.);
		Settle(Track, Track.Home + Share * (Track.Side.At - Track.Home));
		Track.HomeBack += Share * (Track.Back.At - Track.HomeBack);
	}

	const FSeenBody* FBodyTracker::Seen(int32 Player) const
	{
		if (Player < 0 || Player >= Players) return nullptr;
		const int32 Body = Tracks[Player].Body;
		return Frame.Bodies.IsValidIndex(Body) ? &Frame.Bodies[Body] : nullptr;
	}

	EBodySight FBodyTracker::Sight(double Now) const
	{
		if (Frame.Taken <= 0. || Now - Frame.Taken > 1.) return EBodySight::Waiting;
		int32 Whole = 0;
		double Closest = 0., Furthest = 1.;
		bool bCut = false, bEdge = false;
		for (int32 I = 0; I < Frame.Bodies.Num(); ++I)
		{
			const FTrunk T = Trunk(Frame.Bodies[I], I, nullptr);
			// Shoulders this wide without hips below them belong to somebody right at the screen.
			// So do hips with the shoulders above the picture.
			bCut |= (!T.bHips && T.Shoulders > .22) || (T.bHips && T.Torso <= 0.);
			if (T.Trust < .3) continue;
			++Whole;
			Closest = FMath::Max(Closest, T.Torso);
			Furthest = FMath::Min(Furthest, T.Torso);
			// Leave room in the picture for a step.
			bEdge |= .5 * Frame.Width - FMath::Abs(T.Hips.X) < .95 * T.Torso;
		}
		if (Whole < Players && Frame.Light < .11) return EBodySight::Dark;
		if (bCut || Closest > .43) return EBodySight::Close;
		if (Whole == 0) return EBodySight::Nobody;
		if (Whole < Players) return EBodySight::Missing;
		if (Players == Whole && Furthest < .10) return EBodySight::Far;
		if (Players == Whole && bEdge) return EBodySight::Edge;
		return EBodySight::Good;
	}
}
