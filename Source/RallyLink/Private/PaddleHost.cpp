#include "PaddleHost.h"

#include "Algo/Find.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Misc/CommandLine.h"
#include "Modules/ModuleManager.h"

#include <atomic>
#include <dns_sd.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdlib.h>
#include <Security/Security.h>
#include <sys/socket.h>
#include <unistd.h>

DEFINE_LOG_CATEGORY_STATIC(LogRallyLink, Log, All);

IMPLEMENT_MODULE(FDefaultModuleImpl, RallyLink);

namespace Rally
{
	namespace
	{
		/** Fixed capacity single producer single consumer ring. Never allocates. */
		template <typename T, uint32 Capacity>
		class TSpscRing
		{
			static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two");

		public:
			void Reset()
			{
				Head.store(0, std::memory_order_relaxed);
				Tail.store(0, std::memory_order_relaxed);
			}

			bool Push(const T& Item)
			{
				const uint64 WriteIndex = Tail.load(std::memory_order_relaxed);
				const uint64 ReadIndex = Head.load(std::memory_order_acquire);
				if (WriteIndex - ReadIndex >= Capacity)
				{
					return false;
				}
				Items[WriteIndex & (Capacity - 1)] = Item;
				Tail.store(WriteIndex + 1, std::memory_order_release);
				return true;
			}

			bool Pop(T& Out)
			{
				const uint64 ReadIndex = Head.load(std::memory_order_relaxed);
				const uint64 WriteIndex = Tail.load(std::memory_order_acquire);
				if (ReadIndex == WriteIndex)
				{
					return false;
				}
				Out = Items[ReadIndex & (Capacity - 1)];
				Head.store(ReadIndex + 1, std::memory_order_release);
				return true;
			}

		private:
			std::atomic<uint64> Head{0};
			std::atomic<uint64> Tail{0};
			T Items[Capacity];
		};

		struct FClientAddress
		{
			uint8 Length = 0;
			uint8 Bytes[16] = {};
		};

		struct FEndpoint
		{
			FClientAddress Address;
			uint16 Port = 0;
		};

		FEndpoint MakeEndpoint(const sockaddr_storage& From)
		{
			FEndpoint Result;
			if (From.ss_family == AF_INET)
			{
				const sockaddr_in* V4 = reinterpret_cast<const sockaddr_in*>(&From);
				Result.Port = ntohs(V4->sin_port);
				Result.Address.Length = 4;
				FMemory::Memcpy(Result.Address.Bytes, &V4->sin_addr, 4);
			}
			else if (From.ss_family == AF_INET6)
			{
				const sockaddr_in6* V6 = reinterpret_cast<const sockaddr_in6*>(&From);
				Result.Port = ntohs(V6->sin6_port);
				if (IN6_IS_ADDR_V4MAPPED(&V6->sin6_addr))
				{
					Result.Address.Length = 4;
					FMemory::Memcpy(Result.Address.Bytes, &V6->sin6_addr.s6_addr[12], 4);
				}
				else
				{
					Result.Address.Length = 16;
					FMemory::Memcpy(Result.Address.Bytes, &V6->sin6_addr, 16);
				}
			}
			return Result;
		}

		bool SameAddress(const FClientAddress& A, const FClientAddress& B)
		{
			return A.Length == B.Length && A.Length > 0 && FMemory::Memcmp(A.Bytes, B.Bytes, A.Length) == 0;
		}

		bool SameEndpoint(const FEndpoint& A, const FEndpoint& B)
		{
			return A.Port == B.Port && SameAddress(A.Address, B.Address);
		}

		uint16 PeekU16(const uint8* P)
		{
			return static_cast<uint16>(P[0]) | (static_cast<uint16>(P[1]) << 8);
		}

		enum class ECommandType : uint8 { Feedback, SetState };

		struct FCommand
		{
			ECommandType Type = ECommandType::Feedback;
			uint32 Session = 0;
			int32 Slot = 0;
			uint32 EventId = 0;
			EPaddleFeedbackKind Kind = EPaddleFeedbackKind::Contact;
			float Strength = 0.f;
			float Sharpness = 0.f;
			EPaddleState State = EPaddleState::Waiting;
			uint8 OwnScore = 0;
			uint8 OtherScore = 0;
		};

		struct FPendingFeedback
		{
			bool bActive = false;
			int32 Slot = 0;
			uint16 Length = 0;
			uint8 CopiesLeft = 0;
			double NextTime = 0.;
			uint8 Data[32] = {};
		};

		struct FAttempt
		{
			FClientAddress Address;
			uint16 Code = 0;
			double Time = 0.;
		};

		struct FDesiredState
		{
			bool bHas = false;
			EPaddleState State = EPaddleState::Waiting;
			uint8 OwnScore = 0;
			uint8 OtherScore = 0;
			bool bDirty = false;
			double NextTime = 0.;
		};

		struct FPaddleSlot
		{
			bool bConnected = false;
			uint32 Session = 0;
			sockaddr_storage Peer = {};
			socklen_t PeerLen = 0;
			double LastHeard = 0.;
			char NameUtf8[PaddleMaxNameLength + 1] = {};
			uint8 WelcomeData[32] = {};
			int32 WelcomeLength = 0;
			bool bHasLatestTime = false;
			double LatestTime = 0.;
			uint32 SeenButtons[16] = {};
			bool SeenButtonValid[16] = {};
			int32 SeenButtonNext = 0;
		};

		constexpr double SlotTimeoutSeconds = 3.0;
		constexpr double FeedbackSpacingSeconds = 0.008;
		constexpr double StatePeriodSeconds = 0.25;
		constexpr double WrongCodeWindowSeconds = 60.0;
		constexpr int32 MaxWrongCodes = 5;
		constexpr int32 MaxPendingFeedback = 128;
		constexpr int32 MaxAttempts = 64;
		constexpr int32 MaxPollMs = 4;

		uint32 SecureRandomU32()
		{
			uint32 Value = 0;
			if (SecRandomCopyBytes(kSecRandomDefault, sizeof(Value), &Value) != errSecSuccess)
			{
				arc4random_buf(&Value, sizeof(Value));
			}
			return Value;
		}

		uint16 RandomCodeValue()
		{
			// Reject the top of the uint32 range so every code is equally likely.
			constexpr uint32 Limit = 4294960000u;
			uint32 Value = 0;
			do
			{
				Value = SecureRandomU32();
			} while (Value >= Limit);
			return static_cast<uint16>(Value % 10000u);
		}

		void SetNonBlocking(int Fd)
		{
			const int Flags = fcntl(Fd, F_GETFL, 0);
			if (Flags >= 0)
			{
				fcntl(Fd, F_SETFL, Flags | O_NONBLOCK);
			}
		}

		int OpenUdpSocket(int32& OutPort, bool bLocal)
		{
			int Fd = socket(AF_INET6, SOCK_DGRAM, 0);
			if (Fd >= 0)
			{
				const int Off = 0;
				setsockopt(Fd, IPPROTO_IPV6, IPV6_V6ONLY, &Off, sizeof(Off));
				sockaddr_in6 Addr = {};
				Addr.sin6_family = AF_INET6;
				Addr.sin6_addr = bLocal ? in6addr_loopback : in6addr_any;
				Addr.sin6_port = 0;
				if (bind(Fd, reinterpret_cast<const sockaddr*>(&Addr), sizeof(Addr)) == 0)
				{
					sockaddr_in6 Bound = {};
					socklen_t BoundLen = sizeof(Bound);
					if (getsockname(Fd, reinterpret_cast<sockaddr*>(&Bound), &BoundLen) == 0)
					{
						OutPort = ntohs(Bound.sin6_port);
						SetNonBlocking(Fd);
						return Fd;
					}
				}
				close(Fd);
			}

			Fd = socket(AF_INET, SOCK_DGRAM, 0);
			if (Fd < 0)
			{
				return -1;
			}
			sockaddr_in Addr = {};
			Addr.sin_family = AF_INET;
			Addr.sin_addr.s_addr = htonl(bLocal ? INADDR_LOOPBACK : INADDR_ANY);
			Addr.sin_port = 0;
			if (bind(Fd, reinterpret_cast<const sockaddr*>(&Addr), sizeof(Addr)) != 0)
			{
				close(Fd);
				return -1;
			}
			sockaddr_in Bound = {};
			socklen_t BoundLen = sizeof(Bound);
			if (getsockname(Fd, reinterpret_cast<sockaddr*>(&Bound), &BoundLen) != 0)
			{
				close(Fd);
				return -1;
			}
			OutPort = ntohs(Bound.sin_port);
			SetNonBlocking(Fd);
			return Fd;
		}
	}

	struct FPaddleHost::FImpl : public FRunnable
	{
		FRunnableThread* Thread = nullptr;
		std::atomic<bool> bStop{false};
		std::atomic<bool> bRunning{false};
		std::atomic<int32> BoundPort{0};
		std::atomic<uint16> CodeValue{0};
		int UdpFd = -1;
		int Wake[2] = { -1, -1 };
		DNSServiceRef DnsRef = nullptr;
		bool bLoopback = false;
		FString CourtName = TEXT("Solis Table Tennis");

		FPaddleSlot Slots[2];
		std::atomic<bool> SlotConnected[2] = {};
		std::atomic<uint32> SlotSession[2] = {};
		std::atomic<bool> bSplit{false};
		FString PreviousAlias[2];
		double PreferUntil[2] = {};
		FDesiredState Desired[2];

		TSpscRing<FPaddleMotionEvent, 512> MotionQueues[2];
		TSpscRing<FPaddleButtonEvent, 64> ButtonQueues[2];
		TSpscRing<FPaddleLinkEvent, 64> LinkEvents;
		TSpscRing<FCommand, 256> Commands;

		FPendingFeedback PendingFeedback[MaxPendingFeedback];
		FAttempt Attempts[MaxAttempts];
		int32 AttemptCount = 0;

		TArray<uint8> Scratch;
		FPaddleMessage Incoming;
		uint32 OutSequence = 0;
		std::atomic<uint32> NextFeedbackEventId{1};

		FImpl()
		{
			CodeValue.store(RandomCodeValue());
		}

		~FImpl()
		{
			StopHost();
		}

		// Wake poll immediately on a hit. The queue owns the data, so one byte
		// is enough even when multiple hits are ready or the pipe is full.
		void WakeReceiver()
		{
			if (Wake[1] < 0) return;
			const uint8 Signal = 1;
			const ssize_t Sent = write(Wake[1], &Signal, 1);
			(void)Sent;
		}

		void CloseWake()
		{
			for (int& Fd : Wake)
			{
				if (Fd >= 0) close(Fd);
				Fd = -1;
			}
		}

		uint32 NextSequence()
		{
			++OutSequence;
			if (OutSequence == 0)
			{
				++OutSequence;
			}
			return OutSequence;
		}

		uint16 MakeCode(uint16 Previous)
		{
			uint16 Value = RandomCodeValue();
			if (Value == Previous)
			{
				Value = static_cast<uint16>((Value + 1) % 10000);
			}
			return Value;
		}

		uint32 MakeSession() const
		{
			uint32 Session = 0;
			while (Session == 0 || (Slots[0].bConnected && Slots[0].Session == Session) || (Slots[1].bConnected && Slots[1].Session == Session))
			{
				Session = SecureRandomU32();
			}
			return Session;
		}

		void ClearSlots()
		{
			for (int32 Index = 0; Index < 2; ++Index)
			{
				SlotConnected[Index].store(false, std::memory_order_release);
				SlotSession[Index].store(0, std::memory_order_release);
				Slots[Index] = FPaddleSlot();
			}
		}

		bool StartHost()
		{
			if (Thread != nullptr)
			{
				return false;
			}
			ClearSlots();
			for (int32 Index = 0; Index < 2; ++Index)
			{
				Desired[Index] = FDesiredState();
				MotionQueues[Index].Reset();
				ButtonQueues[Index].Reset();
			}
			LinkEvents.Reset();
			Commands.Reset();
			for (FPendingFeedback& Pending : PendingFeedback) Pending.bActive = false;
			AttemptCount = 0;
			bSplit.store(false);
			for (FString& Alias : PreviousAlias) Alias.Reset();
			OutSequence = 0;
			NextFeedbackEventId.store(1);
			Scratch.Reset();
			Scratch.Reserve(PaddleMaxDatagram);
			CodeValue.store(MakeCode(CodeValue.load()));

			int32 NewPort = 0;
#if WITH_DEV_AUTOMATION_TESTS
			bLoopback = FParse::Param(FCommandLine::Get(), TEXT("RallyLoopback"));
#endif
			const int Fd = OpenUdpSocket(NewPort, bLoopback);
			if (Fd < 0)
			{
				return false;
			}
#if WITH_DEV_AUTOMATION_TESTS
			// Scripts/test-phones.sh launches the editor and two Swift clients with
			// a shared test fixture. This socket accepts only loopback traffic.
			if (bLoopback)
			{
				const FString Suffix = FPlatformMisc::GetEnvironmentVariable(TEXT("RALLY_TEST_ID"));
				const FString Digits = FPlatformMisc::GetEnvironmentVariable(TEXT("RALLY_TEST_DIGITS"));
				CourtName = TEXT("Solis QA ") + Suffix.Left(12);
				if (Digits.Len() == 4 && Digits.IsNumeric()) CodeValue.store(uint16(FCString::Atoi(*Digits)));
			}
#endif
			UdpFd = Fd;
			if (pipe(Wake) == 0)
			{
				SetNonBlocking(Wake[0]);
				SetNonBlocking(Wake[1]);
			}
			BoundPort.store(NewPort);
			bStop.store(false, std::memory_order_release);
			bRunning.store(true, std::memory_order_release);
			FRunnableThread* Created = FRunnableThread::Create(this, TEXT("RallyLinkReceive"), 128 * 1024, TPri_AboveNormal);
			if (Created == nullptr)
			{
				bRunning.store(false, std::memory_order_release);
				close(UdpFd);
				CloseWake();
				UdpFd = -1;
				BoundPort.store(0);
				return false;
			}
			Thread = Created;
			return true;
		}

		void StopHost()
		{
			if (Thread != nullptr)
			{
				bStop.store(true, std::memory_order_release);
				WakeReceiver();
				Thread->WaitForCompletion();
				CloseWake();
				delete Thread;
				Thread = nullptr;
			}
			bRunning.store(false, std::memory_order_release);
			BoundPort.store(0);
			ClearSlots();
		}

		void SendBytes(const sockaddr_storage& To, socklen_t ToLen, const uint8* Data, int32 Len)
		{
			if (UdpFd < 0 || Len <= 0)
			{
				return;
			}
			sendto(UdpFd, Data, Len, 0, reinterpret_cast<const sockaddr*>(&To), ToLen);
		}

		void SendToPeer(int32 SlotIndex, const uint8* Data, int32 Len)
		{
			const FPaddleSlot& Slot = Slots[SlotIndex];
			if (Slot.bConnected) SendBytes(Slot.Peer, Slot.PeerLen, Data, Len);
		}

		/** Stamps the session and the next sequence number, then sends to a connected phone. */
		void SendMessage(int32 SlotIndex, FPaddleMessage& Message)
		{
			Message.Header.Session = Slots[SlotIndex].Session;
			Message.Header.Sequence = NextSequence();
			if (EncodePaddle(Message, Scratch))
			{
				SendToPeer(SlotIndex, Scratch.GetData(), Scratch.Num());
			}
		}

		/** Refusals go to phones without a session. */
		void SendRefused(const sockaddr_storage& To, socklen_t ToLen, EPaddleRefusal Reason)
		{
			FPaddleMessage Message;
			Message.Header.Type = EPaddleMessageType::Refused;
			Message.Header.Sequence = NextSequence();
			Message.Reason = Reason;
			if (EncodePaddle(Message, Scratch))
			{
				SendBytes(To, ToLen, Scratch.GetData(), Scratch.Num());
			}
		}

		void SendPong(int32 SlotIndex, double PhoneTime, double Now)
		{
			FPaddleMessage Message;
			Message.Header.Type = EPaddleMessageType::Pong;
			Message.PhoneTime = PhoneTime;
			Message.MacTime = Now;
			SendMessage(SlotIndex, Message);
		}

		void SendButtonAck(int32 SlotIndex, uint32 EventId)
		{
			FPaddleMessage Message;
			Message.Header.Type = EPaddleMessageType::ButtonAck;
			Message.EventId = EventId;
			SendMessage(SlotIndex, Message);
		}

		void SendState(int32 SlotIndex)
		{
			const FDesiredState& State = Desired[SlotIndex];
			FPaddleMessage Message;
			Message.Header.Type = EPaddleMessageType::State;
			Message.State = State.State;
			Message.OwnScore = State.OwnScore;
			Message.OtherScore = State.OtherScore;
			Message.Slot = static_cast<uint8>(SlotIndex);
			SendMessage(SlotIndex, Message);
		}

		int32 FindSessionSlot(const FEndpoint& From, uint32 Session) const
		{
			for (int32 Index = 0; Index < 2; ++Index)
			{
				if (Slots[Index].bConnected && Slots[Index].Session == Session && SameEndpoint(MakeEndpoint(Slots[Index].Peer), From))
				{
					return Index;
				}
			}
			return -1;
		}

		bool MarkButtonIfNew(FPaddleSlot& Slot, uint32 EventId)
		{
			for (int32 Index = 0; Index < 16; ++Index)
			{
				if (Slot.SeenButtonValid[Index] && Slot.SeenButtons[Index] == EventId)
				{
					return false;
				}
			}
			Slot.SeenButtons[Slot.SeenButtonNext] = EventId;
			Slot.SeenButtonValid[Slot.SeenButtonNext] = true;
			Slot.SeenButtonNext = (Slot.SeenButtonNext + 1) & 15;
			return true;
		}

		void CopyNameUtf8(const FString& Name, char* Out)
		{
			FMemory::Memzero(Out, PaddleMaxNameLength + 1);
			const auto Converted = StringCast<UTF8CHAR>(*Name);
			const int32 Len = FMath::Min(Converted.Length(), PaddleMaxNameLength);
			if (Len > 0)
			{
				FMemory::Memcpy(Out, Converted.Get(), Len);
			}
		}

		void ConnectSlot(int32 SlotIndex, const sockaddr_storage& From, socklen_t FromLen, const FString& Name, double Now)
		{
			FPaddleSlot& Slot = Slots[SlotIndex];
			Slot = FPaddleSlot();
			Slot.bConnected = true;
			Slot.Session = MakeSession();
			Slot.Peer = From;
			Slot.PeerLen = FromLen;
			Slot.LastHeard = Now;
			CopyNameUtf8(Name, Slot.NameUtf8);

			FPaddleMessage Welcome;
			Welcome.Header.Type = EPaddleMessageType::Welcome;
			Welcome.Header.Sequence = NextSequence();
			Welcome.NewSession = Slot.Session;
			Welcome.Slot = static_cast<uint8>(SlotIndex);
			if (EncodePaddle(Welcome, Scratch) && Scratch.Num() <= static_cast<int32>(sizeof(Slot.WelcomeData)))
			{
				FMemory::Memcpy(Slot.WelcomeData, Scratch.GetData(), Scratch.Num());
				Slot.WelcomeLength = Scratch.Num();
				SendBytes(From, FromLen, Slot.WelcomeData, Slot.WelcomeLength);
			}

			Desired[SlotIndex] = {};
			SlotSession[SlotIndex].store(Slot.Session, std::memory_order_release);
			SlotConnected[SlotIndex].store(true, std::memory_order_release);

			FPaddleLinkEvent Event;
			Event.Type = EPaddleLinkEventType::Connected;
			Event.Slot = SlotIndex;
			Event.Session = Slot.Session;
			Event.Time = Now;
			FMemory::Memcpy(Event.NameUtf8, Slot.NameUtf8, sizeof(Event.NameUtf8));
			LinkEvents.Push(Event);
		}

		void DisconnectSlot(int32 SlotIndex, double Now)
		{
			FPaddleSlot& Slot = Slots[SlotIndex];
			if (!Slot.bConnected)
			{
				return;
			}
			FPaddleLinkEvent Event;
			Event.Type = EPaddleLinkEventType::Disconnected;
			Event.Slot = SlotIndex;
			Event.Session = Slot.Session;
			Event.Time = Now;
			FMemory::Memcpy(Event.NameUtf8, Slot.NameUtf8, sizeof(Event.NameUtf8));

			if (bSplit.load() && Event.GetName().StartsWith(TEXT("Paddle-")))
			{
				PreviousAlias[SlotIndex] = Event.GetName();
				PreferUntil[SlotIndex] = Now + 120.;
			}
			else PreviousAlias[SlotIndex].Reset();

			SlotConnected[SlotIndex].store(false, std::memory_order_release);
			SlotSession[SlotIndex].store(0, std::memory_order_release);
			for (FPendingFeedback& Pending : PendingFeedback)
			{
				if (Pending.Slot == SlotIndex) Pending.bActive = false;
			}
			Slot = FPaddleSlot();
			LinkEvents.Push(Event);
		}

		void ExpireSlots(double Now)
		{
			for (int32 Index = 0; Index < 2; ++Index)
			{
				if (Slots[Index].bConnected && Now - Slots[Index].LastHeard >= SlotTimeoutSeconds)
				{
					DisconnectSlot(Index, Now);
				}
			}
		}

		void PruneAttempts(double Now)
		{
			int32 Out = 0;
			for (int32 Index = 0; Index < AttemptCount; ++Index)
			{
				if (Now - Attempts[Index].Time < WrongCodeWindowSeconds)
				{
					Attempts[Out++] = Attempts[Index];
				}
			}
			AttemptCount = Out;
		}

		int32 CountAttempts(const FClientAddress& Address) const
		{
			int32 Count = 0;
			for (int32 Index = 0; Index < AttemptCount; ++Index)
			{
				if (SameAddress(Attempts[Index].Address, Address))
				{
					++Count;
				}
			}
			return Count;
		}

		/** Counts each wrong code once. A phone repeats its Hello until an answer gets through. */
		void RecordAttempt(const FClientAddress& Address, uint16 Code, double Now)
		{
			for (int32 Index = 0; Index < AttemptCount; ++Index)
			{
				if (Attempts[Index].Code == Code && SameAddress(Attempts[Index].Address, Address)) return;
			}
			FAttempt NewAttempt;
			NewAttempt.Address = Address;
			NewAttempt.Code = Code;
			NewAttempt.Time = Now;
			if (AttemptCount < MaxAttempts)
			{
				Attempts[AttemptCount++] = NewAttempt;
				return;
			}
			int32 Oldest = 0;
			for (int32 Index = 1; Index < AttemptCount; ++Index)
			{
				if (Attempts[Index].Time < Attempts[Oldest].Time)
				{
					Oldest = Index;
				}
			}
			Attempts[Oldest] = NewAttempt;
		}

		void HandleHello(const FPaddleMessage& Message, const sockaddr_storage& From, socklen_t FromLen, const FEndpoint& Endpoint, double Now)
		{
			if (Message.Header.Session != 0)
			{
				return;
			}
			PruneAttempts(Now);
			const int32 Failures = CountAttempts(Endpoint.Address);
			if (Failures >= MaxWrongCodes)
			{
				SendRefused(From, FromLen, EPaddleRefusal::TooManyAttempts);
				return;
			}
			if (Message.Code != CodeValue.load(std::memory_order_relaxed))
			{
				RecordAttempt(Endpoint.Address, Message.Code, Now);
				SendRefused(From, FromLen, EPaddleRefusal::WrongCode);
				return;
			}
			for (int32 Index = 0; Index < 2; ++Index)
			{
				FPaddleSlot& Slot = Slots[Index];
				if (Slot.bConnected && SameEndpoint(MakeEndpoint(Slot.Peer), Endpoint))
				{
					// Same welcome again, same session and slot.
					Slot.LastHeard = Now;
					if (Slot.WelcomeLength > 0)
					{
						SendBytes(From, FromLen, Slot.WelcomeData, Slot.WelcomeLength);
					}
					return;
				}
			}
			int32 FreeSlot = -1;
			for (int32 Index = 0; Index < 2; ++Index)
			{
				if (!Slots[Index].bConnected)
				{
					if (FreeSlot < 0) FreeSlot = Index;
					// This is a preference among free seats only. It never replaces
					// a connected device and never substitutes for the pairing code.
					if (bSplit.load() && Now < PreferUntil[Index] && Message.Name == PreviousAlias[Index])
					{
						FreeSlot = Index;
						break;
					}
				}
			}
			if (FreeSlot < 0)
			{
				SendRefused(From, FromLen, EPaddleRefusal::Full);
				return;
			}
			ConnectSlot(FreeSlot, From, FromLen, Message.Name, Now);
		}

		void HandleMotion(int32 SlotIndex, const FPaddleMessage& Message, double Now)
		{
			FPaddleSlot& Slot = Slots[SlotIndex];
			for (int32 Index = 0; Index < Message.SampleCount; ++Index)
			{
				const FPaddleMotionSample& Sample = Message.Samples[Index];
				if (Slot.bHasLatestTime && !(Sample.Time > Slot.LatestTime))
				{
					continue;
				}
				Slot.bHasLatestTime = true;
				Slot.LatestTime = Sample.Time;
				FPaddleMotionEvent Event;
				Event.Sample = Sample;
				Event.Session = Slot.Session;
				Event.Hand = Message.Hand;
				Event.Slot = SlotIndex;
				Event.ArrivalTime = Now;
				MotionQueues[SlotIndex].Push(Event);
			}
		}

		void HandleButton(int32 SlotIndex, const FPaddleMessage& Message, double Now)
		{
			FPaddleSlot& Slot = Slots[SlotIndex];
			SendButtonAck(SlotIndex, Message.EventId);
			if (MarkButtonIfNew(Slot, Message.EventId))
			{
				FPaddleButtonEvent Event;
				Event.EventId = Message.EventId;
				Event.Session = Slot.Session;
				Event.Button = Message.Button;
				Event.Slot = SlotIndex;
				Event.ArrivalTime = Now;
				ButtonQueues[SlotIndex].Push(Event);
			}
		}

		void HandleDatagram(const uint8* Data, int32 Len, const sockaddr_storage& From, socklen_t FromLen, double Now)
		{
			ExpireSlots(Now);
			if (Len >= 15 && Len <= 15 + PaddleMaxNameLength && PeekU16(Data) == PaddleMagic && Data[2] != PaddleVersion && Data[3] == static_cast<uint8>(EPaddleMessageType::Hello))
			{
				const uint8 NameLength = Data[14];
				if (NameLength <= PaddleMaxNameLength && Len == 15 + NameLength)
				{
					SendRefused(From, FromLen, EPaddleRefusal::WrongVersion);
				}
				return;
			}
			if (!DecodePaddle(TArrayView<const uint8>(Data, Len), Incoming))
			{
				return;
			}
			const FEndpoint Endpoint = MakeEndpoint(From);
			if (Incoming.Header.Type == EPaddleMessageType::Hello)
			{
				HandleHello(Incoming, From, FromLen, Endpoint, Now);
				return;
			}
			const int32 SlotIndex = FindSessionSlot(Endpoint, Incoming.Header.Session);
			if (SlotIndex < 0)
			{
				return;
			}
			switch (Incoming.Header.Type)
			{
			case EPaddleMessageType::Motion:
				HandleMotion(SlotIndex, Incoming, Now);
				break;
			case EPaddleMessageType::Button:
				HandleButton(SlotIndex, Incoming, Now);
				break;
			case EPaddleMessageType::Ping:
				SendPong(SlotIndex, Incoming.PhoneTime, Now);
				break;
			case EPaddleMessageType::Goodbye:
				DisconnectSlot(SlotIndex, Now);
				return;
			default:
				// Only the Mac sends the rest.
				return;
			}
			Slots[SlotIndex].LastHeard = Now;
		}

		void DrainSocket()
		{
			// Longer than any datagram, so one that is too long is seen as such and dropped.
			uint8 Buffer[2 * PaddleMaxDatagram];
			for (int32 Guard = 0; Guard < 128; ++Guard)
			{
				sockaddr_storage From = {};
				socklen_t FromLen = sizeof(From);
				const ssize_t Received = recvfrom(UdpFd, Buffer, sizeof(Buffer), 0, reinterpret_cast<sockaddr*>(&From), &FromLen);
				if (Received < 0)
				{
					if (errno == EINTR)
					{
						continue;
					}
					break;
				}
				HandleDatagram(Buffer, static_cast<int32>(Received), From, FromLen, FPlatformTime::Seconds());
			}
		}

		void StartFeedback(const FCommand& Command)
		{
			FPendingFeedback* Pending = Algo::FindByPredicate(PendingFeedback, [](const FPendingFeedback& P) { return !P.bActive; });
			if (Pending == nullptr)
			{
				return;
			}
			FPaddleMessage Message;
			Message.Header.Type = EPaddleMessageType::Feedback;
			Message.Header.Session = Command.Session;
			Message.Header.Sequence = NextSequence();
			Message.EventId = Command.EventId;
			Message.Kind = Command.Kind;
			Message.Strength = Command.Strength;
			Message.Sharpness = Command.Sharpness;
			if (!EncodePaddle(Message, Scratch) || Scratch.Num() > static_cast<int32>(sizeof(Pending->Data)))
			{
				return;
			}
			Pending->bActive = true;
			Pending->Slot = Command.Slot;
			Pending->Length = static_cast<uint16>(Scratch.Num());
			Pending->CopiesLeft = 3;
			Pending->NextTime = FPlatformTime::Seconds();
			FMemory::Memcpy(Pending->Data, Scratch.GetData(), Scratch.Num());
		}

		void ProcessCommands()
		{
			FCommand Command;
			while (Commands.Pop(Command))
			{
				const FPaddleSlot& Peer = Slots[Command.Slot];
				if (!Peer.bConnected || Command.Session != Peer.Session) continue;
				if (Command.Type == ECommandType::Feedback)
				{
					StartFeedback(Command);
				}
				else
				{
					FDesiredState& State = Desired[Command.Slot];
					if (!State.bHas || State.State != Command.State || State.OwnScore != Command.OwnScore || State.OtherScore != Command.OtherScore)
					{
						State.bHas = true;
						State.State = Command.State;
						State.OwnScore = Command.OwnScore;
						State.OtherScore = Command.OtherScore;
						State.bDirty = true;
					}
				}
			}
		}

		void RunScheduled(double Now)
		{
			ExpireSlots(Now);
			for (FPendingFeedback& Pending : PendingFeedback)
			{
				if (!Pending.bActive || Now < Pending.NextTime)
				{
					continue;
				}
				SendToPeer(Pending.Slot, Pending.Data, Pending.Length);
				--Pending.CopiesLeft;
				if (Pending.CopiesLeft == 0)
				{
					Pending.bActive = false;
				}
				else
				{
					Pending.NextTime = Now + FeedbackSpacingSeconds;
				}
			}
			for (int32 Index = 0; Index < 2; ++Index)
			{
				if (Slots[Index].bConnected && Desired[Index].bHas)
				{
					FDesiredState& State = Desired[Index];
					if (State.bDirty || Now >= State.NextTime)
					{
						SendState(Index);
						State.bDirty = false;
						State.NextTime = Now + StatePeriodSeconds;
					}
				}
			}
		}

		int32 ComputePollTimeoutMs(double Now) const
		{
			double Next = Now + (MaxPollMs / 1000.0);
			for (const FPendingFeedback& Pending : PendingFeedback)
			{
				if (Pending.bActive && Pending.NextTime < Next)
				{
					Next = Pending.NextTime;
				}
			}
			for (int32 Index = 0; Index < 2; ++Index)
			{
				if (Slots[Index].bConnected)
				{
					if (Desired[Index].bHas && Desired[Index].NextTime < Next)
					{
						Next = Desired[Index].NextTime;
					}
					const double ExpireAt = Slots[Index].LastHeard + SlotTimeoutSeconds;
					if (ExpireAt < Next)
					{
						Next = ExpireAt;
					}
				}
			}
			return FMath::Clamp(FMath::CeilToInt((Next - Now) * 1000.0), 0, MaxPollMs);
		}

		static void DNSSD_API OnRegisterReply(DNSServiceRef, DNSServiceFlags, DNSServiceErrorType ErrorCode, const char* Name, const char* ServiceType, const char* Domain, void*)
		{
			if (ErrorCode != kDNSServiceErr_NoError)
			{
				UE_LOG(LogRallyLink, Warning, TEXT("Bonjour registration failed with error %d"), static_cast<int32>(ErrorCode));
			}
		}

		virtual uint32 Run() override
		{
			const uint16 NetworkPort = htons(static_cast<uint16>(BoundPort.load(std::memory_order_relaxed)));
			const uint32 Interface = bLoopback ? kDNSServiceInterfaceIndexLocalOnly : kDNSServiceInterfaceIndexAny;
			const DNSServiceErrorType RegisterError = DNSServiceRegister(&DnsRef, 0, Interface, TCHAR_TO_UTF8(*CourtName),
				"_rallypaddle._udp", nullptr, bLoopback ? "localhost." : nullptr, NetworkPort, 0, nullptr, &FImpl::OnRegisterReply, this);
			if (RegisterError != kDNSServiceErr_NoError)
			{
				UE_LOG(LogRallyLink, Warning, TEXT("Bonjour registration failed with error %d"), static_cast<int32>(RegisterError));
				DnsRef = nullptr;
			}

			while (!bStop.load(std::memory_order_acquire))
			{
				ProcessCommands();
				RunScheduled(FPlatformTime::Seconds());

				// poll ignores a negative fd, for a missing wake pipe or Bonjour.
				pollfd Fds[3] = {
					{ UdpFd, POLLIN, 0 },
					{ Wake[0], POLLIN, 0 },
					{ DnsRef != nullptr ? DNSServiceRefSockFD(DnsRef) : -1, POLLIN, 0 }
				};
				const int Ready = poll(Fds, UE_ARRAY_COUNT(Fds), ComputePollTimeoutMs(FPlatformTime::Seconds()));
				if (Ready < 0)
				{
					if (errno != EINTR)
					{
						FPlatformProcess::SleepNoStats(0.005f);
					}
					continue;
				}
				if (Ready == 0)
				{
					continue;
				}
				if ((Fds[1].revents & POLLIN) != 0)
				{
					uint8 Signals[256];
					const ssize_t Received = read(Wake[0], Signals, sizeof(Signals));
					(void)Received;
				}
				const short DnsEvents = Fds[2].revents;
				if ((DnsEvents & POLLIN) != 0 ? DNSServiceProcessResult(DnsRef) != kDNSServiceErr_NoError :
					(DnsEvents & (POLLERR | POLLHUP | POLLNVAL)) != 0)
				{
					DNSServiceRefDeallocate(DnsRef);
					DnsRef = nullptr;
				}
				if ((Fds[0].revents & POLLIN) != 0)
				{
					DrainSocket();
				}
			}

			if (DnsRef != nullptr)
			{
				DNSServiceRefDeallocate(DnsRef);
				DnsRef = nullptr;
			}
			if (UdpFd >= 0)
			{
				close(UdpFd);
				UdpFd = -1;
			}
			return 0;
		}
	};

	FString FPaddleLinkEvent::GetName() const
	{
		if (NameUtf8[0] == 0)
		{
			return FString();
		}
		const auto Converted = StringCast<TCHAR>(reinterpret_cast<const UTF8CHAR*>(NameUtf8));
		return FString(Converted.Length(), Converted.Get());
	}

	FPaddleHost::FPaddleHost()
		: Impl(MakeUnique<FImpl>())
	{
	}

	// The implementation stops itself when it goes.
	FPaddleHost::~FPaddleHost() = default;

	bool FPaddleHost::Start()
	{
		return Impl->StartHost();
	}

	void FPaddleHost::Stop()
	{
		Impl->StopHost();
	}

	bool FPaddleHost::IsRunning() const
	{
		return Impl->bRunning.load(std::memory_order_acquire);
	}

	bool FPaddleHost::IsConnected(int32 Slot) const
	{
		if (Slot < 0 || Slot > 1)
		{
			return false;
		}
		return Impl->SlotConnected[Slot].load(std::memory_order_acquire);
	}

	void FPaddleHost::KeepPlayerOrder(bool bSplit)
	{
		Impl->bSplit.store(bSplit);
	}

	uint32 FPaddleHost::GetSession(int32 Slot) const
	{
		if (Slot < 0 || Slot > 1)
		{
			return 0;
		}
		return Impl->SlotSession[Slot].load(std::memory_order_acquire);
	}

	FString FPaddleHost::GetCode() const
	{
		return FString::Printf(TEXT("%04u"), static_cast<uint32>(Impl->CodeValue.load(std::memory_order_relaxed)));
	}

	uint16 FPaddleHost::GetCodeValue() const
	{
		return Impl->CodeValue.load(std::memory_order_relaxed);
	}

	int32 FPaddleHost::GetPort() const
	{
		return Impl->BoundPort.load(std::memory_order_acquire);
	}

	bool FPaddleHost::SendFeedback(int32 Slot, EPaddleFeedbackKind Kind, float Strength, float Sharpness)
	{
		if (Slot < 0 || Slot > 1 || !Impl->bRunning.load(std::memory_order_acquire) || !Impl->SlotConnected[Slot].load(std::memory_order_acquire))
		{
			return false;
		}
		const uint8 KindByte = static_cast<uint8>(Kind);
		if (KindByte < 1 || KindByte > 6 || !FMath::IsFinite(Strength) || !FMath::IsFinite(Sharpness) || Strength < 0.f || Strength > 1.f || Sharpness < 0.f || Sharpness > 1.f)
		{
			return false;
		}
		FCommand Command;
		Command.Type = ECommandType::Feedback;
		Command.Slot = Slot;
		Command.Session = GetSession(Slot);
		if (!Command.Session) return false;
		Command.Kind = Kind;
		Command.Strength = Strength;
		Command.Sharpness = Sharpness;
		Command.EventId = Impl->NextFeedbackEventId.fetch_add(1, std::memory_order_relaxed);
		if (Command.EventId == 0)
		{
			Command.EventId = Impl->NextFeedbackEventId.fetch_add(1, std::memory_order_relaxed);
		}
		if (!Impl->Commands.Push(Command)) return false;
		Impl->WakeReceiver();
		return true;
	}

	bool FPaddleHost::SetState(int32 Slot, EPaddleState State, uint8 OwnScore, uint8 OtherScore)
	{
		if (Slot < 0 || Slot > 1 || !Impl->bRunning.load(std::memory_order_acquire) || static_cast<uint8>(State) > static_cast<uint8>(EPaddleState::Result))
		{
			return false;
		}
		FCommand Command;
		Command.Type = ECommandType::SetState;
		Command.Slot = Slot;
		Command.Session = GetSession(Slot);
		if (!Command.Session) return false;
		Command.State = State;
		Command.OwnScore = OwnScore;
		Command.OtherScore = OtherScore;
		return Impl->Commands.Push(Command);
	}

	bool FPaddleHost::DequeueMotion(int32 Slot, FPaddleMotionEvent& Out)
	{
		if (Slot < 0 || Slot > 1)
		{
			return false;
		}
		while (Impl->MotionQueues[Slot].Pop(Out))
		{
			if (Out.Session == GetSession(Slot)) return true;
		}
		return false;
	}

	bool FPaddleHost::DequeueButton(int32 Slot, FPaddleButtonEvent& Out)
	{
		if (Slot < 0 || Slot > 1)
		{
			return false;
		}
		while (Impl->ButtonQueues[Slot].Pop(Out))
		{
			if (Out.Session == GetSession(Slot)) return true;
		}
		return false;
	}

	bool FPaddleHost::DequeueLinkEvent(FPaddleLinkEvent& Out)
	{
		return Impl->LinkEvents.Pop(Out);
	}
}
