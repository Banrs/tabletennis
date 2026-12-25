#pragma once

#include "Match/Match.h"

namespace Rally
{
	/** What was special about a finished point. The banner, the guests and the sounds all go by this. */
	enum class EHighlight : uint8 { None, LongRally, Ace, Smash };

	struct TABLETENNIS_API FHighlight
	{
		/** Hits before a point counts as a long rally. */
		static constexpr int32 Long = 10;
		EHighlight Kind = EHighlight::None;
		/** 0 for a mistake on the serve, 1 for the best points there are. */
		double Thrill = 0.;
		/** Reads the point that has just ended. */
		static FHighlight From(const FMatch& Match);
	};

	/**
	 * The mood of the guests around the court. They hush for the serve, clap for a point and jump up for a good one.
	 * They cheer good play from either end, so nobody has the crowd against them.
	 */
	struct TABLETENNIS_API FCrowd
	{
		enum class ESound : uint8 { None, Clap, Cheer, Gasp };

		/** Share of the guests who are clapping, and who are up with their arms in the air. */
		double Clapping = 0., Cheering = 0.;

		/** What they make of this. The sound's volume is in Loudness. */
		ESound Hear(const FMatch& Match, const FMatchEvent& Event);
		void Update(const FMatch& Match, double Delta);
		double Loudness = 0.;

	private:
		double ClapLeft = 0., CheerLeft = 0., ClapShare = 0., CheerShare = 0., SinceGasp = 100.;
	};
}
