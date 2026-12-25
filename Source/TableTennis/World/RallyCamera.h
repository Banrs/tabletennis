#pragma once

#include "CoreMinimal.h"

namespace Rally
{
	class FMatch;

	/**
	 * High behind one player, with the table filling the picture. It drifts slowly with that player, opens up for a
	 * lob, leans toward the winner of a point and turns to the winner of a game. Metres, in the axes of the player it follows: X is toward the net
	 * and the far end, so the second player's camera is the first one's turned around the table.
	 */
	struct TABLETENNIS_API FRallyCamera
	{
		/** Whose camera this is. */
		int32 Player = 0;
		/** Where it sits and looks when everything is in the middle. */
		FVector HomeEye = FVector(-4.75, 0., 2.55), HomeLook = FVector(.28, 0., .10);
		double HomeFieldOfView = 58.;

		/** Two players share the screen side by side. Half a screen is tall and narrow, so the view is tighter. */
		static constexpr double HalfScreen = 0.70;
		double Zoom = 1.;

		FVector Eye = HomeEye, Look = HomeLook;
		double FieldOfView = HomeFieldOfView;

		/** Goes straight to where it wants to be. */
		void Cut(const FMatch& Match, bool bWaiting = false) { bCut = true; Update(Match, 0., bWaiting); }
		/** True on a frame that jumped to a new view. */
		bool JustCut() const { return bJumped; }
		/** With nobody to play yet, the camera wanders around the table instead. */
		void Update(const FMatch& Match, double Delta, bool bWaiting = false);

	private:
		FVector EyeSpeed = FVector::ZeroVector, LookSpeed = FVector::ZeroVector;
		double ViewSpeed = 0., Clock = 0., Squeeze = 0.;
		bool bJumped = false;
		bool bCut = true, bWinnerShot = false, bPreview = false;
	};
}
