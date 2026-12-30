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

		void WriteU16(TArray<uint8>& Out, uint16 V)
		{
			Out.Add(static_cast<uint8>(V));
			Out.Add(static_cast<uint8>(V >> 8));
		}

		void WriteU32(TArray<uint8>& Out, uint32 V)
		{
			WriteU16(Out, static_cast<uint16>(V));
			WriteU16(Out, static_cast<uint16>(V >> 16));
		}

		void WriteU64(TArray<uint8>& Out, uint64 V)
		{
			WriteU32(Out, static_cast<uint32>(V));
			WriteU32(Out, static_cast<uint32>(V >> 32));
		}

		void WriteF32(TArray<uint8>& Out, float V)
		{
			uint32 Bits;
			FMemory::Memcpy(&Bits, &V, sizeof(Bits));
			WriteU32(Out, Bits);
		}

		void WriteF64(TArray<uint8>& Out, double V)
		{
			uint64 Bits;
			FMemory::Memcpy(&Bits, &V, sizeof(Bits));
			WriteU64(Out, Bits);
		}

		bool IsFiniteVector(const FVector3f& V)
		{
			return FMath::IsFinite(V.X) && FMath::IsFinite(V.Y) && FMath::IsFinite(V.Z);
		}

		bool IsValidSample(const FPaddleMotionSample& S)
		{
			const double X = S.Attitude.X, Y = S.Attitude.Y, Z = S.Attitude.Z, W = S.Attitude.W;
			const double Length = FMath::Sqrt(X * X + Y * Y + Z * Z + W * W);
			return FMath::IsFinite(S.Time) && FMath::IsFinite(Length) && Length >= 0.95 && Length <= 1.05
				&& IsFiniteVector(S.RotationRate) && IsFiniteVector(S.UserAcceleration);
		}

		void WriteSample(TArray<uint8>& Out, const FPaddleMotionSample& S)
		{
			WriteF64(Out, S.Time);
			for (const float V : { S.Attitude.X, S.Attitude.Y, S.Attitude.Z, S.Attitude.W,
				S.RotationRate.X, S.RotationRate.Y, S.RotationRate.Z, S.UserAcceleration.X, S.UserAcceleration.Y, S.UserAcceleration.Z })
			{
				WriteF32(Out, V);
			}
		}

		void ReadSample(const uint8* P, FPaddleMotionSample& S)
		{
			S.Time = ReadF64(P + 0);
			S.Attitude = FVector4f(ReadF32(P + 8), ReadF32(P + 12), ReadF32(P + 16), ReadF32(P + 20));
			S.RotationRate = FVector3f(ReadF32(P + 24), ReadF32(P + 28), ReadF32(P + 32));
			S.UserAcceleration = FVector3f(ReadF32(P + 36), ReadF32(P + 40), ReadF32(P + 44));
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
				uint32 Codepoint = C;
				int32 Following = 0;
				// The first following byte has a narrower range after E0, ED, F0 and F4,
				// which rules out overlong forms, surrogates and anything past U+10FFFF.
				uint8 Low = 0x80, High = 0xBF;
				if (C >= 0xC2 && C <= 0xDF)
				{
					Following = 1;
					Codepoint = C & 0x1F;
				}
				else if (C >= 0xE0 && C <= 0xEF)
				{
					Following = 2;
					Codepoint = C & 0x0F;
					if (C == 0xE0) Low = 0xA0;
					if (C == 0xED) High = 0x9F;
				}
				else if (C >= 0xF0 && C <= 0xF4)
				{
					Following = 3;
					Codepoint = C & 0x07;
					if (C == 0xF0) Low = 0x90;
					if (C == 0xF4) High = 0x8F;
				}
				else if (C == 0 || C >= 0x80)
				{
					return false;
				}
				for (; Following > 0; --Following)
				{
					if (Index >= Len || P[Index] < Low || P[Index] > High) return false;
					Codepoint = (Codepoint << 6) | (P[Index++] & 0x3F);
					Low = 0x80;
					High = 0xBF;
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

		/** Checks and writes everything after the header. */
		bool WritePayload(const FPaddleMessage& Message, TArray<uint8>& Out)
		{
			switch (Message.Header.Type)
			{
			case EPaddleMessageType::Hello:
			{
				const auto Name = StringCast<UTF8CHAR>(*Message.Name);
				if (Message.Code > 9999 || Name.Length() > PaddleMaxNameLength) return false;
				WriteU16(Out, Message.Code);
				Out.Add(static_cast<uint8>(Name.Length()));
				Out.Append(reinterpret_cast<const uint8*>(Name.Get()), Name.Length());
				return true;
			}
			case EPaddleMessageType::Motion:
				if (Message.SampleCount < 1 || Message.SampleCount > PaddleMaxSamples || !IsValidHand(static_cast<uint8>(Message.Hand))) return false;
				Out.Add(static_cast<uint8>(Message.SampleCount));
				Out.Add(static_cast<uint8>(Message.Hand));
				WriteU16(Out, 0); // Reserved.
				for (int32 Index = 0; Index < Message.SampleCount; ++Index)
				{
					if (!IsValidSample(Message.Samples[Index])) return false;
					WriteSample(Out, Message.Samples[Index]);
				}
				return true;
			case EPaddleMessageType::Button:
				if (!IsValidButton(static_cast<uint8>(Message.Button))) return false;
				WriteU32(Out, Message.EventId);
				Out.Add(static_cast<uint8>(Message.Button));
				return true;
			case EPaddleMessageType::Ping:
				if (!FMath::IsFinite(Message.PhoneTime)) return false;
				WriteF64(Out, Message.PhoneTime);
				return true;
			case EPaddleMessageType::Goodbye:
				return true;
			case EPaddleMessageType::Welcome:
				if (!IsValidSlot(Message.Slot)) return false;
				WriteU32(Out, Message.NewSession);
				Out.Add(Message.Slot);
				return true;
			case EPaddleMessageType::Refused:
				if (!IsValidReason(static_cast<uint8>(Message.Reason))) return false;
				Out.Add(static_cast<uint8>(Message.Reason));
				return true;
			case EPaddleMessageType::Pong:
				if (!FMath::IsFinite(Message.PhoneTime) || !FMath::IsFinite(Message.MacTime)) return false;
				WriteF64(Out, Message.PhoneTime);
				WriteF64(Out, Message.MacTime);
				return true;
			case EPaddleMessageType::Feedback:
				if (!IsValidKind(static_cast<uint8>(Message.Kind)) || !IsUnitAmount(Message.Strength) || !IsUnitAmount(Message.Sharpness)) return false;
				WriteU32(Out, Message.EventId);
				WriteU32(Out, static_cast<uint8>(Message.Kind)); // The kind and three reserved bytes.
				WriteF32(Out, Message.Strength);
				WriteF32(Out, Message.Sharpness);
				return true;
			case EPaddleMessageType::State:
				if (!IsValidState(static_cast<uint8>(Message.State)) || !IsValidSlot(Message.Slot)) return false;
				Out.Add(static_cast<uint8>(Message.State));
				Out.Add(Message.OwnScore);
				Out.Add(Message.OtherScore);
				Out.Add(Message.Slot);
				return true;
			case EPaddleMessageType::ButtonAck:
				WriteU32(Out, Message.EventId);
				return true;
			default:
				return false;
			}
		}
	}

	bool EncodePaddle(const FPaddleMessage& Message, TArray<uint8>& Out)
	{
		Out.Reset(PaddleMaxDatagram);
		const FPaddleHeader& Header = Message.Header;
		WriteU16(Out, Header.Magic);
		Out.Add(Header.Version);
		Out.Add(static_cast<uint8>(Header.Type));
		WriteU32(Out, Header.Session);
		WriteU32(Out, Header.Sequence);
		if (Header.Magic == PaddleMagic && Header.Version == PaddleVersion && WritePayload(Message, Out) && Out.Num() <= PaddleMaxDatagram)
		{
			return true;
		}
		Out.Reset();
		return false;
	}

	bool DecodePaddle(TArrayView<const uint8> Bytes, FPaddleMessage& Out)
	{
		const int32 Len = Bytes.Num();
		if (Len < PaddleHeaderSize || Len > PaddleMaxDatagram)
		{
			return false;
		}
		const uint8* P = Bytes.GetData();
		if (ReadU16(P) != PaddleMagic || P[2] != PaddleVersion)
		{
			return false;
		}

		FPaddleHeader Header;
		Header.Type = static_cast<EPaddleMessageType>(P[3]);
		Header.Session = ReadU32(P + 4);
		Header.Sequence = ReadU32(P + 8);

		switch (Header.Type)
		{
		case EPaddleMessageType::Hello:
		{
			if (Len < 15) return false;
			const uint16 Code = ReadU16(P + 12);
			const uint8 NameLength = P[14];
			if (Code > 9999 || NameLength > PaddleMaxNameLength || Len != 15 + NameLength) return false;
			if (!DecodeUtf8Name(P + 15, NameLength, Out.Name)) return false;
			Out.Code = Code;
			break;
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
			Out.Hand = static_cast<EPaddleHand>(Hand);
			Out.SampleCount = Count;
			for (int32 Index = 0; Index < Count; ++Index)
			{
				Out.Samples[Index] = Samples[Index];
			}
			break;
		}
		case EPaddleMessageType::Button:
		{
			if (Len != 17) return false;
			const uint8 Button = P[16];
			if (!IsValidButton(Button)) return false;
			Out.EventId = ReadU32(P + 12);
			Out.Button = static_cast<EPaddleButton>(Button);
			break;
		}
		case EPaddleMessageType::Ping:
		{
			if (Len != 20) return false;
			const double PhoneTime = ReadF64(P + 12);
			if (!FMath::IsFinite(PhoneTime)) return false;
			Out.PhoneTime = PhoneTime;
			break;
		}
		case EPaddleMessageType::Goodbye:
			if (Len != 12) return false;
			break;
		case EPaddleMessageType::Welcome:
		{
			if (Len != 17) return false;
			const uint8 Slot = P[16];
			if (!IsValidSlot(Slot)) return false;
			Out.NewSession = ReadU32(P + 12);
			Out.Slot = Slot;
			break;
		}
		case EPaddleMessageType::Refused:
		{
			if (Len != 13) return false;
			const uint8 Reason = P[12];
			if (!IsValidReason(Reason)) return false;
			Out.Reason = static_cast<EPaddleRefusal>(Reason);
			break;
		}
		case EPaddleMessageType::Pong:
		{
			if (Len != 28) return false;
			const double PhoneTime = ReadF64(P + 12);
			const double MacTime = ReadF64(P + 20);
			if (!FMath::IsFinite(PhoneTime) || !FMath::IsFinite(MacTime)) return false;
			Out.PhoneTime = PhoneTime;
			Out.MacTime = MacTime;
			break;
		}
		case EPaddleMessageType::Feedback:
		{
			if (Len != 28) return false;
			const uint8 Kind = P[16];
			const float Strength = ReadF32(P + 20);
			const float Sharpness = ReadF32(P + 24);
			if (!IsValidKind(Kind) || !IsUnitAmount(Strength) || !IsUnitAmount(Sharpness)) return false;
			Out.EventId = ReadU32(P + 12);
			Out.Kind = static_cast<EPaddleFeedbackKind>(Kind);
			Out.Strength = Strength;
			Out.Sharpness = Sharpness;
			break;
		}
		case EPaddleMessageType::State:
		{
			if (Len != 16) return false;
			const uint8 State = P[12];
			const uint8 Slot = P[15];
			if (!IsValidState(State) || !IsValidSlot(Slot)) return false;
			Out.State = static_cast<EPaddleState>(State);
			Out.OwnScore = P[13];
			Out.OtherScore = P[14];
			Out.Slot = Slot;
			break;
		}
		case EPaddleMessageType::ButtonAck:
			if (Len != 16) return false;
			Out.EventId = ReadU32(P + 12);
			break;
		default:
			return false;
		}
		Out.Header = Header;
		if (Header.Type != EPaddleMessageType::Hello) Out.Name.Reset();
		return true;
	}
}
