#pragma once

#include "BodyFrame.h"
#include "Templates/UniquePtr.h"

namespace Rally
{
	enum class ECameraState : uint8
	{
		Off,
		/** macOS is asking the player for permission. */
		Asking,
		/** The player, or a rule on this Mac, said no. */
		Denied,
		/** There is no camera, or the chosen one has gone. */
		Missing,
		Starting,
		Running,
		/** Running, but no picture for a while. */
		Stalled
	};

	struct FCameraName
	{
		FString Id, Name;
	};

	/** How the camera is doing, for the check by a person. Nothing about what it sees. */
	struct FCameraPace
	{
		/** Pictures used per second, seconds from picture to pose, and seconds of that spent finding poses. */
		double Rate = 0., Delay = 0., Work = 0.;
	};

	/**
	 * A camera that hands out poses. Pictures are read in memory on their own thread and dropped at once.
	 * They are never saved, logged or sent. There is no queue. A picture that arrives during the last one's work is skipped.
	 * All calls are for the game thread.
	 */
	class IBodyCamera
	{
	public:
		virtual ~IBodyCamera() = default;
		/** An empty or unknown id takes the usual camera. macOS only asks for permission with bMayAsk, after a player chose to use the camera. */
		virtual void Start(const FString& Id, bool bMayAsk) = 0;
		virtual void Stop() = 0;
		virtual ECameraState State() = 0;
		/** The newest poses, once. */
		virtual bool Take(FSeenFrame& Frame) = 0;
		/** Does not turn anything on. */
		virtual TArray<FCameraName> List() = 0;
		/** Id of the camera in use, or empty. */
		virtual FString Current() const = 0;
		virtual FCameraPace Pace() const = 0;
	};

	/** False in tests, scripts and unattended or headless runs. Nothing can turn the camera on in those. */
	RALLYVISION_API bool MayUseCamera();

	/** Null where the camera may not be used. */
	RALLYVISION_API TUniquePtr<IBodyCamera> MakeBodyCamera();

#if !UE_BUILD_SHIPPING
	/** Finds poses in a picture file, through the same code as the camera. For checks with pictures of the game itself.
	 * Work is the time it took, Processor the processor time of the whole program meanwhile. */
	RALLYVISION_API bool ReadBodies(const FString& File, FSeenFrame& Frame, double* Work = nullptr, double* Processor = nullptr);
#endif
}
