#pragma once

#include "CoreMinimal.h"
#include "PaddleProtocol.h"

namespace Rally
{
	/** One motion sample that arrived from a phone, stamped with the Mac monotonic clock. */
	struct FPaddleMotionEvent
	{
		FPaddleMotionSample Sample;
		uint32 Session = 0;
		EPaddleHand Hand = EPaddleHand::Right;
		int32 Slot = 0;
		/** FPlatformTime::Seconds() when the datagram reached the Mac receive thread. */
		double ArrivalTime = 0.;
	};

	struct FPaddleButtonEvent
	{
		uint32 Session = 0;
		uint32 EventId = 0;
		EPaddleButton Button = EPaddleButton::Main;
		int32 Slot = 0;
		double ArrivalTime = 0.;
	};

	enum class EPaddleLinkEventType : uint8 { Connected, Disconnected };

	struct FPaddleLinkEvent
	{
		EPaddleLinkEventType Type = EPaddleLinkEventType::Connected;
		int32 Slot = 0;
		uint32 Session = 0;
		double Time = 0.;
		/** Phone name from Hello as UTF-8, null terminated. */
		char NameUtf8[PaddleMaxNameLength + 1] = {};
		RALLYLINK_API FString GetName() const;
	};

	/**
	 * Mac side of the paddle link. All socket, timer and Bonjour work happens on one receive thread.
	 * Start, Stop, SendFeedback, SetState and the Dequeue calls are for the game thread.
	 */
	class RALLYLINK_API FPaddleHost
	{
	public:
		FPaddleHost();
		~FPaddleHost();

		FPaddleHost(const FPaddleHost&) = delete;
		FPaddleHost& operator=(const FPaddleHost&) = delete;

		/** Opens the UDP socket, starts the receive thread, advertises _rallypaddle._udp and makes a new code. */
		bool Start();
		/** Safe to call twice. */
		void Stop();
		bool IsRunning() const;
		bool IsConnected(int32 Slot) const;
		uint32 GetSession(int32 Slot) const;
		/** When both players rejoin a split game, prefer their old sides regardless of order. */
		void KeepPlayerOrder(bool bSplit);

		/** Four decimal digits, including leading zeros. */
		FString GetCode() const;
		uint16 GetCodeValue() const;
		/** UDP port of the running socket, 0 if stopped. */
		int32 GetPort() const;

		/** Sends Feedback three times, 8 ms apart. False if the slot is not connected or a value is invalid. */
		bool SendFeedback(int32 Slot, EPaddleFeedbackKind Kind, float Strength, float Sharpness);
		/** Stores the state for a slot. Sent when it changes and four times a second. */
		bool SetState(int32 Slot, EPaddleState State, uint8 OwnScore, uint8 OtherScore);

		/** Game thread consumers. Motion and taps from previous occupants of a slot are discarded. */
		bool DequeueMotion(int32 Slot, FPaddleMotionEvent& Out);
		bool DequeueButton(int32 Slot, FPaddleButtonEvent& Out);
		bool DequeueLinkEvent(FPaddleLinkEvent& Out);

	private:
		struct FImpl;
		TUniquePtr<FImpl> Impl;
	};
}
