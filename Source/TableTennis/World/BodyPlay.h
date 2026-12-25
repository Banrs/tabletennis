#pragma once

#include "BodyCamera.h"
#include "BodyTracker.h"
#include "Match/BodySteer.h"

namespace Rally
{
	/** What the camera is doing for the players, for the setup page and the mark in play. */
	enum class EBodyState : uint8
	{
		/** The player has not turned it on, or it is not needed now. */
		Off,
		/** It cannot be used here, as in a test. */
		Unavailable,
		Asking, Denied, NoCamera, Starting, Stalled,
		/** The view has a problem. See FBodyTracker::Sight. */
		View,
		/** Everybody is in view. The setup is running. */
		Checking,
		Ready
	};

	/**
	 * The optional camera, from the player's choice to steps in a match.
	 *
	 * The camera runs only while the player has it on and either its own page is open or a match with phones
	 * is being played. Only that page may make macOS ask for permission. Game thread.
	 */
	class FBodyPlay
	{
	public:
		using FMake = TFunction<TUniquePtr<IBodyCamera>(const FBodyTracker&)>;
		/** Tests hand in their own camera, and keep their choices out of the player's settings. */
		explicit FBodyPlay(FMake InMake = {}, bool bInKeeps = true);
		~FBodyPlay();

		/** Made-up people stand in for the camera. */
		static bool IsScripted();

		/** Once a frame. Players is how many phones are playing a match, 0 when there is none. Paused as in the pause menu. */
		void Update(double Now, int32 InPlayers, bool bPaused);
		/** Steps of this player at a time that never goes back. */
		FBodyInput At(int32 Player, double Time);
		/** The phone is swinging. The trunk turns and bends with it. */
		void Swing(int32 Player, const FVector& HandVelocity);
		/** Between points. The middle follows a player who has moved. */
		void Rest(int32 Player, double Seconds);
		/** The player has set their grip and stands ready. */
		void Recentre(int32 Player);

		/** The setup page. Opening it does not turn anything on. */
		void OpenPage();
		void ClosePage();
		bool IsOn() const { return bOn; }
		void SetOn(bool bInOn);
		/** Forgets where everybody stood. The Mac may have moved. */
		void StartAgain();
		/** Players to set up. In a match it is the number who play. */
		int32 PagePlayers() const { return Checked; }
		void SetPagePlayers(int32 InPlayers);
		/** Turns to another camera. */
		void NextCamera(int32 Direction);
		FText CameraName() const;

		EBodyState State() const { return Now; }
		EBodySight Sight() const { return Seen; }
		const FBodyTracker& Tracker() const { return Track; }
		/** One line for the setup page, and what to do about it. */
		void Say(FText& Title, FText& Detail) const;
		/** Followed well enough to steer, 0 to 1. */
		double Trust(int32 Player) const { return Player >= 0 && Player < 2 ? Weights[Player] : 0.; }
		/** Where the player stands, a share of a full step to their right. */
		double Side(int32 Player) const { return Player >= 0 && Player < 2 ? Sides[Player] : 0.; }
		/** A match with phones is being played, or waits in its pause menu. */
		bool IsPlaying() const { return Playing > 0; }

	private:
		void Load();
		void Save() const;
		void Halt();
		void Begin(int32 Players, bool bGuided);

		FMake Make;
		TUniquePtr<IBodyCamera> Camera;
		FBodyTracker Track;
		/** Ids of the chosen camera and the one in use. */
		FString Wanted, Using;
		TArray<FCameraName> Names;
		EBodyState Now = EBodyState::Off;
		EBodySight Seen = EBodySight::Waiting;
		bool bKeeps = true, bOn = false, bPage = false, bMade = false, bRunning = false, bSaved = false;
		/** The camera was started from the page, so macOS may ask. */
		bool bMayAsk = false;
		/** Players the tracker was last set up for, and players in the match. */
		int32 Checked = 1, Playing = 0;
		double PausedAt = -1., LastRead = 0.;
		double Weights[2] = {}, Sides[2] = {};
		/** The best pace seen, for a line in the log. Numbers only. */
		FCameraPace Pace;
	};

#if !UE_BUILD_SHIPPING
	/** Made-up people for looking at the page and the mark without a camera. See Rally.CameraScript. */
	TUniquePtr<IBodyCamera> MakeScriptedCamera(const FBodyTracker& Tracker);
#endif
}
