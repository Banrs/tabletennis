#pragma once

#include "CoreMinimal.h"

namespace Rally
{
	inline constexpr uint16 PaddleMagic = 0x5450;
	inline constexpr uint8 PaddleVersion = 1;
	inline constexpr int32 PaddleHeaderSize = 12;
	inline constexpr int32 PaddleMaxDatagram = 256;
	inline constexpr int32 PaddleMaxNameLength = 24;
	inline constexpr int32 PaddleSampleSize = 48;
	inline constexpr int32 PaddleMaxSamples = 4;

	enum class EPaddleMessageType : uint8
	{
		Hello = 1,
		Motion = 2,
		Button = 3,
		Ping = 4,
		Goodbye = 5,
		Welcome = 16,
		Refused = 17,
		Pong = 18,
		Feedback = 19,
		State = 20,
		ButtonAck = 21
	};

	enum class EPaddleHand : uint8 { Right = 0, Left = 1 };
	enum class EPaddleButton : uint8 { Main = 1, Recentre = 2, Pause = 3 };

	enum class EPaddleRefusal : uint8
	{
		WrongCode = 1,
		Full = 2,
		TooManyAttempts = 3,
		WrongVersion = 4
	};

	enum class EPaddleFeedbackKind : uint8
	{
		Contact = 1,
		Bounce = 2,
		Miss = 3,
		PointWon = 4,
		PointLost = 5,
		YourServe = 6
	};

	enum class EPaddleState : uint8
	{
		Waiting = 0,
		Recentre = 1,
		Serve = 2,
		Rally = 3,
		Paused = 4,
		Result = 5
	};

	struct FPaddleHeader
	{
		uint16 Magic = PaddleMagic;
		uint8 Version = PaddleVersion;
		EPaddleMessageType Type = EPaddleMessageType::Hello;
		uint32 Session = 0;
		uint32 Sequence = 0;
	};

	struct FPaddleMotionSample
	{
		double Time = 0.;
		/** Device attitude as x, y, z, w. Length must be within 5% of 1. */
		FVector4f Attitude = FVector4f(0.f, 0.f, 0.f, 1.f);
		/** Radians per second, device axes. */
		FVector3f RotationRate = FVector3f::ZeroVector;
		/** g, device axes. */
		FVector3f UserAcceleration = FVector3f::ZeroVector;
	};

	/**
	 * One decoded or to-be-encoded datagram. Header.Type selects which payload fields are used.
	 * Name is only used by Hello (UTF-8 on the wire, at most 24 bytes).
	 */
	struct FPaddleMessage
	{
		FPaddleHeader Header;

		// Hello
		uint16 Code = 0;
		FString Name;

		// Motion
		EPaddleHand Hand = EPaddleHand::Right;
		int32 SampleCount = 0;
		FPaddleMotionSample Samples[PaddleMaxSamples];

		// Button / Feedback / ButtonAck
		uint32 EventId = 0;
		EPaddleButton Button = EPaddleButton::Main;
		EPaddleFeedbackKind Kind = EPaddleFeedbackKind::Contact;
		float Strength = 0.f;
		float Sharpness = 0.f;

		// Ping / Pong
		double PhoneTime = 0.;
		double MacTime = 0.;

		// Welcome
		uint32 NewSession = 0;

		// Welcome / State
		uint8 Slot = 0;

		// Refused
		EPaddleRefusal Reason = EPaddleRefusal::WrongCode;

		// State
		EPaddleState State = EPaddleState::Waiting;
		uint8 OwnScore = 0;
		uint8 OtherScore = 0;
	};

	/**
	 * Bounds-checked little-endian encoder. Rejects invalid field values, always writes at most 256 bytes.
	 * On failure Out is left empty.
	 */
	RALLYLINK_API bool EncodePaddle(const FPaddleMessage& Message, TArray<uint8>& Out);

	/**
	 * Bounds-checked little-endian decoder. Never reads outside Bytes.
	 * Rejects bad magic, version, type, length, counts, out-of-range fields, non-finite numbers
	 * and attitudes whose length is more than 5% away from 1.
	 */
	RALLYLINK_API bool DecodePaddle(TArrayView<const uint8> Bytes, FPaddleMessage& Out);
}
