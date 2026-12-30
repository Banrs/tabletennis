#include "Misc/AutomationTest.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "PaddleHost.h"
#include "PaddleProtocol.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <initializer_list>
#include <limits>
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
		return A.Time == B.Time && A.Attitude == B.Attitude && A.RotationRate == B.RotationRate && A.UserAcceleration == B.UserAcceleration;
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

	FPaddleMotionSample MakeSample(double Time, float Angle)
	{
		FPaddleMotionSample Sample;
		Sample.Time = Time;
		// Unit length quaternion with all four components exercised.
		const float Unit = 1.f / FMath::Sqrt(1.05f);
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

	/** A datagram with a good header and whatever payload the test asks for. */
	TArray<uint8> RawWithHeader(uint8 Type, const TArray<uint8>& Payload)
	{
		TArray<uint8> Out = { 0x50, 0x54, PaddleVersion, Type, 4, 3, 2, 1, 9, 0, 0, 0 };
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

		bool SendMessage(const FPaddleMessage& Message) const
		{
			TArray<uint8> Bytes;
			return EncodePaddle(Message, Bytes)
				&& sendto(Fd, Bytes.GetData(), Bytes.Num(), 0, reinterpret_cast<const sockaddr*>(&Target), sizeof(Target)) == Bytes.Num();
		}

		/** Right hand samples at the given times. */
		bool SendMotion(uint32 Session, uint32 Sequence, std::initializer_list<double> Times) const
		{
			FPaddleMessage Motion = BaseMessage(EPaddleMessageType::Motion, Session, Sequence);
			for (const double Time : Times)
			{
				Motion.Samples[Motion.SampleCount] = MakeSample(Time, 0.1f * Motion.SampleCount);
				++Motion.SampleCount;
			}
			return SendMessage(Motion);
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

		bool ReceiveType(EPaddleMessageType Type, FPaddleMessage& Out, TArray<uint8>* RawBytes = nullptr, double TimeoutSeconds = 1.0) const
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

	bool WaitMotion(FPaddleHost& Host, FPaddleMotionEvent& Out)
	{
		return WaitFor(1.0, [&]() { return Host.DequeueMotion(0, Out); });
	}

	bool WaitButton(FPaddleHost& Host, FPaddleButtonEvent& Out)
	{
		return WaitFor(1.0, [&]() { return Host.DequeueButton(0, Out); });
	}

	bool WaitLinkEvent(FPaddleHost& Host, EPaddleLinkEventType Type, FPaddleLinkEvent& Out, double TimeoutSeconds = 1.0)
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
		const int32 Type = static_cast<int32>(Message.Header.Type);
		TArray<uint8> Bytes;
		TestTrue(FString::Printf(TEXT("Type %d encodes"), Type), EncodePaddle(Message, Bytes));
		TestTrue(FString::Printf(TEXT("Type %d length is %d"), Type, ExpectedLengths[Index]), Bytes.Num() == ExpectedLengths[Index]);
		FPaddleMessage Decoded;
		TestTrue(FString::Printf(TEXT("Type %d decodes"), Type), DecodeBytes(Bytes, Decoded));
		TestTrue(FString::Printf(TEXT("Type %d round trips"), Type), SameMessage(Message, Decoded));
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

	// One bad value written into an otherwise valid datagram.
	const auto Rejects = [this, &Datagrams](const TCHAR* What, int32 Message, int32 Offset, auto Value)
	{
		TArray<uint8> Bad = Datagrams[Message];
		FMemory::Memcpy(&Bad[Offset], &Value, sizeof(Value));
		FPaddleMessage Decoded;
		TestFalse(What, DecodeBytes(Bad, Decoded));
	};
	constexpr int32 Motion = 1, Ping = 3, Pong = 7, Feedback = 8;
	Rejects(TEXT("Bad magic low byte"), Ping, 0, uint8(0x51));
	Rejects(TEXT("Bad magic high byte"), Ping, 1, uint8(0x55));
	Rejects(TEXT("Bad version"), Ping, 2, uint8(2));
	for (const uint8 BadType : { 0, 6, 15, 22, 255 }) Rejects(TEXT("Unknown type"), Ping, 3, BadType);

	// Non-finite numbers in every message that carries one.
	constexpr double NanDouble = std::numeric_limits<double>::quiet_NaN(), InfiniteDouble = std::numeric_limits<double>::infinity();
	constexpr float NanFloat = std::numeric_limits<float>::quiet_NaN(), InfiniteFloat = std::numeric_limits<float>::infinity();
	Rejects(TEXT("Ping NaN rejected"), Ping, 12, NanDouble);
	Rejects(TEXT("Pong infinity rejected"), Pong, 20, InfiniteDouble);
	Rejects(TEXT("Motion time NaN rejected"), Motion, 16, NanDouble);
	Rejects(TEXT("Attitude NaN rejected"), Motion, 24, NanFloat);
	Rejects(TEXT("Rotation infinite rejected"), Motion, 40, InfiniteFloat);
	Rejects(TEXT("Acceleration infinite rejected"), Motion, 52, -InfiniteFloat);
	Rejects(TEXT("Feedback NaN strength rejected"), Feedback, 20, NanFloat);
	Rejects(TEXT("Feedback infinite sharpness rejected"), Feedback, 24, InfiniteFloat);
	Rejects(TEXT("Feedback strength above 1 rejected"), Feedback, 20, 1.5f);
	Rejects(TEXT("Feedback sharpness below 0 rejected"), Feedback, 24, -0.01f);

	// Attitude length tolerance is 5%.
	for (const float Scale : { 0.90f, 0.949f, 0.951f, 1.049f, 1.051f, 1.10f, 0.f })
	{
		const bool bValid = Scale > 0.95f && Scale < 1.05f;
		FPaddleMessage Message = BaseMessage(EPaddleMessageType::Motion);
		Message.SampleCount = 1;
		// The bytes are changed after encoding, so the decoder itself is tested.
		TArray<uint8> Bytes = EncodeOrEmpty(Message);
		FMemory::Memcpy(&Bytes[36], &Scale, sizeof(Scale));
		FPaddleMessage Decoded;
		TestTrue(FString::Printf(TEXT("Decoder checks attitude scale %.3f"), Scale), DecodeBytes(Bytes, Decoded) == bValid);
		Message.Samples[0].Attitude.W = Scale;
		TestTrue(FString::Printf(TEXT("Encoder checks attitude scale %.3f"), Scale), EncodePaddle(Message, Bytes) == bValid);
	}

	// Counts, enums and lengths.
	const auto Decodes = [](uint8 Type, const TArray<uint8>& Payload)
	{
		FPaddleMessage Decoded;
		return DecodeBytes(RawWithHeader(Type, Payload), Decoded);
	};
	TestFalse(TEXT("Motion count 0 rejected"), Decodes(2, { 0, 0, 0, 0 }));
	TArray<uint8> FiveSamples = { 5, 0, 0, 0 };
	FiveSamples.SetNumZeroed(4 + 5 * PaddleSampleSize);
	TestFalse(TEXT("Motion count 5 rejected"), Decodes(2, FiveSamples));
	TestFalse(TEXT("Button 0 rejected"), Decodes(3, { 1, 0, 0, 0, 0 }));
	TestFalse(TEXT("Button 4 rejected"), Decodes(3, { 1, 0, 0, 0, 4 }));
	TestFalse(TEXT("Refused 0 rejected"), Decodes(17, { 0 }));
	TestFalse(TEXT("Refused 5 rejected"), Decodes(17, { 5 }));
	TestFalse(TEXT("Welcome slot 2 rejected"), Decodes(16, { 5, 0, 0, 0, 2 }));
	TestFalse(TEXT("State 6 rejected"), Decodes(20, { 6, 0, 0, 0 }));
	TestFalse(TEXT("State slot 2 rejected"), Decodes(20, { 0, 0, 0, 2 }));

	// Event 1, a kind, three reserved bytes, then 0.25 and 0.5.
	TestFalse(TEXT("Feedback kind 0 rejected"), Decodes(19, { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x80, 0x3E, 0, 0, 0, 0x3F }));
	TestFalse(TEXT("Feedback kind 7 rejected"), Decodes(19, { 1, 0, 0, 0, 7, 0, 0, 0, 0, 0, 0x80, 0x3E, 0, 0, 0, 0x3F }));
	TestTrue(TEXT("Feedback reserved bytes are ignored"), Decodes(19, { 1, 0, 0, 0, 1, 9, 9, 9, 0, 0, 0x80, 0x3E, 0, 0, 0, 0x3F }));

	// A Hello is the code, the length of the name, then the name.
	TestFalse(TEXT("Hello code 10000 rejected"), Decodes(1, { 0x10, 0x27, 0 }));
	TArray<uint8> LongName = { 1, 0, 25 };
	for (int32 Index = 0; Index < 25; ++Index) LongName.Add('a');
	TestFalse(TEXT("Hello 25 byte name rejected"), Decodes(1, LongName));
	for (const TArray<uint8>& BadName : { TArray<uint8>{ 0xFF }, TArray<uint8>{ 0xC0, 0xAF }, TArray<uint8>{ 0x00 }, TArray<uint8>{ 0xE0, 0x80, 0x80 }, TArray<uint8>{ 0xED, 0xA0, 0x80 } })
	{
		TArray<uint8> Payload = { 1, 0, static_cast<uint8>(BadName.Num()) };
		Payload.Append(BadName);
		TestFalse(TEXT("Invalid UTF-8 name rejected"), Decodes(1, Payload));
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
		TestTrue(TEXT("Wrong code gets Refused"), Client.ReceiveType(EPaddleMessageType::Refused, Reply, &Raw));
		TestTrue(TEXT("Refused is 13 bytes"), Raw.Num() == 13);
		TestTrue(TEXT("Refused reason is wrong code"), Reply.Reason == EPaddleRefusal::WrongCode && Reply.Header.Session == 0);
	}
	TestTrue(TEXT("Sixth attempt sent"), Client.SendMessage(HelloFor(Wrong(6), 6)));
	FPaddleMessage Reply;
	TestTrue(TEXT("Sixth attempt gets Refused"), Client.ReceiveType(EPaddleMessageType::Refused, Reply));
	TestTrue(TEXT("Sixth attempt is too many"), Reply.Reason == EPaddleRefusal::TooManyAttempts);
	// The block is per address, not per port, and even the right code waits for the minute window.
	TestTrue(TEXT("Correct code during block sent"), Client.SendMessage(HelloFor(Correct, 7)));
	TestTrue(TEXT("Correct code during block gets Refused"), Client.ReceiveType(EPaddleMessageType::Refused, Reply));
	TestTrue(TEXT("Block applies to correct code"), Reply.Reason == EPaddleRefusal::TooManyAttempts);
	FTestClient OtherPort(Host.GetPort());
	TestTrue(TEXT("Second port sent"), OtherPort.SendMessage(HelloFor(Wrong(1), 1)));
	TestTrue(TEXT("Second port gets Refused"), OtherPort.ReceiveType(EPaddleMessageType::Refused, Reply));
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
		TestTrue(TEXT("Every copy gets Refused"), Client.ReceiveType(EPaddleMessageType::Refused, Reply));
		TestTrue(TEXT("One mistyped code is one attempt"), Reply.Reason == EPaddleRefusal::WrongCode);
	}
	TestTrue(TEXT("Corrected code sent"), Client.SendMessage(HelloFor(Correct, 13)));
	TestTrue(TEXT("Corrected code is welcomed"), Client.ReceiveType(EPaddleMessageType::Welcome, Reply));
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
	TestTrue(TEXT("Hello sent"), Client.SendMessage(HelloFor(Host.GetCodeValue(), 1)));
	FPaddleMessage Welcome;
	TArray<uint8> WelcomeRaw;
	if (!TestTrue(TEXT("Welcome arrives"), Client.ReceiveType(EPaddleMessageType::Welcome, Welcome, &WelcomeRaw)))
	{
		return false;
	}
	TestTrue(TEXT("Welcome is 17 bytes"), WelcomeRaw.Num() == 17);
	TestTrue(TEXT("Welcome has session, slot 0 and header session 0"), Welcome.NewSession != 0 && Welcome.Slot == 0 && Welcome.Header.Session == 0 && Welcome.Header.Sequence == 1);
	const uint32 Session = Welcome.NewSession;

	FPaddleLinkEvent LinkEvent;
	if (!TestTrue(TEXT("Connected event arrives"), WaitLinkEvent(Host, EPaddleLinkEventType::Connected, LinkEvent)))
	{
		return false;
	}
	TestTrue(TEXT("Connected event fields"), LinkEvent.Slot == 0 && LinkEvent.Session == Session && LinkEvent.GetName() == TEXT("Tester") && LinkEvent.Time > 0.);
	TestTrue(TEXT("Host reports slot connected"), Host.IsConnected(0) && Host.GetSession(0) == Session && !Host.IsConnected(1));

	// Motion goes through the lock-free queue with arrival times.
	TestTrue(TEXT("Motion sent"), Client.SendMotion(Session, 2, { 10.0, 10.01, 10.02, 10.03 }));
	for (const double Time : { 10.0, 10.01, 10.02, 10.03 })
	{
		FPaddleMotionEvent Event;
		if (!TestTrue(FString::Printf(TEXT("Motion sample %.2f arrives"), Time), WaitMotion(Host, Event)))
		{
			return false;
		}
		TestTrue(TEXT("Motion sample fields"), Event.Slot == 0 && Event.Hand == EPaddleHand::Right && Event.Sample.Time == Time && Event.ArrivalTime > 0.);
	}

	// Feedback is sent three times, 8 ms apart, same eventId and bytes.
	TestFalse(TEXT("Invalid feedback values fail"), Host.SendFeedback(0, EPaddleFeedbackKind::Contact, 1.5f, 0.5f));
	const double Queued = FPlatformTime::Seconds();
	TestTrue(TEXT("SendFeedback accepted"), Host.SendFeedback(0, EPaddleFeedbackKind::Bounce, 0.6f, 0.3f));
	FPaddleMessage Feedbacks[3];
	TArray<uint8> FeedbackRaw[3];
	double FeedbackTimes[3] = {};
	for (int32 Index = 0; Index < 3; ++Index)
	{
		if (!TestTrue(FString::Printf(TEXT("Feedback copy %d arrives"), Index), Client.ReceiveType(EPaddleMessageType::Feedback, Feedbacks[Index], &FeedbackRaw[Index])))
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
	TestTrue(TEXT("ButtonAck arrives"), Client.ReceiveType(EPaddleMessageType::ButtonAck, Ack));
	TestTrue(TEXT("ButtonAck echoes eventId and session"), Ack.EventId == 4242 && Ack.Header.Session == Session);
	FPaddleButtonEvent ButtonEvent;
	if (TestTrue(TEXT("Button event arrives"), WaitButton(Host, ButtonEvent)))
	{
		TestTrue(TEXT("Button event fields"), ButtonEvent.EventId == 4242 && ButtonEvent.Button == EPaddleButton::Pause && ButtonEvent.Slot == 0);
	}
	Button.Header.Sequence = 7;
	TestTrue(TEXT("Repeated button sent"), Client.SendMessage(Button));
	FPaddleMessage AckAgain;
	TestTrue(TEXT("Repeated button is acknowledged again"), Client.ReceiveType(EPaddleMessageType::ButtonAck, AckAgain) && AckAgain.EventId == 4242);
	FPlatformProcess::Sleep(0.05f);
	TestFalse(TEXT("Repeated button event is de-duplicated"), Host.DequeueButton(0, ButtonEvent));

	// Ping is echoed with the Mac time.
	FPaddleMessage Ping = BaseMessage(EPaddleMessageType::Ping, Session, 8);
	Ping.PhoneTime = 1234.25;
	TestTrue(TEXT("Ping sent"), Client.SendMessage(Ping));
	FPaddleMessage Pong;
	TestTrue(TEXT("Pong arrives"), Client.ReceiveType(EPaddleMessageType::Pong, Pong));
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
	TestTrue(TEXT("Disconnected event arrives"), WaitLinkEvent(Host, EPaddleLinkEventType::Disconnected, LinkEvent));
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
	TestTrue(TEXT("Hello sent"), Client.SendMessage(HelloFor(Host.GetCodeValue(), 1)));
	FPaddleMessage Welcome;
	if (!TestTrue(TEXT("Welcome arrives"), Client.ReceiveType(EPaddleMessageType::Welcome, Welcome)))
	{
		return false;
	}
	const uint32 Session = Welcome.NewSession;

	// Four samples arrive, then exact duplicates and older packets are ignored.
	TestTrue(TEXT("First motion sent"), Client.SendMotion(Session, 2, { 50.0, 50.02, 50.04, 50.06 }));
	for (const double Time : { 50.0, 50.02, 50.04, 50.06 })
	{
		FPaddleMotionEvent Event;
		TestTrue(TEXT("First batch sample arrives"), WaitMotion(Host, Event) && Event.Sample.Time == Time);
	}

	TestTrue(TEXT("Exact duplicate sent"), Client.SendMotion(Session, 3, { 50.0, 50.02, 50.04, 50.06 }));
	TestTrue(TEXT("Shuffled old motion sent"), Client.SendMotion(Session, 4, { 50.04, 49.9, 50.06, 50.0 }));
	// Repeated tail plus one new sample.
	TestTrue(TEXT("Overlap motion sent"), Client.SendMotion(Session, 5, { 50.02, 50.04, 50.06, 50.08 }));
	FPaddleMotionEvent Event;
	if (TestTrue(TEXT("Only 50.08 arrives"), WaitMotion(Host, Event)))
	{
		TestTrue(TEXT("The new sample carries its arrival time"), Event.Sample.Time == 50.08 && Event.ArrivalTime > 0.);
	}
	FPlatformProcess::Sleep(0.06f);
	FPaddleMotionEvent Extra;
	TestFalse(TEXT("No duplicates delivered"), Host.DequeueMotion(0, Extra));

	// A later packet with a timestamp older than the latest is dropped entirely.
	TestTrue(TEXT("Late packet sent"), Client.SendMotion(Session, 6, { 40.0, 40.1, 40.2, 40.3 }));
	FPlatformProcess::Sleep(0.06f);
	TestFalse(TEXT("Out of order packet is dropped"), Host.DequeueMotion(0, Extra));

	// Within one packet an out of order sample is skipped but a newer one after it is kept.
	TestTrue(TEXT("Mixed packet sent"), Client.SendMotion(Session, 7, { 50.09, 50.07, 50.10, 50.08 }));
	FPaddleMotionEvent First, Second;
	TestTrue(TEXT("First kept sample is 50.09"), WaitMotion(Host, First) && First.Sample.Time == 50.09);
	TestTrue(TEXT("Second kept sample is 50.10"), WaitMotion(Host, Second) && Second.Sample.Time == 50.10);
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
	if (!TestTrue(TEXT("First Welcome arrives"), Client.ReceiveType(EPaddleMessageType::Welcome, FirstWelcome, &FirstRaw)))
	{
		return false;
	}
	FPaddleLinkEvent Connected;
	TestTrue(TEXT("First Connected arrives"), WaitLinkEvent(Host, EPaddleLinkEventType::Connected, Connected));

	// A Hello from the same address and port gets the same Welcome again.
	TestTrue(TEXT("Second Hello sent"), Client.SendMessage(HelloFor(Code, 2)));
	FPaddleMessage SecondWelcome;
	TArray<uint8> SecondRaw;
	TestTrue(TEXT("Second Welcome arrives"), Client.ReceiveType(EPaddleMessageType::Welcome, SecondWelcome, &SecondRaw));
	TestTrue(TEXT("Re-welcome is identical"), FirstRaw == SecondRaw && SecondWelcome.NewSession == FirstWelcome.NewSession && SecondWelcome.Slot == FirstWelcome.Slot);
	FPlatformProcess::Sleep(0.08f);
	FPaddleLinkEvent Extra;
	TestFalse(TEXT("Re-welcome does not reconnect"), Host.DequeueLinkEvent(Extra));

	// Intentionally leave a tap and a swing in the game-thread queues while
	// the receive thread removes this session. A new join must not inherit them.
	TestTrue(TEXT("Pending samples sent"), Client.SendMotion(FirstWelcome.NewSession, 3, { 302., 302.01 }));
	FPaddleMessage Tap = BaseMessage(EPaddleMessageType::Button, FirstWelcome.NewSession, 4);
	Tap.Button = EPaddleButton::Main;
	Tap.EventId = 36;
	TestTrue(TEXT("Pending tap sent"), Client.SendMessage(Tap));
	FPaddleMessage Ack;
	TestTrue(TEXT("Tap queued by the host"), Client.ReceiveType(EPaddleMessageType::ButtonAck, Ack));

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
	if (!TestTrue(TEXT("Welcome after timeout arrives"), Client.ReceiveType(EPaddleMessageType::Welcome, ThirdWelcome, &ThirdRaw)))
	{
		return false;
	}
	TestTrue(TEXT("New session after timeout"), ThirdWelcome.NewSession != 0 && ThirdWelcome.NewSession != FirstWelcome.NewSession && ThirdWelcome.Slot == 0 && ThirdRaw != FirstRaw);
	FPaddleLinkEvent Reconnected;
	TestTrue(TEXT("Reconnect event arrives"), WaitLinkEvent(Host, EPaddleLinkEventType::Connected, Reconnected) && Reconnected.Session == ThirdWelcome.NewSession);

	FPaddleMotionEvent StaleSample;
	FPaddleButtonEvent StaleTap;
	TestFalse(TEXT("No swing from before reconnect"), Host.DequeueMotion(0, StaleSample));
	TestFalse(TEXT("No toss from before reconnect"), Host.DequeueButton(0, StaleTap));
	TestTrue(TEXT("New session can restart its clock"), Client.SendMotion(ThirdWelcome.NewSession, 5, { 1.5 }));
	TestTrue(TEXT("Fresh sample delivered"), WaitMotion(Host, StaleSample) &&
		StaleSample.Session == ThirdWelcome.NewSession && StaleSample.Sample.Time == 1.5);

	// Two slots are available, and a third phone is refused as full.
	FTestClient SecondClient(Host.GetPort());
	TestTrue(TEXT("Second phone Hello sent"), SecondClient.SendMessage(HelloFor(Code, 1, TEXT("Other"))));
	FPaddleMessage SecondSlotWelcome;
	TestTrue(TEXT("Second phone gets slot 1"), SecondClient.ReceiveType(EPaddleMessageType::Welcome, SecondSlotWelcome) && SecondSlotWelcome.Slot == 1 && SecondSlotWelcome.NewSession != ThirdWelcome.NewSession);
	TestTrue(TEXT("Second slot connected"), Host.IsConnected(1));
	FTestClient ThirdClient(Host.GetPort());
	TestTrue(TEXT("Third phone Hello sent"), ThirdClient.SendMessage(HelloFor(Code, 1, TEXT("Third"))));
	FPaddleMessage FullReply;
	TArray<uint8> FullRaw;
	TestTrue(TEXT("Third phone gets Refused"), ThirdClient.ReceiveType(EPaddleMessageType::Refused, FullReply, &FullRaw));
	TestTrue(TEXT("Third phone is refused as full"), FullReply.Reason == EPaddleRefusal::Full && FullRaw.Num() == 13);
	return true;
}

#endif
