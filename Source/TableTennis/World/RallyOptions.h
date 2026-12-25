#pragma once

#include "CoreMinimal.h"

/** Choices a player keeps from one day to the next. Stored with the game's user settings. */
struct FRallyOptions
{
	int32 Music = 7, Sound = 10;
	/** Indices of the options shown in the settings menu. */
	int32 Pace = 1, Rival = 1, RivalStyle = 0, ReturnCue = 1, Length = 1, Picture = 2;
	bool bFullScreen = true;

	static const TArray<float>& Paces();
	static const TArray<int32>& Lengths();
	void Load();
	void Save() const;
	/** Puts sound, picture and ball speed into effect. The length of a game counts from the next one. */
	void Apply() const;
	/** Rebuild the display only when changing the window or the user's graphics choice. */
	void ApplyPicture(bool bSplit, bool bUpdateDisplay = true) const;
	/** Budget rendering independently of the fixed-step match and the phone stream. */
	void ApplyFrameLimit(bool bPlaying) const;
	/** Percentage of the viewport rendered in 3D. Text and controls stay full size. */
	float SceneScale(FIntPoint Display, bool bSplit) const;
};
