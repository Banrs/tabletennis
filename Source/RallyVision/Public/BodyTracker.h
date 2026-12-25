#pragma once

#include "BodyFrame.h"

namespace Rally
{
	/** Where one player stands, in their own axes. */
	struct FBodyReading
	{
		/** Share of a full step from the resting place, -1 to 1. Side is positive to the player's own right, Back away from the screen. */
		double Side = 0., Back = 0.;
		/** How far to trust it, 0 to 1. It never jumps. */
		double Weight = 0.;
		/** The same position in metres, before the dead zone. */
		FVector2D Metres = FVector2D::ZeroVector;
	};

	/** What is wrong with the view, in the order it should be put right. */
	enum class EBodySight : uint8 { Waiting, Dark, Nobody, Missing, Close, Far, Edge, Good };

	/** The setup before play: the middle, then a step to each side. A quiet one only needs everybody to stand still for a moment. */
	enum class EBodySetup : uint8 { Stand, Right, Left, Done };

	/** Position and speed along one axis, with how sure of both. */
	struct FBodyAxis
	{
		double At = 0., Speed = 0.;
		double Spread = 1., Mixed = 0., SpeedSpread = 1.;
		void Begin(double Value);
		void Advance(double Seconds, double Push);
		void Correct(double Value, double Noise);
	};

	/**
	 * Turns poses into where each player stands. The hips decide. Swinging arms and turning shoulders do not.
	 *
	 * Sideways, the hips are measured in torso lengths, so neither the lens nor the distance matters. Front to
	 * back comes from how large the trunk looks. It needs the angle of the lens, which macOS does not tell, so
	 * its scale is only roughly right.
	 *
	 * Plain C++ on one thread. The result depends only on the frames and the times it is read.
	 */
	class RALLYVISION_API FBodyTracker
	{
	public:
		static constexpr int32 MaxPlayers = 2;
		/** Neck to hips of an average adult, metres. Children get more court for the same step. */
		static constexpr double TorsoMetres = .49;
		/** Focal length of a usual webcam in picture heights. About 68 degrees across. */
		static constexpr double UsualLens = 1.32;

		/** Forgets everybody. With two players the one on the left, as they see it, is player 0. */
		void Begin(int32 InPlayers);
		/** Starts the setup again. Guided also asks for a step to each side of where they stand. */
		void BeginSetup(bool bGuided);
		/** Takes the newest poses. Older ones are ignored. */
		void See(const FSeenFrame& Frame);
		/** Call with a time that never goes back. */
		FBodyReading Read(int32 Player, double Now);
		/** The player is swinging, 0 to 1. The trunk bends and turns then, so its size says little about distance. */
		void SetSwing(int32 Player, double Amount);
		/** The player's present place becomes the middle. */
		void Recentre(int32 Player);
		/** Between points. The middle follows a player who has settled somewhere else. */
		void Rest(int32 Player, double Seconds);

		int32 NumPlayers() const { return Players; }
		EBodySetup Setup() const { return Stage; }
		/** Progress of the present part of the setup, 0 to 1. */
		double Progress() const;
		/** Metres to the player's right of their middle. While it is not known yet whether the picture is a mirror, a step to either side counts as right. */
		double Offset(int32 Player) const;
		/** How far from the middle a step in the setup has to end, metres. */
		double Goal(int32 Player) const;
		bool IsReady() const { return Stage == EBodySetup::Done; }
		EBodySight Sight(double Now) const;
		/** The body followed for this player in the last frame, for drawing. Null if there was none. */
		const FSeenBody* Seen(int32 Player) const;
		const FSeenFrame& Last() const { return Frame; }

		/** The picture is a mirror image. The step to the right finds out. */
		bool bMirrored = false;
		/** A comfortable step in metres, measured in the setup. It counts as a full step on the court. */
		double Step[MaxPlayers] = { .45, .45 };
		double Lens = UsualLens;

	private:
		/** The parts of a pose that matter here. */
		struct FTrunk
		{
			int32 Body = INDEX_NONE;
			FVector2D Hips = FVector2D::ZeroVector, Neck = FVector2D::ZeroVector;
			double Torso = 0., Shoulders = 0.;
			double Trust = 0.;
			bool bHips = false;
		};
		struct FTrack
		{
			FBodyAxis Side, Back;
			/** Measured while standing still: picture place, trunk and shoulders. */
			double HomeTorso = 0., HomeShoulders = 0., HomeSize = 1.;
			double Home = 0., HomeBack = 0.;
			/** Neck above hips, for a moment when the hips are hidden. */
			FVector2D Upright = FVector2D(0., .25);
			FVector Shirt = FVector::ZeroVector;
			bool bShirt = false;
			double Swing = 0.;
			double LastSeen = -100., ReadAt = -1., Weight = 0., Trust = 0.;
			int32 Body = INDEX_NONE;
			/** What the game was last told, metres. */
			FVector2D Told = FVector2D::ZeroVector;
			bool bTold = false;
			/** Where the steps of the setup ended, right then left. */
			double Reached[2] = {};
			double Held = 0.;
			/** The middle as the setup found it: where they stood still at the start. */
			double Middle = 0.;
		};
		struct FStill
		{
			double Since = -1.;
			TArray<FTrunk, TInlineAllocator<96>> Samples;
		};

		FTrunk Trunk(const FSeenBody& Body, int32 Index, const FTrack* Known) const;
		double Size(const FTrack& Track, const FTrunk& Trunk) const;
		/** Picture place to metres to the player's own right of the camera. */
		double Across(const FTrack& Track, const FTrunk& Trunk, double Size) const;
		double Away(const FTrack& Track, const FTrunk& Trunk, double Size) const;
		void Stand(const TArray<FTrunk>& Trunks);
		void Follow(const TArray<FTrunk>& Trunks);
		void CheckSteps(double Seconds);
		/** The middle may only follow a player a little way once the setup has found it. */
		void Settle(FTrack& Track, double Home) const;
		void SetHome(FTrack& Track, const TArray<FTrunk, TInlineAllocator<96>>& Samples);

		FTrack Tracks[MaxPlayers];
		FStill Still[MaxPlayers];
		FSeenFrame Frame;
		int32 Players = 1;
		EBodySetup Stage = EBodySetup::Stand;
		bool bSteps = false;
	};
}
