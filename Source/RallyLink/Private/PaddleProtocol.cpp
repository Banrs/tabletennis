#include "PaddleProtocol.h"

namespace Rally
{
	namespace
	{
		uint16 ReadU16(const uint8* P)
		{
			return static_cast<uint16>(P[0]) | (static_cast<uint16>(P[1]) << 8);
		}

		uint32 ReadU32(const uint8* P)
		{
			return static_cast<uint32>(P[0]) | (static_cast<uint32>(P[1]) << 8) | (static_cast<uint32>(P[2]) << 16) | (static_cast<uint32>(P[3]) << 24);
		}

		uint64 ReadU64(const uint8* P)
		{
			return static_cast<uint64>(ReadU32(P)) | (static_cast<uint64>(ReadU32(P + 4)) << 32);
		}

		float ReadF32(const uint8* P)
		{
			const uint32 Bits = ReadU32(P);
			float Value;
			FMemory::Memcpy(&Value, &Bits, sizeof(Value));
			return Value;
		}

		double ReadF64(const uint8* P)
		{
			const uint64 Bits = ReadU64(P);
			double Value;
			FMemory::Memcpy(&Value, &Bits, sizeof(Value));
			return Value;
		}

		void WriteU16(uint8* P, uint16 V)
		{
			P[0] = static_cast<uint8>(V);
			P[1] = static_cast<uint8>(V >> 8);
		}

		void WriteU32(uint8* P, uint32 V)
		{
			P[0] = static_cast<uint8>(V);
			P[1] = static_cast<uint8>(V >> 8);
			P[2] = static_cast<uint8>(V >> 16);
			P[3] = static_cast<uint8>(V >> 24);
		}

		void WriteU64(uint8* P, uint64 V)
		{
			WriteU32(P, static_cast<uint32>(V));
			WriteU32(P + 4, static_cast<uint32>(V >> 32));
		}

		void WriteF32(uint8* P, float V)
		{
			uint32 Bits;
			FMemory::Memcpy(&Bits, &V, sizeof(Bits));
			WriteU32(P, Bits);
		}

		void WriteF64(uint8* P, double V)
		{
			uint64 Bits;
			FMemory::Memcpy(&Bits, &V, sizeof(Bits));
			WriteU64(P, Bits);
		}

		bool IsFiniteVector(const FVector3f& V)
		{
			return FMath::IsFinite(V.X) && FMath::IsFinite(V.Y) && FMath::IsFinite(V.Z);
		}

		bool IsFiniteSample(const FPaddleMotionSample& S)
		{
			return FMath::IsFinite(S.Time) && FMath::IsFinite(S.Attitude.X) && FMath::IsFinite(S.Attitude.Y) && FMath::IsFinite(S.Attitude.Z) && FMath::IsFinite(S.Attitude.W)
				&& IsFiniteVector(S.RotationRate) && IsFiniteVector(S.UserAcceleration);
		}

		bool AttitudeLengthInRange(const FPaddleMotionSample& S)
		{
			const double X = S.Attitude.X, Y = S.Attitude.Y, Z = S.Attitude.Z, W = S.Attitude.W;
			const double LengthSquared = X * X + Y * Y + Z * Z + W * W;
			if (!FMath::IsFinite(LengthSquared)) return false;
			const double Length = FMath::Sqrt(LengthSquared);
			return Length >= 0.95 && Length <= 1.05;
		}

		bool IsValidSample(const FPaddleMotionSample& S)
		{
			return IsFiniteSample(S) && AttitudeLengthInRange(S);
		}

		void WriteSample(uint8* P, const FPaddleMotionSample& S)
		{
			WriteF64(P + 0, S.Time);
			WriteF32(P + 8, S.Attitude.X);
			WriteF32(P + 12, S.Attitude.Y);
			WriteF32(P + 16, S.Attitude.Z);
			WriteF32(P + 20, S.Attitude.W);
			WriteF32(P + 24, S.RotationRate.X);
			WriteF32(P + 28, S.RotationRate.Y);
			WriteF32(P + 32, S.RotationRate.Z);
			WriteF32(P + 36, S.UserAcceleration.X);
			WriteF32(P + 40, S.UserAcceleration.Y);
			WriteF32(P + 44, S.UserAcceleration.Z);
		}

		void ReadSample(const uint8* P, FPaddleMotionSample& S)
		{
			S.Time = ReadF64(P + 0);
			S.Attitude = FVector4f(ReadF32(P + 8), ReadF32(P + 12), ReadF32(P + 16), ReadF32(P + 20));
			S.RotationRate = FVector3f(ReadF32(P + 24), ReadF32(P + 28), ReadF32(P + 32));
			S.UserAcceleration = FVector3f(ReadF32(P + 36), ReadF32(P + 40), ReadF32(P + 44));
		}

		bool IsKnownType(uint8 Type)
		{
			switch (static_cast<EPaddleMessageType>(Type))
			{
			case EPaddleMessageType::Hello:
			case EPaddleMessageType::Motion:
			case EPaddleMessageType::Button:
			case EPaddleMessageType::Ping:
			case EPaddleMessageType::Goodbye:
			case EPaddleMessageType::Welcome:
			case EPaddleMessageType::Refused:
			case EPaddleMessageType::Pong:
			case EPaddleMessageType::Feedback:
			case EPaddleMessageType::State:
			case EPaddleMessageType::ButtonAck:
				return true;
			default:
				return false;
			}
		}

		bool IsValidHand(uint8 Hand) { return Hand <= static_cast<uint8>(EPaddleHand::Left); }
		bool IsValidButton(uint8 Button) { return Button >= 1 && Button <= 3; }
		bool IsValidReason(uint8 Reason) { return Reason >= 1 && Reason <= 4; }
		bool IsValidKind(uint8 Kind) { return Kind >= 1 && Kind <= 6; }
		bool IsValidState(uint8 State) { return State <= static_cast<uint8>(EPaddleState::Result); }
		bool IsValidSlot(uint8 Slot) { return Slot <= 1; }
		bool IsUnitAmount(float Value) { return FMath::IsFinite(Value) && Value >= 0.f && Value <= 1.f; }

		bool DecodeUtf8Name(const uint8* P, int32 Len, FString& Out)
		{
			Out.Reset();
			int32 Index = 0;
			while (Index < Len)
			{
				const uint8 C = P[Index++];
				uint32 Codepoint = 0;
				if (C == 0)
				{
					return false;
				}
				if (C < 0x80)
				{
					Codepoint = C;
				}
				else if ((C & 0xE0) == 0xC0)
				{
					if (C < 0xC2 || Index >= Len) return false;
					const uint8 C1 = P[Index++];
					if ((C1 & 0xC0) != 0x80) return false;
					Codepoint = (static_cast<uint32>(C & 0x1F) << 6) | (C1 & 0x3F);
				}
				else if ((C & 0xF0) == 0xE0)
				{
					if (Index + 1 >= Len) return false;
					const uint8 C1 = P[Index++];
					const uint8 C2 = P[Index++];
					if ((C2 & 0xC0) != 0x80) return false;
					if (C == 0xE0) { if (C1 < 0xA0 || C1 > 0xBF) return false; }
					else if (C == 0xED) { if (C1 < 0x80 || C1 > 0x9F) return false; }
					else if (C1 < 0x80 || C1 > 0xBF) return false;
					Codepoint = (static_cast<uint32>(C & 0x0F) << 12) | (static_cast<uint32>(C1 & 0x3F) << 6) | (C2 & 0x3F);
				}
				else if ((C & 0xF8) == 0xF0)
				{
					if (C > 0xF4 || Index + 2 >= Len) return false;
					const uint8 C1 = P[Index++];
					const uint8 C2 = P[Index++];
					const uint8 C3 = P[Index++];
					if ((C2 & 0xC0) != 0x80 || (C3 & 0xC0) != 0x80) return false;
					if (C == 0xF0) { if (C1 < 0x90 || C1 > 0xBF) return false; }
					else if (C == 0xF4) { if (C1 < 0x80 || C1 > 0x8F) return false; }
					else if (C1 < 0x80 || C1 > 0xBF) return false;
					Codepoint = (static_cast<uint32>(C & 0x07) << 18) | (static_cast<uint32>(C1 & 0x3F) << 12) | (static_cast<uint32>(C2 & 0x3F) << 6) | (C3 & 0x3F);
					if (Codepoint < 0x10000 || Codepoint > 0x10FFFF) return false;
				}
				else
				{
					return false;
				}

				if (Codepoint <= 0xFFFF)
				{
					Out.AppendChar(static_cast<TCHAR>(Codepoint));
				}
				else
				{
					Codepoint -= 0x10000;
					Out.AppendChar(static_cast<TCHAR>(0xD800 + (Codepoint >> 10)));
					Out.AppendChar(static_cast<TCHAR>(0xDC00 + (Codepoint & 0x3FF)));
				}
			}
			return true;
		}

		bool EncodeName(const FString& Name, ANSICHAR* Out, int32& OutLen)
		{
			const auto Converted = StringCast<UTF8CHAR>(*Name);
			const int32 Len = Converted.Length();
			if (Len < 0 || Len > PaddleMaxNameLength) return false;
			const UTF8CHAR* Bytes = Converted.Get();
			for (int32 Index = 0; Index < Len; ++Index)
			{
				const uint8 Byte = static_cast<uint8>(Bytes[Index]);
				if (Byte == 0) return false;
				Out[Index] = static_cast<ANSICHAR>(Byte);
			}
			OutLen = Len;
			return true;
		}

		void WriteHeader(uint8* P, const FPaddleHeader& Header)
		{
			WriteU16(P + 0, Header.Magic);
			P[2] = Header.Version;
			P[3] = static_cast<uint8>(Header.Type);
			WriteU32(P + 4, Header.Session);
			WriteU32(P + 8, Header.Sequence);
		}
	}

	bool EncodePaddle(const FPaddleMessage& Message, TArray<uint8>& Out)
	{
		Out.Reset();
		if (Message.Header.Magic != PaddleMagic || Message.Header.Version != PaddleVersion || !IsKnownType(static_cast<uint8>(Message.Header.Type)))
		{
			return false;
		}

		ANSICHAR NameBytes[PaddleMaxNameLength + 1] = {};
		int32 NameLen = 0;
		int32 Total = 0;

		switch (Message.Header.Type)
		{
		case EPaddleMessageType::Hello:
			if (Message.Code > 9999) return false;
			if (!EncodeName(Message.Name, NameBytes, NameLen)) return false;
			Total = 15 + NameLen;
			break;
		case EPaddleMessageType::Motion:
			if (Message.SampleCount < 1 || Message.SampleCount > PaddleMaxSamples) return false;
			if (!IsValidHand(static_cast<uint8>(Message.Hand))) return false;
			for (int32 Index = 0; Index < Message.SampleCount; ++Index)
			{
				if (!IsValidSample(Message.Samples[Index])) return false;
			}
			Total = 16 + Message.SampleCount * PaddleSampleSize;
			break;
		case EPaddleMessageType::Button:
			if (!IsValidButton(static_cast<uint8>(Message.Button))) return false;
			Total = 17;
			break;
		case EPaddleMessageType::Ping:
			if (!FMath::IsFinite(Message.PhoneTime)) return false;
			Total = 20;
			break;
		case EPaddleMessageType::Goodbye:
			Total = 12;
			break;
		case EPaddleMessageType::Welcome:
			if (!IsValidSlot(Message.Slot)) return false;
			Total = 17;
			break;
		case EPaddleMessageType::Refused:
			if (!IsValidReason(static_cast<uint8>(Message.Reason))) return false;
			Total = 13;
			break;
		case EPaddleMessageType::Pong:
			if (!FMath::IsFinite(Message.PhoneTime) || !FMath::IsFinite(Message.MacTime)) return false;
			Total = 28;
			break;
		case EPaddleMessageType::Feedback:
			if (!IsValidKind(static_cast<uint8>(Message.Kind))) return false;
			if (!IsUnitAmount(Message.Strength) || !IsUnitAmount(Message.Sharpness)) return false;
			Total = 28;
			break;
		case EPaddleMessageType::State:
			if (!IsValidState(static_cast<uint8>(Message.State)) || !IsValidSlot(Message.Slot)) return false;
			Total = 16;
			break;
		case EPaddleMessageType::ButtonAck:
			Total = 16;
			break;
		default:
			return false;
		}

		// Every payload stays within the 256 byte limit; this also catches future size mistakes.
		if (Total < PaddleHeaderSize || Total > PaddleMaxDatagram) return false;
		Out.AddUninitialized(Total);
		uint8* P = Out.GetData();
		FMemory::Memzero(P, Total);
		WriteHeader(P, Message.Header);

		switch (Message.Header.Type)
		{
		case EPaddleMessageType::Hello:
			WriteU16(P + 12, Message.Code);
			P[14] = static_cast<uint8>(NameLen);
			if (NameLen > 0) FMemory::Memcpy(P + 15, NameBytes, NameLen);
			break;
		case EPaddleMessageType::Motion:
			P[12] = static_cast<uint8>(Message.SampleCount);
			P[13] = static_cast<uint8>(Message.Hand);
			// 14..15 reserved, already zero.
			for (int32 Index = 0; Index < Message.SampleCount; ++Index)
			{
				WriteSample(P + 16 + Index * PaddleSampleSize, Message.Samples[Index]);
			}
			break;
		case EPaddleMessageType::Button:
			WriteU32(P + 12, Message.EventId);
			P[16] = static_cast<uint8>(Message.Button);
			break;
		case EPaddleMessageType::Ping:
			WriteF64(P + 12, Message.PhoneTime);
			break;
		case EPaddleMessageType::Goodbye:
			break;
		case EPaddleMessageType::Welcome:
			WriteU32(P + 12, Message.NewSession);
			P[16] = Message.Slot;
			break;
		case EPaddleMessageType::Refused:
			P[12] = static_cast<uint8>(Message.Reason);
			break;
		case EPaddleMessageType::Pong:
			WriteF64(P + 12, Message.PhoneTime);
			WriteF64(P + 20, Message.MacTime);
			break;
		case EPaddleMessageType::Feedback:
			WriteU32(P + 12, Message.EventId);
			P[16] = static_cast<uint8>(Message.Kind);
			// 17..19 reserved, already zero.
			WriteF32(P + 20, Message.Strength);
			WriteF32(P + 24, Message.Sharpness);
			break;
		case EPaddleMessageType::State:
			P[12] = static_cast<uint8>(Message.State);
			P[13] = Message.OwnScore;
			P[14] = Message.OtherScore;
			P[15] = Message.Slot;
			break;
		case EPaddleMessageType::ButtonAck:
			WriteU32(P + 12, Message.EventId);
			break;
		default:
			break;
		}
		return true;
	}

	bool DecodePaddle(TArrayView<const uint8> Bytes, FPaddleMessage& Out)
	{
		const int32 Len = Bytes.Num();
		if (Len < PaddleHeaderSize || Len > PaddleMaxDatagram)
		{
			return false;
		}
		const uint8* P = Bytes.GetData();
		if (ReadU16(P) != PaddleMagic || P[2] != PaddleVersion || !IsKnownType(P[3]))
		{
			return false;
		}

		const EPaddleMessageType Type = static_cast<EPaddleMessageType>(P[3]);
		FPaddleHeader Header;
		Header.Type = Type;
		Header.Session = ReadU32(P + 4);
		Header.Sequence = ReadU32(P + 8);

		switch (Type)
		{
		case EPaddleMessageType::Hello:
		{
			if (Len < 15) return false;
			const uint16 Code = ReadU16(P + 12);
			const uint8 NameLength = P[14];
			if (Code > 9999 || NameLength > PaddleMaxNameLength || Len != 15 + NameLength) return false;
			if (!DecodeUtf8Name(P + 15, NameLength, Out.Name)) return false;
			Out.Header = Header;
			Out.Code = Code;
			return true;
		}
		case EPaddleMessageType::Motion:
		{
			if (Len < 16) return false;
			const uint8 Count = P[12];
			const uint8 Hand = P[13];
			if (Count < 1 || Count > PaddleMaxSamples || !IsValidHand(Hand)) return false;
			if (Len != 16 + Count * PaddleSampleSize) return false;
			FPaddleMotionSample Samples[PaddleMaxSamples];
			for (int32 Index = 0; Index < Count; ++Index)
			{
				ReadSample(P + 16 + Index * PaddleSampleSize, Samples[Index]);
				if (!IsValidSample(Samples[Index])) return false;
			}
			Out.Header = Header;
			Out.Hand = static_cast<EPaddleHand>(Hand);
			Out.SampleCount = Count;
			for (int32 Index = 0; Index < Count; ++Index)
			{
				Out.Samples[Index] = Samples[Index];
			}
			Out.Name.Reset();
			return true;
		}
		case EPaddleMessageType::Button:
		{
			if (Len != 17) return false;
			const uint8 Button = P[16];
			if (!IsValidButton(Button)) return false;
			Out.Header = Header;
			Out.EventId = ReadU32(P + 12);
			Out.Button = static_cast<EPaddleButton>(Button);
			Out.Name.Reset();
			return true;
		}
		case EPaddleMessageType::Ping:
		{
			if (Len != 20) return false;
			const double PhoneTime = ReadF64(P + 12);
			if (!FMath::IsFinite(PhoneTime)) return false;
			Out.Header = Header;
			Out.PhoneTime = PhoneTime;
			Out.Name.Reset();
			return true;
		}
		case EPaddleMessageType::Goodbye:
		{
			if (Len != 12) return false;
			Out.Header = Header;
			Out.Name.Reset();
			return true;
		}
		case EPaddleMessageType::Welcome:
		{
			if (Len != 17) return false;
			const uint8 Slot = P[16];
			if (!IsValidSlot(Slot)) return false;
			Out.Header = Header;
			Out.NewSession = ReadU32(P + 12);
			Out.Slot = Slot;
			Out.Name.Reset();
			return true;
		}
		case EPaddleMessageType::Refused:
		{
			if (Len != 13) return false;
			const uint8 Reason = P[12];
			if (!IsValidReason(Reason)) return false;
			Out.Header = Header;
			Out.Reason = static_cast<EPaddleRefusal>(Reason);
			Out.Name.Reset();
			return true;
		}
		case EPaddleMessageType::Pong:
		{
			if (Len != 28) return false;
			const double PhoneTime = ReadF64(P + 12);
			const double MacTime = ReadF64(P + 20);
			if (!FMath::IsFinite(PhoneTime) || !FMath::IsFinite(MacTime)) return false;
			Out.Header = Header;
			Out.PhoneTime = PhoneTime;
			Out.MacTime = MacTime;
			Out.Name.Reset();
			return true;
		}
		case EPaddleMessageType::Feedback:
		{
			if (Len != 28) return false;
			const uint8 Kind = P[16];
			const float Strength = ReadF32(P + 20);
			const float Sharpness = ReadF32(P + 24);
			if (!IsValidKind(Kind) || !IsUnitAmount(Strength) || !IsUnitAmount(Sharpness)) return false;
			Out.Header = Header;
			Out.EventId = ReadU32(P + 12);
			Out.Kind = static_cast<EPaddleFeedbackKind>(Kind);
			Out.Strength = Strength;
			Out.Sharpness = Sharpness;
			Out.Name.Reset();
			return true;
		}
		case EPaddleMessageType::State:
		{
			if (Len != 16) return false;
			const uint8 State = P[12];
			const uint8 Slot = P[15];
			if (!IsValidState(State) || !IsValidSlot(Slot)) return false;
			Out.Header = Header;
			Out.State = static_cast<EPaddleState>(State);
			Out.OwnScore = P[13];
			Out.OtherScore = P[14];
			Out.Slot = Slot;
			Out.Name.Reset();
			return true;
		}
		case EPaddleMessageType::ButtonAck:
		{
			if (Len != 16) return false;
			Out.Header = Header;
			Out.EventId = ReadU32(P + 12);
			Out.Name.Reset();
			return true;
		}
		default:
			return false;
		}
	}
}
