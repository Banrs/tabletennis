#include "Misc/AutomationTest.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "PaddleHost.h"
#include "PaddleProtocol.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#if WITH_DEV_AUTOMATION_TESTS

using namespace Rally;

namespace
{
	constexpr auto TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;

	bool SameSample(const FPaddleMotionSample& A, const FPaddleMotionSample& B)
	{
		return A.Time == B.Time && A.Attitude.X == B.Attitude.X && A.Attitude.Y == B.Attitude.Y && A.Attitude.Z == B.Attitude.Z && A.Attitude.W == B.Attitude.W
			&& A.RotationRate.X == B.RotationRate.X && A.RotationRate.Y == B.RotationRate.Y && A.RotationRate.Z == B.RotationRate.Z
			&& A.UserAcceleration.X == B.UserAcceleration.X && A.UserAcceleration.Y == B.UserAcceleration.Y && A.UserAcceleration.Z == B.UserAcceleration.Z;
	}

	bool SameMessage(const FPaddleMessage& A, const FPaddleMessage& B)
	{
		if (A.Header.Magic != B.Header.Magic || A.Header.Version != B.Header.Version || A.Header.Type != B.Header.Type || A.Header.Session != B.Header.Session || A.Header.Sequence != B.Header.Sequence)
		{
			return false;
		}
		switch (A.Header.Type)
		{
		case EPaddleMessageType::Hello:
			return A.Code == B.Code && A.Name == B.Name;
		case EPaddleMessageType::Motion:
			if (A.SampleCount != B.SampleCount || A.Hand != B.Hand) return false;
			for (int32 Index = 0; Index < A.SampleCount; ++Index)
			{
				if (!SameSample(A.Samples[Index], B.Samples[Index])) return false;
			}
			return true;
		case EPaddleMessageType::Button:
			return A.EventId == B.EventId && A.Button == B.Button;
		case EPaddleMessageType::Ping:
			return A.PhoneTime == B.PhoneTime;
		case EPaddleMessageType::Goodbye:
			return true;
		case EPaddleMessageType::Welcome:
			return A.NewSession == B.NewSession && A.Slot == B.Slot;
		case EPaddleMessageType::Refused:
			return A.Reason == B.Reason;
		case EPaddleMessageType::Pong:
			return A.PhoneTime == B.PhoneTime && A.MacTime == B.MacTime;
		case EPaddleMessageType::Feedback:
			return A.EventId == B.EventId && A.Kind == B.Kind && A.Strength == B.Strength && A.Sharpness == B.Sharpness;
		case EPaddleMessageType::State:
			return A.State == B.State && A.OwnScore == B.OwnScore && A.OtherScore == B.OtherScore && A.Slot == B.Slot;
		case EPaddleMessageType::ButtonAck:
			return A.EventId == B.EventId;
		default:
			return false;
		}
	}

	FPaddleMessage BaseMessage(EPaddleMessageType Type, uint32 Session = 0x11223344, uint32 Sequence = 7)
	{
		FPaddleMessage Message;
		Message.Header.Type = Type;
		Message.Header.Session = Session;
		Message.Header.Sequence = Sequence;
		return Message;
	}

	FPaddleMotionSample MakeSample(double Time, float Angle = 0.3f, float Scale = 1.f)
	{
		FPaddleMotionSample Sample;
		Sample.Time = Time;
		// Unit length quaternion with all four components exercised, scaled for tolerance tests.
		const float Unit = Scale / FMath::Sqrt(1.05f);
		Sample.Attitude = FVector4f(0.1f * Unit, -0.2f * Unit, FMath::Sin(Angle) * Unit, FMath::Cos(Angle) * Unit);
		Sample.RotationRate = FVector3f(0.25f, -1.5f, 3.0f);
		Sample.UserAcceleration = FVector3f(0.01f, -0.02f, 0.98f);
		return Sample;
	}

	TArray<FPaddleMessage> ValidMessages()
	{
		TArray<FPaddleMessage> Messages;

		FPaddleMessage Hello = BaseMessage(EPaddleMessageType::Hello, 0, 1);
		Hello.Code = 427;
		Hello.Name = TEXT("Rafa");
		Messages.Add(Hello);

		FPaddleMessage Motion = BaseMessage(EPaddleMessageType::Motion, 0x01020304, 2);
		Motion.Hand = EPaddleHand::Left;
		Motion.SampleCount = 4;
		for (int32 Index = 0; Index < 4; ++Index)
		{
			Motion.Samples[Index] = MakeSample(100.0 + Index * 0.01, 0.2f * Index);
		}
		Messages.Add(Motion);

		FPaddleMessage Button = BaseMessage(EPaddleMessageType::Button);
		Button.EventId = 0xDEADBEEF;
		Button.Button = EPaddleButton::Recentre;
		Messages.Add(Button);

		FPaddleMessage Ping = BaseMessage(EPaddleMessageType::Ping);
		Ping.PhoneTime = 12345.6789;
		Messages.Add(Ping);

		Messages.Add(BaseMessage(EPaddleMessageType::Goodbye));

		FPaddleMessage Welcome = BaseMessage(EPaddleMessageType::Welcome, 0, 3);
		Welcome.NewSession = 0xCAFEBABE;
		Welcome.Slot = 1;
		Messages.Add(Welcome);

		FPaddleMessage Refused = BaseMessage(EPaddleMessageType::Refused, 0, 4);
		Refused.Reason = EPaddleRefusal::Full;
		Messages.Add(Refused);

		FPaddleMessage Pong = BaseMessage(EPaddleMessageType::Pong);
		Pong.PhoneTime = 77.25;
		Pong.MacTime = 9876.5;
		Messages.Add(Pong);

		FPaddleMessage Feedback = BaseMessage(EPaddleMessageType::Feedback);
		Feedback.EventId = 99;
		Feedback.Kind = EPaddleFeedbackKind::PointWon;
		Feedback.Strength = 0.75f;
		Feedback.Sharpness = 0.125f;
		Messages.Add(Feedback);

		FPaddleMessage State = BaseMessage(EPaddleMessageType::State);
		State.State = EPaddleState::Rally;
		State.OwnScore = 11;
		State.OtherScore = 9;
		State.Slot = 0;
		Messages.Add(State);

		FPaddleMessage Ack = BaseMessage(EPaddleMessageType::ButtonAck);
		Ack.EventId = 123456;
		Messages.Add(Ack);

		return Messages;
	}

	TArray<uint8> EncodeOrEmpty(const FPaddleMessage& Message)
	{
		TArray<uint8> Bytes;
		EncodePaddle(Message, Bytes);
		return Bytes;
	}

	void AppendU16(TArray<uint8>& Out, uint16 Value)
	{
		Out.Add(static_cast<uint8>(Value));
		Out.Add(static_cast<uint8>(Value >> 8));
	}

	void AppendU32(TArray<uint8>& Out, uint32 Value)
	{
		Out.Add(static_cast<uint8>(Value));
		Out.Add(static_cast<uint8>(Value >> 8));
		Out.Add(static_cast<uint8>(Value >> 16));
		Out.Add(static_cast<uint8>(Value >> 24));
	}

	void AppendF32(TArray<uint8>& Out, float Value)
	{
		uint32 Bits;
		FMemory::Memcpy(&Bits, &Value, sizeof(Bits));
		AppendU32(Out, Bits);
	}

	void AppendF64(TArray<uint8>& Out, double Value)
	{
		uint64 Bits;
		FMemory::Memcpy(&Bits, &Value, sizeof(Bits));
		AppendU32(Out, static_cast<uint32>(Bits));
		AppendU32(Out, static_cast<uint32>(Bits >> 32));
	}

	void WriteU32At(TArray<uint8>& Out, int32 Offset, uint32 Value)
	{
		Out[Offset] = static_cast<uint8>(Value);
		Out[Offset + 1] = static_cast<uint8>(Value >> 8);
		Out[Offset + 2] = static_cast<uint8>(Value >> 16);
		Out[Offset + 3] = static_cast<uint8>(Value >> 24);
	}

	void WriteF32At(TArray<uint8>& Out, int32 Offset, float Value)
	{
		uint32 Bits;
		FMemory::Memcpy(&Bits, &Value, sizeof(Bits));
		WriteU32At(Out, Offset, Bits);
	}

	TArray<uint8> RawWithHeader(uint8 Type, const TArray<uint8>& Payload)
	{
		TArray<uint8> Out;
		Out.Reserve(PaddleHeaderSize + Payload.Num());
		AppendU16(Out, PaddleMagic);
		Out.Add(PaddleVersion);
		Out.Add(Type);
		AppendU32(Out, 0x01020304u);
		AppendU32(Out, 9);
		Out.Append(Payload);
		return Out;
	}

	bool DecodeBytes(const TArray<uint8>& Bytes, FPaddleMessage& Out)
	{
		return DecodePaddle(TArrayView<const uint8>(Bytes.GetData(), Bytes.Num()), Out);
	}

	struct FTestClient
	{
		int Fd = -1;
		sockaddr_in Target = {};

		explicit FTestClient(int32 HostPort)
		{
			Fd = ::socket(AF_INET, SOCK_DGRAM, 0);
			check(Fd >= 0);
			const int Flags = fcntl(Fd, F_GETFL, 0);
			fcntl(Fd, F_SETFL, Flags | O_NONBLOCK);
			sockaddr_in Local = {};
			Local.sin_family = AF_INET;
			Local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
			Local.sin_port = 0;
			bind(Fd, reinterpret_cast<const sockaddr*>(&Local), sizeof(Local));
			Target.sin_family = AF_INET;
			Target.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
			Target.sin_port = htons(static_cast<uint16>(HostPort));
		}

		~FTestClient()
		{
			if (Fd >= 0)
			{
				::close(Fd);
			}
		}

		bool SendRaw(const uint8* Data, int32 Len) const
		{
			const ssize_t Sent = sendto(Fd, Data, Len, 0, reinterpret_cast<const sockaddr*>(&Target), sizeof(Target));
			return Sent == Len;
		}

		bool SendBytes(const TArray<uint8>& Bytes) const
		{
			return SendRaw(Bytes.GetData(), Bytes.Num());
		}

		bool SendMessage(const FPaddleMessage& Message) const
		{
			TArray<uint8> Bytes;
			if (!EncodePaddle(Message, Bytes))
			{
				return false;
			}
			return SendBytes(Bytes);
		}

		bool ReceiveBytes(TArray<uint8>& Out, double TimeoutSeconds) const
		{
			const double End = FPlatformTime::Seconds() + TimeoutSeconds;
			for (;;)
			{
				pollfd Poll = { Fd, POLLIN, 0 };
				const int Ready = poll(&Poll, 1, 0);
				if (Ready > 0 && (Poll.revents & POLLIN) != 0)
				{
					uint8 Buffer[512];
					const ssize_t Received = recv(Fd, Buffer, sizeof(Buffer), 0);
					if (Received > 0)
					{
						Out.Reset();
						Out.Append(Buffer, static_cast<int32>(Received));
						return true;
					}
				}
				if (FPlatformTime::Seconds() >= End)
				{
					return false;
				}
				FPlatformProcess::Sleep(0.0005f);
			}
		}

		bool ReceiveType(EPaddleMessageType Type, FPaddleMessage& Out, TArray<uint8>* RawBytes, double TimeoutSeconds) const
		{
			const double End = FPlatformTime::Seconds() + TimeoutSeconds;
			while (FPlatformTime::Seconds() < End)
			{
				TArray<uint8> Bytes;
				const double Remaining = FMath::Max(0.001, End - FPlatformTime::Seconds());
				if (!ReceiveBytes(Bytes, FMath::Min(Remaining, 0.05)))
				{
					continue;
				}
				FPaddleMessage Decoded;
				if (Bytes.Num() <= PaddleMaxDatagram && DecodeBytes(Bytes, Decoded) && Decoded.Header.Type == Type)
				{
					Out = MoveTemp(Decoded);
					if (RawBytes != nullptr)
					{
						*RawBytes = MoveTemp(Bytes);
					}
					return true;
				}
			}
			return false;
		}
	};

	/** Polls until Try succeeds or the time is up. */
	template <typename F>
	bool WaitFor(double TimeoutSeconds, F Try)
	{
		const double End = FPlatformTime::Seconds() + TimeoutSeconds;
		while (!Try())
		{
			if (FPlatformTime::Seconds() >= End) return false;
			FPlatformProcess::Sleep(0.001f);
		}
		return true;
	}

	bool WaitMotion(FPaddleHost& Host, int32 Slot, FPaddleMotionEvent& Out, double TimeoutSeconds)
	{
		return WaitFor(TimeoutSeconds, [&]() { return Host.DequeueMotion(Slot, Out); });
	}

	bool WaitButton(FPaddleHost& Host, int32 Slot, FPaddleButtonEvent& Out, double TimeoutSeconds)
	{
		return WaitFor(TimeoutSeconds, [&]() { return Host.DequeueButton(Slot, Out); });
	}

	bool WaitLinkEvent(FPaddleHost& Host, EPaddleLinkEventType Type, FPaddleLinkEvent& Out, double TimeoutSeconds)
	{
		return WaitFor(TimeoutSeconds, [&]()
		{
			while (Host.DequeueLinkEvent(Out))
			{
				if (Out.Type == Type) return true;
			}
			return false;
		});
	}

	FPaddleMessage HelloFor(uint16 Code, uint32 Sequence, const TCHAR* Name = TEXT("Tester"))
	{
		FPaddleMessage Hello = BaseMessage(EPaddleMessageType::Hello, 0, Sequence);
		Hello.Code = Code;
		Hello.Name = Name;
		return Hello;
	}

	void FillMotion(FPaddleMessage& Motion, const double* Times, int32 Count)
	{
		Motion.Header.Type = EPaddleMessageType::Motion;
		Motion.Hand = EPaddleHand::Right;
		Motion.SampleCount = Count;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Motion.Samples[Index] = MakeSample(Times[Index], 0.1f * Index);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyLinkRoundTripTest, "Rally.Link.Protocol.RoundTrip", TestFlags)
bool FRallyLinkRoundTripTest::RunTest(const FString&)
{
	const TArray<FPaddleMessage> Messages = ValidMessages();
	const int32 ExpectedLengths[] = { 19, 208, 17, 20, 12, 17, 13, 28, 28, 16, 16 };
	TestTrue(TEXT("Eleven message types"), Messages.Num() == UE_ARRAY_COUNT(ExpectedLengths));

	for (int32 Index = 0; Index < Messages.Num(); ++Index)
	{
		const FPaddleMessage& Message = Messages[Index];
		TArray<uint8> Bytes;
		const bool bEncoded = EncodePaddle(Message, Bytes);
		TestTrue(FString::Printf(TEXT("Type %d encodes"), static_cast<int32>(Message.Header.Type)), bEncoded);
		TestTrue(FString::Printf(TEXT("Type %d length is %d"), static_cast<int32>(Message.Header.Type), ExpectedLengths[Index]), Bytes.Num() == ExpectedLengths[Index]);
		FPaddleMessage Decoded;
		const bool bDecoded = DecodeBytes(Bytes, Decoded);
		TestTrue(FString::Printf(TEXT("Type %d decodes"), static_cast<int32>(Message.Header.Type)), bDecoded);
		TestTrue(FString::Printf(TEXT("Type %d round trips"), static_cast<int32>(Message.Header.Type)), SameMessage(Message, Decoded));
	}

	FPaddleMessage Hello = BaseMessage(EPaddleMessageType::Hello, 0, 1);
	Hello.Code = 0x1234;
	Hello.Name = TEXT("AB");
	const TArray<uint8> HelloBytes = EncodeOrEmpty(Hello);
	TestTrue(TEXT("Hello header is little endian"), HelloBytes.Num() == 17 && HelloBytes[0] == 0x50 && HelloBytes[1] == 0x54 && HelloBytes[2] == 1 && HelloBytes[3] == 1
		&& HelloBytes[4] == 0 && HelloBytes[8] == 1 && HelloBytes[12] == 0x34 && HelloBytes[13] == 0x12 && HelloBytes[14] == 2 && HelloBytes[15] == 'A' && HelloBytes[16] == 'B');

	FPaddleMessage State = BaseMessage(EPaddleMessageType::State, 0x01020304, 0x05060708);
	State.State = EPaddleState::Result;
	State.OwnScore = 11;
	State.OtherScore = 9;
	State.Slot = 1;
	const TArray<uint8> StateBytes = EncodeOrEmpty(State);
	TestTrue(TEXT("State bytes match the table"), StateBytes.Num() == 16 && StateBytes[4] == 4 && StateBytes[5] == 3 && StateBytes[6] == 2 && StateBytes[7] == 1
		&& StateBytes[8] == 8 && StateBytes[9] == 7 && StateBytes[10] == 6 && StateBytes[11] == 5 && StateBytes[12] == 5 && StateBytes[13] == 11 && StateBytes[14] == 9 && StateBytes[15] == 1);

	FPaddleMessage Unicode = BaseMessage(EPaddleMessageType::Hello, 0, 2);
	Unicode.Code = 9999;
	Unicode.Name = TEXT("\u00e9\u4e2d");
	FPaddleMessage UnicodeDecoded;
	TArray<uint8> UnicodeBytes;
	TestTrue(TEXT("UTF-8 name encodes"), EncodePaddle(Unicode, UnicodeBytes) && UnicodeBytes.Num() == 15 + 5);
	TestTrue(TEXT("UTF-8 name decodes"), DecodeBytes(UnicodeBytes, UnicodeDecoded) && UnicodeDecoded.Name == Unicode.Name);

	TArray<uint8> Unused;
	Hello.Code = 10000;
	TestFalse(TEXT("Encoder rejects code over 9999"), EncodePaddle(Hello, Unused));
	Hello.Code = 10;
	Hello.Name = FString::ChrN(25, static_cast<TCHAR>('a'));
	TestFalse(TEXT("Encoder rejects a 25 byte name"), EncodePaddle(Hello, Unused));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyLinkRobustnessTest, "Rally.Link.Protocol.Robustness", TestFlags)
bool FRallyLinkRobustnessTest::RunTest(const FString&)
{
	const TArray<FPaddleMessage> Messages = ValidMessages();
	TArray<TArray<uint8>> Datagrams;
	for (const FPaddleMessage& Message : Messages)
	{
		TArray<uint8> Bytes;
		TestTrue(TEXT("Valid message encodes"), EncodePaddle(Message, Bytes));
		Datagrams.Add(Bytes);
	}

	// Every truncation and every extension up to 256 bytes is rejected.
	for (const TArray<uint8>& Datagram : Datagrams)
	{
		for (int32 Len = 0; Len < Datagram.Num(); ++Len)
		{
			TArray<uint8> Copy = Datagram;
			Copy.SetNum(Len);
			FPaddleMessage Decoded;
			TestFalse(FString::Printf(TEXT("Truncated to %d rejected"), Len), DecodeBytes(Copy, Decoded));
		}
		for (int32 Len = Datagram.Num() + 1; Len <= PaddleMaxDatagram; ++Len)
		{
			TArray<uint8> Copy = Datagram;
			Copy.SetNumZeroed(Len);
			FPaddleMessage Decoded;
			TestFalse(FString::Printf(TEXT("Extended to %d rejected"), Len), DecodeBytes(Copy, Decoded));
		}
		FPaddleMessage Oversize;
		TArray<uint8> TooBig = Datagram;
		TooBig.SetNumZeroed(PaddleMaxDatagram + 1);
		TestFalse(TEXT("257 bytes rejected"), DecodeBytes(TooBig, Oversize));
	}

	// Corrupt every byte of every valid datagram. Anything still accepted must re-encode cleanly.
	const uint8 Masks[] = { 0x01, 0x80, 0xFF };
	for (const TArray<uint8>& Datagram : Datagrams)
	{
		for (int32 Position = 0; Position < Datagram.Num(); ++Position)
		{
			for (const uint8 Mask : Masks)
			{
				TArray<uint8> Copy = Datagram;
				Copy[Position] ^= Mask;
				FPaddleMessage Decoded;
				if (DecodeBytes(Copy, Decoded))
				{
					TArray<uint8> Reencoded;
					TestTrue(TEXT("Accepted corrupted datagram re-encodes"), EncodePaddle(Decoded, Reencoded));
					FPaddleMessage Again;
					TestTrue(TEXT("Accepted corrupted datagram decodes again"), DecodeBytes(Reencoded, Again));
					TestTrue(TEXT("Re-encode preserves accepted message"), SameMessage(Decoded, Again));
				}
			}
		}
	}

	// Random bytes of every length, with a plausible header where possible.
	FRandomStream Random(0x5450);
	const uint8 Types[] = { 1, 2, 3, 4, 5, 16, 17, 18, 19, 20, 21 };
	for (int32 Len = 0; Len <= PaddleMaxDatagram; ++Len)
	{
		TArray<uint8> Bytes;
		Bytes.SetNumUninitialized(Len);
		for (int32 Index = 0; Index < Len; ++Index)
		{
			Bytes[Index] = static_cast<uint8>(Random.RandRange(0, 255));
		}
		if (Len >= PaddleHeaderSize)
		{
			Bytes[0] = 0x50;
			Bytes[1] = 0x54;
			Bytes[2] = PaddleVersion;
			Bytes[3] = Types[Len % UE_ARRAY_COUNT(Types)];
		}
		FPaddleMessage Decoded;
		if (DecodeBytes(Bytes, Decoded))
		{
			TArray<uint8> Reencoded;
			TestTrue(TEXT("Random accepted datagram re-encodes"), EncodePaddle(Decoded, Reencoded));
		}
	}

	const TArray<uint8> PingBytes = EncodeOrEmpty(Messages[3]);
	{
		FPaddleMessage Decoded;
		TArray<uint8> Bad = PingBytes;
		Bad[0] ^= 0x01;
		TestFalse(TEXT("Bad magic low byte"), DecodeBytes(Bad, Decoded));
		Bad = PingBytes;
		Bad[1] ^= 0x01;
		TestFalse(TEXT("Bad magic high byte"), DecodeBytes(Bad, Decoded));
		Bad = PingBytes;
		Bad[2] = 2;
		TestFalse(TEXT("Bad version"), DecodeBytes(Bad, Decoded));
		for (const uint8 BadType : { 0, 6, 15, 22, 255 })
		{
			Bad = PingBytes;
			Bad[3] = BadType;
			TestFalse(TEXT("Unknown type"), DecodeBytes(Bad, Decoded));
		}

		// Non-finite numbers in every message that carries one.
		Bad = PingBytes;
		WriteU32At(Bad, 12, 0x00000000);
		WriteU32At(Bad, 16, 0x7FF80000);
		TestFalse(TEXT("Ping NaN rejected"), DecodeBytes(Bad, Decoded));

		const TArray<uint8> PongBytes = EncodeOrEmpty(Messages[7]);
		Bad = PongBytes;
		WriteU32At(Bad, 20, 0x00000000);
		WriteU32At(Bad, 24, 0x7FF00000);
		TestFalse(TEXT("Pong infinity rejected"), DecodeBytes(Bad, Decoded));

		const TArray<uint8> MotionBytes = EncodeOrEmpty(Messages[1]);
		Bad = MotionBytes;
		WriteU32At(Bad, 16, 0x00000000);
		WriteU32At(Bad, 20, 0x7FF80000);
		TestFalse(TEXT("Motion time NaN rejected"), DecodeBytes(Bad, Decoded));
		Bad = MotionBytes;
		WriteU32At(Bad, 24, 0x7FC00000);
		TestFalse(TEXT("Attitude NaN rejected"), DecodeBytes(Bad, Decoded));
		Bad = MotionBytes;
		WriteU32At(Bad, 40, 0x7F800000);
		TestFalse(TEXT("Rotation infinite rejected"), DecodeBytes(Bad, Decoded));
		Bad = MotionBytes;
		WriteU32At(Bad, 52, 0xFF800000);
		TestFalse(TEXT("Acceleration infinite rejected"), DecodeBytes(Bad, Decoded));

		const TArray<uint8> FeedbackBytes = EncodeOrEmpty(Messages[8]);
		Bad = FeedbackBytes;
		WriteU32At(Bad, 20, 0x7FC00000);
		TestFalse(TEXT("Feedback NaN strength rejected"), DecodeBytes(Bad, Decoded));
		Bad = FeedbackBytes;
		WriteU32At(Bad, 24, 0x7F800000);
		TestFalse(TEXT("Feedback infinite sharpness rejected"), DecodeBytes(Bad, Decoded));
		Bad = FeedbackBytes;
		WriteF32At(Bad, 20, 1.5f);
		TestFalse(TEXT("Feedback strength above 1 rejected"), DecodeBytes(Bad, Decoded));
		Bad = FeedbackBytes;
		WriteF32At(Bad, 24, -0.01f);
		TestFalse(TEXT("Feedback sharpness below 0 rejected"), DecodeBytes(Bad, Decoded));
	}

	// Attitude length tolerance is 5%.
	for (const float Scale : { 0.90f, 0.949f, 1.051f, 1.10f, 0.f })
	{
		FPaddleMessage Motion = Messages[1];
		Motion.SampleCount = 1;
		Motion.Samples[0].Attitude = FVector4f(0.f, 0.f, 0.f, 1.f) * Scale;
		TArray<uint8> Bytes;
		TestFalse(FString::Printf(TEXT("Encoder rejects attitude scale %.3f"), Scale), EncodePaddle(Motion, Bytes));
		// Build a raw datagram by hand so the decoder itself is tested.
		TArray<uint8> Payload;
		Payload.Add(1);
		Payload.Add(0);
		AppendU16(Payload, 0);
		AppendF64(Payload, 1.0);
		AppendF32(Payload, 0.f);
		AppendF32(Payload, 0.f);
		AppendF32(Payload, 0.f);
		AppendF32(Payload, Scale);
		for (int32 Index = 0; Index < 6; ++Index) AppendF32(Payload, 0.f);
		TArray<uint8> Crafted = RawWithHeader(2, Payload);
		FPaddleMessage Decoded;
		TestFalse(FString::Printf(TEXT("Decoder rejects attitude scale %.3f"), Scale), DecodeBytes(Crafted, Decoded));
	}
	for (const float Scale : { 0.951f, 1.049f })
	{
		FPaddleMessage Motion = Messages[1];
		Motion.SampleCount = 1;
		Motion.Samples[0].Attitude = FVector4f(0.f, 0.f, 0.f, 1.f) * Scale;
		TArray<uint8> Bytes;
		TestTrue(FString::Printf(TEXT("Encoder accepts attitude scale %.3f"), Scale), EncodePaddle(Motion, Bytes));
		FPaddleMessage Decoded;
		TestTrue(TEXT("Decoder accepts attitude within 5%"), DecodeBytes(Bytes, Decoded));
	}

	// Counts, enums and lengths.
	{
		FPaddleMessage Decoded;
		TArray<uint8> Payload;
		// Motion count 0 and 5.
		Payload.Add(0); Payload.Add(0); AppendU16(Payload, 0);
		TestFalse(TEXT("Motion count 0 rejected"), DecodeBytes(RawWithHeader(2, Payload), Decoded));
		Payload[0] = 5;
		for (int32 Index = 0; Index < 5 * PaddleSampleSize; ++Index) Payload.Add(0);
		TestFalse(TEXT("Motion count 5 rejected"), DecodeBytes(RawWithHeader(2, Payload), Decoded));

		// Button 0 and 4.
		Payload.Reset(); AppendU32(Payload, 1); Payload.Add(0);
		TestFalse(TEXT("Button 0 rejected"), DecodeBytes(RawWithHeader(3, Payload), Decoded));
		Payload[4] = 4;
		TestFalse(TEXT("Button 4 rejected"), DecodeBytes(RawWithHeader(3, Payload), Decoded));

		// Refused 0 and 5.
		Payload.Reset(); Payload.Add(0);
		TestFalse(TEXT("Refused 0 rejected"), DecodeBytes(RawWithHeader(17, Payload), Decoded));
		Payload[0] = 5;
		TestFalse(TEXT("Refused 5 rejected"), DecodeBytes(RawWithHeader(17, Payload), Decoded));

		// Welcome slot 2.
		Payload.Reset(); AppendU32(Payload, 5); Payload.Add(2);
		TestFalse(TEXT("Welcome slot 2 rejected"), DecodeBytes(RawWithHeader(16, Payload), Decoded));

		// Feedback kind 0 and 7.
		Payload.Reset(); AppendU32(Payload, 1); Payload.Add(0); Payload.Add(0); Payload.Add(0); Payload.Add(0); AppendF32(Payload, 0.5f); AppendF32(Payload, 0.5f);
		TestFalse(TEXT("Feedback kind 0 rejected"), DecodeBytes(RawWithHeader(19, Payload), Decoded));
		Payload[4] = 7;
		TestFalse(TEXT("Feedback kind 7 rejected"), DecodeBytes(RawWithHeader(19, Payload), Decoded));

		// State 6 and slot 2.
		Payload.Reset(); Payload.Add(6); Payload.Add(0); Payload.Add(0); Payload.Add(0);
		TestFalse(TEXT("State 6 rejected"), DecodeBytes(RawWithHeader(20, Payload), Decoded));
		Payload[0] = 0; Payload[3] = 2;
		TestFalse(TEXT("State slot 2 rejected"), DecodeBytes(RawWithHeader(20, Payload), Decoded));

		// Hello code 10000, nameLength 25, bad UTF-8 and NUL.
		Payload.Reset(); AppendU16(Payload, 10000); Payload.Add(0);
		TestFalse(TEXT("Hello code 10000 rejected"), DecodeBytes(RawWithHeader(1, Payload), Decoded));
		Payload.Reset(); AppendU16(Payload, 1); Payload.Add(25);
		for (int32 Index = 0; Index < 25; ++Index) Payload.Add('a');
		TestFalse(TEXT("Hello 25 byte name rejected"), DecodeBytes(RawWithHeader(1, Payload), Decoded));
		for (const TArray<uint8>& BadName : { TArray<uint8>{ 0xFF }, TArray<uint8>{ 0xC0, 0xAF }, TArray<uint8>{ 0x00 }, TArray<uint8>{ 0xE0, 0x80, 0x80 }, TArray<uint8>{ 0xED, 0xA0, 0x80 } })
		{
			Payload.Reset(); AppendU16(Payload, 1); Payload.Add(static_cast<uint8>(BadName.Num()));
			Payload.Append(BadName);
			TestFalse(TEXT("Invalid UTF-8 name rejected"), DecodeBytes(RawWithHeader(1, Payload), Decoded));
		}

		// Wrong reserved bytes are ignored, but a missing or extra byte is not.
		Payload.Reset(); AppendU32(Payload, 1); Payload.Add(1); Payload.Add(0); Payload.Add(0); Payload.Add(0); AppendF32(Payload, 0.25f); AppendF32(Payload, 0.5f);
		TestTrue(TEXT("Feedback reserved bytes are ignored"), DecodeBytes(RawWithHeader(19, Payload), Decoded));
		Payload.Add(0);
		TestFalse(TEXT("Feedback extra byte rejected"), DecodeBytes(RawWithHeader(19, Payload), Decoded));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyLinkWrongCodeTest, "Rally.Link.Host.WrongCodeLimit", TestFlags)
bool FRallyLinkWrongCodeTest::RunTest(const FString&)
{
	FPaddleHost Host;
	if (!TestTrue(TEXT("Host starts"), Host.Start()))
	{
		return false;
	}

	const uint16 Correct = Host.GetCodeValue();
	const auto Wrong = [Correct](uint32 Guess) { return static_cast<uint16>((Correct + Guess) % 10000); };
	FTestClient Client(Host.GetPort());
	for (uint32 Attempt = 1; Attempt <= 5; ++Attempt)
	{
		TestTrue(TEXT("Wrong Hello sent"), Client.SendMessage(HelloFor(Wrong(Attempt), Attempt, TEXT("Neighbour"))));
		FPaddleMessage Reply;
		TArray<uint8> Raw;
		TestTrue(TEXT("Wrong code gets Refused"), Client.ReceiveType(EPaddleMessageType::Refused, Reply, &Raw, 1.0));
		TestTrue(TEXT("Refused is 13 bytes"), Raw.Num() == 13);
		TestTrue(TEXT("Refused reason is wrong code"), Reply.Reason == EPaddleRefusal::WrongCode && Reply.Header.Session == 0);
	}
	TestTrue(TEXT("Sixth attempt sent"), Client.SendMessage(HelloFor(Wrong(6), 6)));
	FPaddleMessage Reply;
	TestTrue(TEXT("Sixth attempt gets Refused"), Client.ReceiveType(EPaddleMessageType::Refused, Reply, nullptr, 1.0));
	TestTrue(TEXT("Sixth attempt is too many"), Reply.Reason == EPaddleRefusal::TooManyAttempts);
	// The block is per address, not per port, and even the right code waits for the minute window.
	TestTrue(TEXT("Correct code during block sent"), Client.SendMessage(HelloFor(Correct, 7)));
	TestTrue(TEXT("Correct code during block gets Refused"), Client.ReceiveType(EPaddleMessageType::Refused, Reply, nullptr, 1.0));
	TestTrue(TEXT("Block applies to correct code"), Reply.Reason == EPaddleRefusal::TooManyAttempts);
	FTestClient OtherPort(Host.GetPort());
	TestTrue(TEXT("Second port sent"), OtherPort.SendMessage(HelloFor(Wrong(1), 1)));
	TestTrue(TEXT("Second port gets Refused"), OtherPort.ReceiveType(EPaddleMessageType::Refused, Reply, nullptr, 1.0));
	TestTrue(TEXT("Limit is per address"), Reply.Reason == EPaddleRefusal::TooManyAttempts);
	TestFalse(TEXT("No slot connected"), Host.IsConnected(0) || Host.IsConnected(1));
	FPaddleLinkEvent Event;
	TestFalse(TEXT("No link event for refused phones"), Host.DequeueLinkEvent(Event));
	return true;
}

// The phone sends the same Hello every 250 ms until an answer gets through.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyLinkRepeatedCodeTest, "Rally.Link.Host.RepeatedWrongCode", TestFlags)
bool FRallyLinkRepeatedCodeTest::RunTest(const FString&)
{
	FPaddleHost Host;
	if (!TestTrue(TEXT("Host starts"), Host.Start()))
	{
		return false;
	}

	const uint16 Correct = Host.GetCodeValue();
	const uint16 Wrong = static_cast<uint16>((Correct + 1) % 10000);
	FTestClient Client(Host.GetPort());
	FPaddleMessage Reply;
	for (uint32 Copy = 1; Copy <= 12; ++Copy)
	{
		TestTrue(TEXT("Repeated Hello sent"), Client.SendMessage(HelloFor(Wrong, Copy)));
		TestTrue(TEXT("Every copy gets Refused"), Client.ReceiveType(EPaddleMessageType::Refused, Reply, nullptr, 1.0));
		TestTrue(TEXT("One mistyped code is one attempt"), Reply.Reason == EPaddleRefusal::WrongCode);
	}
	TestTrue(TEXT("Corrected code sent"), Client.SendMessage(HelloFor(Correct, 13)));
	TestTrue(TEXT("Corrected code is welcomed"), Client.ReceiveType(EPaddleMessageType::Welcome, Reply, nullptr, 1.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyLinkLoopbackTest, "Rally.Link.Host.LoopbackHelloWelcomeMotionFeedback", TestFlags)
bool FRallyLinkLoopbackTest::RunTest(const FString&)
{
	FPaddleHost Host;
	if (!TestTrue(TEXT("Host starts"), Host.Start()))
	{
		return false;
	}

	TestTrue(TEXT("Code is four digits"), Host.GetCode().Len() == 4 && Host.GetCode().IsNumeric());
	TestTrue(TEXT("Code value matches string"), FCString::Atoi(*Host.GetCode()) == Host.GetCodeValue());
	TestTrue(TEXT("Ephemeral port is bound"), Host.GetPort() > 0);

	FTestClient Client(Host.GetPort());
	FPaddleMessage Hello = HelloFor(Host.GetCodeValue(), 1, TEXT("Tester"));
	TestTrue(TEXT("Hello sent"), Client.SendMessage(Hello));
	FPaddleMessage Welcome;
	TArray<uint8> WelcomeRaw;
	if (!TestTrue(TEXT("Welcome arrives"), Client.ReceiveType(EPaddleMessageType::Welcome, Welcome, &WelcomeRaw, 1.0)))
	{
		return false;
	}
	TestTrue(TEXT("Welcome is 17 bytes"), WelcomeRaw.Num() == 17);
	TestTrue(TEXT("Welcome has session, slot 0 and header session 0"), Welcome.NewSession != 0 && Welcome.Slot == 0 && Welcome.Header.Session == 0 && Welcome.Header.Sequence == 1);
	const uint32 Session = Welcome.NewSession;

	FPaddleLinkEvent LinkEvent;
	if (!TestTrue(TEXT("Connected event arrives"), WaitLinkEvent(Host, EPaddleLinkEventType::Connected, LinkEvent, 1.0)))
	{
		return false;
	}
	TestTrue(TEXT("Connected event fields"), LinkEvent.Slot == 0 && LinkEvent.Session == Session && LinkEvent.GetName() == TEXT("Tester") && LinkEvent.Time > 0.);
	TestTrue(TEXT("Host reports slot connected"), Host.IsConnected(0) && Host.GetSession(0) == Session && !Host.IsConnected(1));

	// Motion goes through the lock-free queue with arrival times.
	FPaddleMessage Motion = BaseMessage(EPaddleMessageType::Motion, Session, 2);
	const double FirstTimes[] = { 10.0, 10.01, 10.02, 10.03 };
	FillMotion(Motion, FirstTimes, 4);
	TestTrue(TEXT("Motion sent"), Client.SendMessage(Motion));
	for (int32 Index = 0; Index < 4; ++Index)
	{
		FPaddleMotionEvent Event;
		if (!TestTrue(FString::Printf(TEXT("Motion sample %d arrives"), Index), WaitMotion(Host, 0, Event, 1.0)))
		{
			return false;
		}
		TestTrue(TEXT("Motion sample fields"), Event.Slot == 0 && Event.Hand == EPaddleHand::Right && Event.Sample.Time == FirstTimes[Index] && Event.ArrivalTime > 0.);
	}
	FPaddleMotionEvent DummyMotion;
	TestFalse(TEXT("No extra motion sample"), Host.DequeueMotion(0, DummyMotion));

	// Duplicate packet, then a reordered older packet, then a packet repeating three samples plus one new one.
	Motion.Header.Sequence = 3;
	TestTrue(TEXT("Duplicate motion sent"), Client.SendMessage(Motion));
	FPaddleMessage Older = BaseMessage(EPaddleMessageType::Motion, Session, 4);
	const double OlderTimes[] = { 9.97, 9.98, 9.99, 10.0 };
	FillMotion(Older, OlderTimes, 4);
	TestTrue(TEXT("Older motion sent"), Client.SendMessage(Older));
	FPaddleMessage Next = BaseMessage(EPaddleMessageType::Motion, Session, 5);
	const double NextTimes[] = { 10.01, 10.02, 10.03, 10.04 };
	FillMotion(Next, NextTimes, 4);
	TestTrue(TEXT("Overlapping motion sent"), Client.SendMessage(Next));
	FPaddleMotionEvent NewEvent;
	if (!TestTrue(TEXT("Only the new sample arrives"), WaitMotion(Host, 0, NewEvent, 1.0)))
	{
		return false;
	}
	TestTrue(TEXT("New sample is 10.04"), NewEvent.Sample.Time == 10.04);
	FPlatformProcess::Sleep(0.05f);
	TestFalse(TEXT("Duplicates and old samples are gone"), Host.DequeueMotion(0, DummyMotion));

	// Feedback is sent three times, 8 ms apart, same eventId and bytes.
	TestFalse(TEXT("Invalid feedback values fail"), Host.SendFeedback(0, EPaddleFeedbackKind::Contact, 1.5f, 0.5f));
	const double Queued = FPlatformTime::Seconds();
	TestTrue(TEXT("SendFeedback accepted"), Host.SendFeedback(0, EPaddleFeedbackKind::Bounce, 0.6f, 0.3f));
	FPaddleMessage Feedbacks[3];
	TArray<uint8> FeedbackRaw[3];
	double FeedbackTimes[3] = {};
	for (int32 Index = 0; Index < 3; ++Index)
	{
		if (!TestTrue(FString::Printf(TEXT("Feedback copy %d arrives"), Index), Client.ReceiveType(EPaddleMessageType::Feedback, Feedbacks[Index], &FeedbackRaw[Index], 1.0)))
		{
			return false;
		}
		FeedbackTimes[Index] = FPlatformTime::Seconds();
	}
	AddInfo(FString::Printf(TEXT("Local UDP, enqueue to first feedback %.2f ms"), 1000. * (FeedbackTimes[0] - Queued)));
	TestTrue(TEXT("Feedback fields match"), Feedbacks[0].EventId != 0 && Feedbacks[0].Header.Session == Session && Feedbacks[0].Kind == EPaddleFeedbackKind::Bounce
		&& FMath::IsNearlyEqual(Feedbacks[0].Strength, 0.6f, 1e-6f) && FMath::IsNearlyEqual(Feedbacks[0].Sharpness, 0.3f, 1e-6f));
	TestTrue(TEXT("Feedback copies share eventId and bytes"), Feedbacks[1].EventId == Feedbacks[0].EventId && Feedbacks[2].EventId == Feedbacks[0].EventId
		&& FeedbackRaw[0] == FeedbackRaw[1] && FeedbackRaw[1] == FeedbackRaw[2]);
	TestTrue(TEXT("Feedback copies are 8 ms apart"), FeedbackTimes[1] - FeedbackTimes[0] > 0.004 && FeedbackTimes[2] - FeedbackTimes[1] > 0.004 && FeedbackTimes[2] - FeedbackTimes[0] > 0.010);

	// Button is acknowledged, delivered once and repeated eventIds are not delivered twice.
	FPaddleMessage Button = BaseMessage(EPaddleMessageType::Button, Session, 6);
	Button.EventId = 4242;
	Button.Button = EPaddleButton::Pause;
	TestTrue(TEXT("Button sent"), Client.SendMessage(Button));
	FPaddleMessage Ack;
	TestTrue(TEXT("ButtonAck arrives"), Client.ReceiveType(EPaddleMessageType::ButtonAck, Ack, nullptr, 1.0));
	TestTrue(TEXT("ButtonAck echoes eventId and session"), Ack.EventId == 4242 && Ack.Header.Session == Session);
	FPaddleButtonEvent ButtonEvent;
	if (TestTrue(TEXT("Button event arrives"), WaitButton(Host, 0, ButtonEvent, 1.0)))
	{
		TestTrue(TEXT("Button event fields"), ButtonEvent.EventId == 4242 && ButtonEvent.Button == EPaddleButton::Pause && ButtonEvent.Slot == 0);
	}
	Button.Header.Sequence = 7;
	TestTrue(TEXT("Repeated button sent"), Client.SendMessage(Button));
	FPaddleMessage AckAgain;
	TestTrue(TEXT("Repeated button is acknowledged again"), Client.ReceiveType(EPaddleMessageType::ButtonAck, AckAgain, nullptr, 1.0) && AckAgain.EventId == 4242);
	FPlatformProcess::Sleep(0.05f);
	TestFalse(TEXT("Repeated button event is de-duplicated"), Host.DequeueButton(0, ButtonEvent));

	// Ping is echoed with the Mac time.
	FPaddleMessage Ping = BaseMessage(EPaddleMessageType::Ping, Session, 8);
	Ping.PhoneTime = 1234.25;
	TestTrue(TEXT("Ping sent"), Client.SendMessage(Ping));
	FPaddleMessage Pong;
	TestTrue(TEXT("Pong arrives"), Client.ReceiveType(EPaddleMessageType::Pong, Pong, nullptr, 1.0));
	TestTrue(TEXT("Pong echoes phoneTime and carries macTime"), Pong.Header.Session == Session && Pong.PhoneTime == 1234.25 && Pong.MacTime > 0. && FMath::IsFinite(Pong.MacTime));

	// State is sent on change and then four times a second.
	TestTrue(TEXT("SetState accepted"), Host.SetState(0, EPaddleState::Rally, 3, 2));
	FPaddleMessage State;
	if (!TestTrue(TEXT("State arrives on change"), Client.ReceiveType(EPaddleMessageType::State, State, nullptr, 0.5)))
	{
		return false;
	}
	TestTrue(TEXT("State fields"), State.Header.Session == Session && State.State == EPaddleState::Rally && State.OwnScore == 3 && State.OtherScore == 2 && State.Slot == 0);
	FPaddleMessage Periodic;
	TestTrue(TEXT("Periodic state arrives"), Client.ReceiveType(EPaddleMessageType::State, Periodic, nullptr, 0.6));
	TestTrue(TEXT("Periodic state repeats values with a new sequence"), Periodic.State == EPaddleState::Rally && Periodic.OwnScore == 3 && Periodic.OtherScore == 2 && Periodic.Slot == 0 && Periodic.Header.Sequence != State.Header.Sequence);
	TestTrue(TEXT("State change accepted"), Host.SetState(0, EPaddleState::Paused, 3, 2));
	FPaddleMessage Changed;
	TestTrue(TEXT("Changed state arrives promptly"), Client.ReceiveType(EPaddleMessageType::State, Changed, nullptr, 0.2));
	TestTrue(TEXT("Changed state fields"), Changed.State == EPaddleState::Paused && Changed.OwnScore == 3 && Changed.OtherScore == 2);

	// Goodbye disconnects at once.
	FPaddleMessage Bye = BaseMessage(EPaddleMessageType::Goodbye, Session, 9);
	TestTrue(TEXT("Goodbye sent"), Client.SendMessage(Bye));
	TestTrue(TEXT("Disconnected event arrives"), WaitLinkEvent(Host, EPaddleLinkEventType::Disconnected, LinkEvent, 1.0));
	TestTrue(TEXT("Disconnected event fields"), LinkEvent.Slot == 0 && LinkEvent.Session == Session && LinkEvent.GetName() == TEXT("Tester"));
	TestTrue(TEXT("Slot is free after Goodbye"), !Host.IsConnected(0) && Host.GetSession(0) == 0);
	TestFalse(TEXT("SendFeedback fails when disconnected"), Host.SendFeedback(0, EPaddleFeedbackKind::Contact, 0.5f, 0.5f));

	// Stop is safe twice and a new Start makes a new code.
	const FString OldCode = Host.GetCode();
	Host.Stop();
	Host.Stop();
	TestFalse(TEXT("Host is stopped"), Host.IsRunning());
	if (TestTrue(TEXT("Host restarts"), Host.Start()))
	{
		TestTrue(TEXT("Code is regenerated on Start"), Host.GetCode() != OldCode && Host.GetPort() > 0 && Host.GetCode().Len() == 4);
		Host.Stop();
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyLinkDuplicateMotionTest, "Rally.Link.Host.DuplicateAndOutOfOrderMotion", TestFlags)
bool FRallyLinkDuplicateMotionTest::RunTest(const FString&)
{
	FPaddleHost Host;
	if (!TestTrue(TEXT("Host starts"), Host.Start()))
	{
		return false;
	}

	FTestClient Client(Host.GetPort());
	const uint16 Code = Host.GetCodeValue();
	TestTrue(TEXT("Hello sent"), Client.SendMessage(HelloFor(Code, 1)));
	FPaddleMessage Welcome;
	if (!TestTrue(TEXT("Welcome arrives"), Client.ReceiveType(EPaddleMessageType::Welcome, Welcome, nullptr, 1.0)))
	{
		return false;
	}
	const uint32 Session = Welcome.NewSession;

	// Four samples arrive, then exact duplicates and older packets are ignored.
	FPaddleMessage Motion = BaseMessage(EPaddleMessageType::Motion, Session, 2);
	const double Times1[] = { 50.0, 50.02, 50.04, 50.06 };
	FillMotion(Motion, Times1, 4);
	TestTrue(TEXT("First motion sent"), Client.SendMessage(Motion));
	for (int32 Index = 0; Index < 4; ++Index)
	{
		FPaddleMotionEvent Event;
		TestTrue(TEXT("First batch sample arrives"), WaitMotion(Host, 0, Event, 1.0) && Event.Sample.Time == Times1[Index]);
	}

	// Same payload, different sequence; a retransmission of the same packet.
	Motion.Header.Sequence = 3;
	TestTrue(TEXT("Exact duplicate sent"), Client.SendMessage(Motion));
	// A packet with shuffled, already seen timestamps.
	FPaddleMessage Shuffled = BaseMessage(EPaddleMessageType::Motion, Session, 4);
	const double Times2[] = { 50.04, 49.9, 50.06, 50.0 };
	FillMotion(Shuffled, Times2, 4);
	TestTrue(TEXT("Shuffled old motion sent"), Client.SendMessage(Shuffled));
	// Repeated tail plus one new sample.
	FPaddleMessage Tail = BaseMessage(EPaddleMessageType::Motion, Session, 5);
	const double Times3[] = { 50.02, 50.04, 50.06, 50.08 };
	FillMotion(Tail, Times3, 4);
	TestTrue(TEXT("Overlap motion sent"), Client.SendMessage(Tail));
	FPaddleMotionEvent Event;
	if (TestTrue(TEXT("Only 50.08 arrives"), WaitMotion(Host, 0, Event, 1.0)))
	{
		TestTrue(TEXT("The new sample carries its arrival time"), Event.Sample.Time == 50.08 && Event.ArrivalTime > 0.);
	}
	FPlatformProcess::Sleep(0.06f);
	FPaddleMotionEvent Extra;
	TestFalse(TEXT("No duplicates delivered"), Host.DequeueMotion(0, Extra));

	// A later packet with a timestamp older than the latest is dropped entirely.
	FPaddleMessage Late = BaseMessage(EPaddleMessageType::Motion, Session, 6);
	const double Times4[] = { 40.0, 40.1, 40.2, 40.3 };
	FillMotion(Late, Times4, 4);
	TestTrue(TEXT("Late packet sent"), Client.SendMessage(Late));
	FPlatformProcess::Sleep(0.06f);
	TestFalse(TEXT("Out of order packet is dropped"), Host.DequeueMotion(0, Extra));

	// Within one packet an out of order sample is skipped but a newer one after it is kept.
	FPaddleMessage Mixed = BaseMessage(EPaddleMessageType::Motion, Session, 7);
	const double Times5[] = { 50.09, 50.07, 50.10, 50.08 };
	FillMotion(Mixed, Times5, 4);
	TestTrue(TEXT("Mixed packet sent"), Client.SendMessage(Mixed));
	FPaddleMotionEvent First, Second;
	TestTrue(TEXT("First kept sample is 50.09"), WaitMotion(Host, 0, First, 1.0) && First.Sample.Time == 50.09);
	TestTrue(TEXT("Second kept sample is 50.10"), WaitMotion(Host, 0, Second, 1.0) && Second.Sample.Time == 50.10);
	FPlatformProcess::Sleep(0.04f);
	TestFalse(TEXT("Stale samples inside the packet are dropped"), Host.DequeueMotion(0, Extra));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyLinkRewelcomeTimeoutTest, "Rally.Link.Host.RewelcomeAndTimeout", TestFlags)
bool FRallyLinkRewelcomeTimeoutTest::RunTest(const FString&)
{
	FPaddleHost Host;
	if (!TestTrue(TEXT("Host starts"), Host.Start()))
	{
		return false;
	}

	FTestClient Client(Host.GetPort());
	const uint16 Code = Host.GetCodeValue();
	TestTrue(TEXT("Hello sent"), Client.SendMessage(HelloFor(Code, 1)));
	FPaddleMessage FirstWelcome;
	TArray<uint8> FirstRaw;
	if (!TestTrue(TEXT("First Welcome arrives"), Client.ReceiveType(EPaddleMessageType::Welcome, FirstWelcome, &FirstRaw, 1.0)))
	{
		return false;
	}
	FPaddleLinkEvent Connected;
	TestTrue(TEXT("First Connected arrives"), WaitLinkEvent(Host, EPaddleLinkEventType::Connected, Connected, 1.0));

	// A Hello from the same address and port gets the same Welcome again.
	TestTrue(TEXT("Second Hello sent"), Client.SendMessage(HelloFor(Code, 2)));
	FPaddleMessage SecondWelcome;
	TArray<uint8> SecondRaw;
	TestTrue(TEXT("Second Welcome arrives"), Client.ReceiveType(EPaddleMessageType::Welcome, SecondWelcome, &SecondRaw, 1.0));
	TestTrue(TEXT("Re-welcome is identical"), FirstRaw == SecondRaw && SecondWelcome.NewSession == FirstWelcome.NewSession && SecondWelcome.Slot == FirstWelcome.Slot);
	FPlatformProcess::Sleep(0.08f);
	FPaddleLinkEvent Extra;
	TestFalse(TEXT("Re-welcome does not reconnect"), Host.DequeueLinkEvent(Extra));

	// Intentionally leave a tap and a swing in the game-thread queues while
	// the receive thread removes this session. A new join must not inherit them.
	FPaddleMessage Pending = BaseMessage(EPaddleMessageType::Motion, FirstWelcome.NewSession, 3);
	const double Times[] = { 302., 302.01 };
	FillMotion(Pending, Times, UE_ARRAY_COUNT(Times));
	TestTrue(TEXT("Pending samples sent"), Client.SendMessage(Pending));
	FPaddleMessage Tap = BaseMessage(EPaddleMessageType::Button, FirstWelcome.NewSession, 4);
	Tap.Button = EPaddleButton::Main;
	Tap.EventId = 36;
	TestTrue(TEXT("Pending tap sent"), Client.SendMessage(Tap));
	FPaddleMessage Ack;
	TestTrue(TEXT("Tap queued by the host"), Client.ReceiveType(EPaddleMessageType::ButtonAck, Ack, nullptr, 1.0));

	// Silence for three seconds drops the link.
	const double SilenceStart = FPlatformTime::Seconds();
	FPaddleLinkEvent Disconnected;
	if (!TestTrue(TEXT("Timeout disconnect arrives"), WaitLinkEvent(Host, EPaddleLinkEventType::Disconnected, Disconnected, 4.0)))
	{
		return false;
	}
	const double Silence = FPlatformTime::Seconds() - SilenceStart;
	TestTrue(TEXT("Timeout is about 3 s"), Silence >= 2.9 && Silence < 3.8);
	TestTrue(TEXT("Disconnected event fields"), Disconnected.Slot == 0 && Disconnected.Session == FirstWelcome.NewSession && Disconnected.GetName() == TEXT("Tester"));
	TestTrue(TEXT("Slot is free after timeout"), !Host.IsConnected(0));

	// Returning to Hello after the timeout makes a fresh session in the same slot.
	TestTrue(TEXT("Hello after timeout sent"), Client.SendMessage(HelloFor(Code, 3)));
	FPaddleMessage ThirdWelcome;
	TArray<uint8> ThirdRaw;
	if (!TestTrue(TEXT("Welcome after timeout arrives"), Client.ReceiveType(EPaddleMessageType::Welcome, ThirdWelcome, &ThirdRaw, 1.0)))
	{
		return false;
	}
	TestTrue(TEXT("New session after timeout"), ThirdWelcome.NewSession != 0 && ThirdWelcome.NewSession != FirstWelcome.NewSession && ThirdWelcome.Slot == 0 && ThirdRaw != FirstRaw);
	FPaddleLinkEvent Reconnected;
	TestTrue(TEXT("Reconnect event arrives"), WaitLinkEvent(Host, EPaddleLinkEventType::Connected, Reconnected, 1.0) && Reconnected.Session == ThirdWelcome.NewSession);

	FPaddleMotionEvent StaleSample;
	FPaddleButtonEvent StaleTap;
	TestFalse(TEXT("No swing from before reconnect"), Host.DequeueMotion(0, StaleSample));
	TestFalse(TEXT("No toss from before reconnect"), Host.DequeueButton(0, StaleTap));
	Pending.Header.Session = ThirdWelcome.NewSession;
	const double FreshTimes[] = { 1.5 };
	FillMotion(Pending, FreshTimes, 1);
	TestTrue(TEXT("New session can restart its clock"), Client.SendMessage(Pending));
	TestTrue(TEXT("Fresh sample delivered"), WaitMotion(Host, 0, StaleSample, 1.0) &&
		StaleSample.Session == ThirdWelcome.NewSession && StaleSample.Sample.Time == 1.5);

	// Two slots are available, and a third phone is refused as full.
	FTestClient SecondClient(Host.GetPort());
	TestTrue(TEXT("Second phone Hello sent"), SecondClient.SendMessage(HelloFor(Code, 1, TEXT("Other"))));
	FPaddleMessage SecondSlotWelcome;
	TestTrue(TEXT("Second phone gets slot 1"), SecondClient.ReceiveType(EPaddleMessageType::Welcome, SecondSlotWelcome, nullptr, 1.0) && SecondSlotWelcome.Slot == 1 && SecondSlotWelcome.NewSession != ThirdWelcome.NewSession);
	TestTrue(TEXT("Second slot connected"), Host.IsConnected(1));
	FTestClient ThirdClient(Host.GetPort());
	TestTrue(TEXT("Third phone Hello sent"), ThirdClient.SendMessage(HelloFor(Code, 1, TEXT("Third"))));
	FPaddleMessage FullReply;
	TArray<uint8> FullRaw;
	TestTrue(TEXT("Third phone gets Refused"), ThirdClient.ReceiveType(EPaddleMessageType::Refused, FullReply, &FullRaw, 1.0));
	TestTrue(TEXT("Third phone is refused as full"), FullReply.Reason == EPaddleRefusal::Full && FullRaw.Num() == 13);
	return true;
}

#endif
