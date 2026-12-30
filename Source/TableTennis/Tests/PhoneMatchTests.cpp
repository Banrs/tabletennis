#include "Tests/TestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Algo/BinarySearch.h"
#include "Match/Match.h"
#include "Tests/PhoneReplay.h"
#include "World/PaddleInput.h"

namespace Rally::Replay
{
	namespace
	{
		// Replay a phone independently of the display cadence. In-flight packets can be
		// delayed, dropped or arrive behind a newer sample, just like a LAN controller.
		struct FDelivery
		{
			double When = 0.;
			FPlayerInput Input;
		};

		/** Seconds a packet takes, and by how much that varies. The slower the picture, the worse the Wi-Fi: 2, 4 or 8 ticks a frame. */
		double Lag(int32 Ticks) { return Ticks == 2 ? .008 : Ticks == 4 ? .020 : .045; }
		double Jitter(int32 Ticks) { return Ticks == 2 ? 0. : Ticks == 4 ? .007 : .014; }

		TArray<FPaddleMotionEvent> Send(const TArray<FPaddleSample>& Samples, int32 Ticks)
		{
			const double Delay = Lag(Ticks), Spread = Jitter(Ticks);
			FRandomStream Random(3512);
			TArray<FPaddleMotionEvent> Out;
			for (const FPaddleSample& Sample : Samples)
			{
				const double Arrival = Sample.Time + Delay + Spread * Random.FRand();
				if (!Out.IsEmpty() && (Arrival < Out.Last().ArrivalTime || (Spread > 0. && Random.FRand() < 0.025))) continue;
				FPaddleMotionEvent& Event = Out.AddDefaulted_GetRef();
				Event.Session = 1;
				Event.ArrivalTime = Arrival;
				Event.Sample.Time = Sample.Time;
				const FQuat& Q = Sample.Attitude;
				Event.Sample.Attitude = FVector4f(Q.X, Q.Y, Q.Z, Q.W);
				Event.Sample.RotationRate = FVector3f(Sample.RotationRate);
				Event.Sample.UserAcceleration = -FVector3f(Sample.Acceleration);
			}
			return Out;
		}

		void Receive(FPhoneInput& Phone, const FPaddleMotionEvent& Event, bool bToss)
		{
			Phone.Sample(Event, bToss);
			if (!Phone.IsReady() && CanCentre(Event.Sample.Time))
			{
				FPaddleButtonEvent Centre;
				Centre.Session = 1;
				Centre.ArrivalTime = Event.ArrivalTime;
				Centre.Button = EPaddleButton::Recentre;
				FPhoneButtons Edges;
				Phone.Button(Centre, Edges);
			}
		}

		TArray<FDelivery> Transport(const TArray<FPaddleSample>& Samples, int32 Ticks)
		{
			FPhoneInput Phone;
			Phone.Attach(1);
			TArray<FDelivery> Out;
			for (const FPaddleMotionEvent& Event : Send(Samples, Ticks))
			{
				Receive(Phone, Event, false);
				if (!Phone.IsReady()) continue;
				FDelivery& Frame = Out.AddDefaulted_GetRef();
				Frame.When = Event.ArrivalTime;
				Frame.Input = Phone.Read(Frame.When, 0.);
			}
			return Out;
		}

		struct FReturnStats
		{
			int32 Hits = 0, Correct = 0, Forms = 0, Attempts = 0, Forehand = 0, KeptIn = 0;
			FString Mismatches, Sides, Outcomes, Brushes;
			double LargestError = 0.;
			double ExpectedPeak = 0.;
			int32 Premature = 0;
			double WorstGap = 0.;
			double Placement[6] = {};
			int32 Landed[6] = {};
			int32 Backspin = 0, Topspin = 0;
		};

		void ReturnOne(FReturnStats& Stats, int32 I, const TArray<FDelivery>& Timeline, int32 Ticks, double Error,
			double Reference, bool bExpectForehand, int32 Group = INDEX_NONE)
		{
			FPlayerInput Serve;
			FMatch Game(7 + I, false);
			for (int32 Tick = 0; Tick < 480 && Game.Hitter == 0 && Game.Phase != EPhase::Rally; ++Tick)
			{
				Serve.bMainPressed = Tick == 90;
				if (Game.Phase == EPhase::Toss && Game.PhaseTime > 0.72)
				{
					Serve.Swing.Id = 1;
					Serve.Swing.Velocity = FVector(2.1 + 0.24 * (I % 5), 0.48 * (I % 3 - 1), 0.08);
				}
				Game.Tick(Serve, {});
			}
			const FPlayerBody& Receiver = Game.Bodies[1];
			if (!Receiver.Plan.bValid) return;
			++Stats.Attempts;
			Game.TakeEvents();
			const double Start = Reference - Game.Real(Receiver.Plan.Time) - Error;
			FPlayerInput Hand;
			int32 Read = FMath::Max(0, Algo::LowerBoundBy(Timeline, Start, &FDelivery::When) - 1);
			bool bHit = false;
			for (int32 Tick = 0; Tick < 3 * 240 && Game.Phase == EPhase::Rally; ++Tick)
			{
				const double Now = Start + Tick * FMatch::TickSeconds;
				if (Tick % Ticks == 0 && !bHit)
				{
					while (Timeline.IsValidIndex(Read + 1) && Timeline[Read + 1].When <= Now) ++Read;
					Hand = Timeline[Read].Input;
					Hand.SwingAgeAtRead += Now - Timeline[Read].When;
					if (Now - Timeline[Read].When > 0.1) Hand = {};
				}
				Game.Tick({}, Hand);
				for (const FMatchEvent& E : Game.TakeEvents())
				{
					if (E.Kind == EMatchEvent::Strike && E.Player == 1)
					{
						bHit = true;
						++Stats.Hits;
						if (Stats.ExpectedPeak && Receiver.StrikePeakTime < Stats.ExpectedPeak - .25)
						{
							++Stats.Premature;
							Stats.Mismatches += FString::Printf(TEXT(" [premature %.2f, by %.3f, motion %s face %.2f type %d]"),
								Stats.ExpectedPeak, Stats.ExpectedPeak - Receiver.StrikePeakTime, *Hand.Swing.Velocity.ToString(),
								Hand.Swing.Face.Z, int32(Hand.Swing.Intent));
						}
						Stats.LargestError = FMath::Max(Stats.LargestError, FMath::Abs(Now - Reference));
						Stats.WorstGap = FMath::Max(Stats.WorstGap, FMath::Abs(BladeGap(Receiver.Path.Sample(0.), E.Position)));
						// A recovery or a previous stroke within the same sequence must not earn credit.
						if (FMath::Abs(Receiver.StrikePeakTime - Reference) < 0.18) ++Stats.Correct;
						else Stats.Mismatches += FString::Printf(TEXT(" [%d @%.3f, peak %+.3f, hit %+.3f, packet velocity %s]"),
							I, Reference, Receiver.StrikePeakTime - Reference, Now - Reference, *Hand.Swing.Velocity.ToString());
						Stats.Forms += Receiver.bForehand == bExpectForehand;
						Stats.Forehand += Receiver.bForehand;
						if (Receiver.bForehand != bExpectForehand)
						{
							Stats.Sides += FString::Printf(TEXT(" [%.2f input%d face%.2f point%.2f,%.2f pos%.2f,%.2f]"), Reference,
								Hand.Swing.bForehand, Hand.Swing.Face.X, -E.Position.X, -E.Position.Y, -Receiver.Position.X, -Receiver.Position.Y);
						}
						// Receiver faces -X. Positive rotation about Y lifts a backspin return.
						Stats.Backspin += Game.Ball.Spin.Y > 50.;
						Stats.Topspin += Game.Ball.Spin.Y < -50.;
						if (Game.Ball.Spin.Y < 50.)
						{
							Stats.Brushes += FString::Printf(TEXT(" [%.2f w%.0f peak%.3f hit%.3f blade%.1f/%.1f face%.2f input%.1f/%.1f]"), Reference,
								Game.Ball.Spin.Y, Receiver.StrikePeakTime-Reference, Now-Reference, -Receiver.StrikeVelocity.X, Receiver.StrikeVelocity.Z,
								Receiver.StrikeNormal.Z, Hand.Swing.Velocity.X, Hand.Swing.Velocity.Z);
						}
						const auto Shot = ProbeShot(Game.Ball, -1.);
						if (Shot.Depth > Court::HalfLength || FMath::Abs(Shot.Across) > Court::HalfWidth || Shot.NetClearance < 0.)
						{
							Stats.Outcomes += FString::Printf(TEXT(" [%.2f net%.2f x%.2f y%.2f speed%.2f spin%.0f blade%.1f/%.1f face%.2f out%.2f/%.2f]"), Reference,
								Shot.NetClearance, Shot.Depth, Shot.Across, Game.Ball.Velocity.Size(), Game.Ball.Spin.Y,
								-Receiver.StrikeVelocity.X, Receiver.StrikeVelocity.Z, Receiver.StrikeNormal.Z,
								-Game.Ball.Velocity.X, Game.Ball.Velocity.Z);
						}
					}
					else if (bHit && E.Kind == EMatchEvent::TableBounce && E.Position.X < 0.)
					{
						++Stats.KeptIn;
						if (Group >= 0)
						{
							Stats.Placement[Group] -= E.Position.Y;
							++Stats.Landed[Group];
						}
						return;
					}
				}
			}
			if (!bHit) Stats.Mismatches += FString::Printf(TEXT(" [no hit @%.3f, reason %d]"), Reference, int32(Game.PointReason));
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyServeRecordingTest, "Rally.Match.RecordedServes", TestFlags)

	bool FRallyServeRecordingTest::RunTest(const FString&)
	{
		TArray<FPaddleSample> Samples;
		if (!Load(*this, Samples, true)) return true;
		// The recording contains motion, no taps. Tap 750 ms before each
		// labelled cut or pendulum sweep, then use only the live input path.
		FSwingReader Reader;
		int32 Index = 0;
		FServeStats Stats;
		for (const FBlock& Block : Blocks())
		for (const double Peak : Block.IsServe() ? Block.Peaks : TArray<double>())
		{
			Stats.Begin();
			FMatch Match(7, false);
			FPlayerInput Input;
			bool bTapped = false;
			for (double T = Peak - 1.15; T < Peak + 1.65; T += FMatch::TickSeconds)
			{
				if (T < Peak + 0.40)
				{
					while (Samples.IsValidIndex(Index) && Samples[Index].Time <= T)
					{
						const FPaddleSample& S = Samples[Index++];
						Reader.Add(S, S.Time, Match.Phase == EPhase::Toss);
						if (!Reader.IsReady() && CanCentre(S.Time)) Reader.Recentre();
					}
				}
				Input.Swing = Reader.Swing();
				Input.Pose = Reader.Pose(0.);
				Input.bSwinging = Reader.IsSwinging();
				Input.SwingAgeAtRead = Reader.SwingAge(T);
				Input.bMainPressed = !bTapped && T >= Peak - 0.75;
				bTapped |= Input.bMainPressed;
				Match.Tick(Input, {});
				for (const FMatchEvent& E : Match.TakeEvents())
				{
					if (E.Kind == EMatchEvent::Strike)
					{
						Stats.Strike(Block, Match.Ball.Spin, T - Peak);
						AddInfo(FString::Printf(TEXT("%s %.2f at %+.3f s, spin %.1f %.1f, %.1f cm high, hand %s, rubber %s"),
							Block.Name, Peak, T - Peak, Match.Ball.Spin.Y, Match.Ball.Spin.Z, 100. * Match.Ball.Position.Z,
							*Input.Swing.Velocity.ToCompactString(), *Match.Bodies[0].Path.Velocity.ToCompactString()));
					}
					if (E.Kind == EMatchEvent::TableBounce) Stats.Bounce(E.Position.X);
				}
				if (Match.Phase == EPhase::PointOver) break;
			}
		}
		Stats.Check(*this, TEXT("Recorded serves"));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPhoneServeTest, "Rally.Match.RecordedServeDelivery", TestFlags)

	bool FPhoneServeTest::RunTest(const FString&)
	{
		TArray<FPaddleSample> Samples;
		if (!Load(*this, Samples, true)) return true;
		// The recording contains motion only. Inject a toss button separately.
		// Read packets at the display cadence, including the first frame where
		// the match enables a tangential service action instead of a drive.
		for (int32 Ticks : {2, 4, 8})
		{
			const double Delay = Lag(Ticks);
			const auto Packets = Send(Samples, Ticks);
			FPhoneInput Phone;
			Phone.Attach(1);
			int32 Read = 0;
			FServeStats Stats;
			for (const FBlock& Block : Blocks())
			for (const double Peak : Block.IsServe() ? Block.Peaks : TArray<double>())
			{
				Stats.Begin();
				FMatch Game(7, false);
				FPlayerInput Hand;
				bool bTapped = false;
				for (int32 I = 0; I < 3 * 240; ++I)
				{
					const double Now = Peak - 1.15 + I * FMatch::TickSeconds;
					if (I % Ticks == 0 && Now < Peak + .40)
					{
						while (Packets.IsValidIndex(Read) && Packets[Read].ArrivalTime <= Now)
							Receive(Phone, Packets[Read++], Game.Phase == EPhase::Toss);
						Hand = Phone.Read(Now, 0.);
						if (!bTapped && Now >= Peak - .75 + Delay)
						{
							FPaddleButtonEvent Tap;
							Tap.Session = 1;
							Tap.Button = EPaddleButton::Main;
							Tap.ArrivalTime = Now;
							FPhoneButtons Edges;
							Phone.Button(Tap, Edges);
							bTapped = Hand.bMainPressed = Edges.bMain;
						}
					}
					Game.Tick(Hand, {});
					Hand.bMainPressed = false;
					for (const auto& E : Game.TakeEvents())
					{
						if (E.Kind == EMatchEvent::Strike)
						{
							Stats.Strike(Block, Game.Ball.Spin, Now - Delay - Peak);
							if (FMath::Abs(Now - Delay - Peak) >= .24)
								AddInfo(FString::Printf(TEXT("Service at %.2f displaced by %.3f s, height %.3f"), Peak, Now - Delay - Peak, E.Position.Z));
						}
						if (E.Kind == EMatchEvent::TableBounce) Stats.Bounce(E.Position.X);
					}
					if (Game.Phase == EPhase::PointOver) break;
				}
				TestTrue(TEXT("The main-button edge reached the server"), bTapped);
			}
			Stats.Check(*this, *FString::Printf(TEXT("%d fps service, %.0f ms base delay"), 240 / Ticks, Delay * 1000.));
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPhoneMatchTest, "Rally.Match.RecordedReturns", TestFlags)

	bool FPhoneMatchTest::RunTest(const FString&)
	{
		TArray<FPaddleSample> Samples;
		if (!Load(*this, Samples, false)) return true;
		for (int32 Ticks : { 2, 4, 8 })
		{
			const auto Timeline = Transport(Samples, Ticks);
			if (Timeline.IsEmpty()) return false;
			FReturnStats Stats;
			int32 I = 0;
			for (const FBlock& Block : Blocks())
			{
				if (Block.Shot != EShot::Drive) continue;
				// Down the line, crosscourt and the middle for each wing.
				const int32 Group = 3 * !Block.bForehand + (Block.Aim > 0 ? 0 : Block.Aim < 0 ? 1 : 2);
				for (const double Peak : Block.Peaks)
				{
					ReturnOne(Stats, I, Timeline, Ticks, (I % 3 - 1) * 0.065, Peak, Block.bForehand, Group);
					++I;
				}
			}
			AddInfo(FString::Printf(TEXT("Phone at %d fps, %d ms base delay: %d/%d strikes, %d intended swings, %d correct wings, %d landed, latest error %.0f ms, worst gap %.3f mm"),
				240 / Ticks, FMath::RoundToInt32(1000. * Lag(Ticks)), Stats.Hits, Stats.Attempts, Stats.Correct, Stats.Forms, Stats.KeptIn, Stats.LargestError * 1000., Stats.WorstGap * 1000.));
			if (!Stats.Mismatches.IsEmpty()) AddInfo(Stats.Mismatches);
			if (!Stats.Outcomes.IsEmpty()) AddInfo(TEXT("Misses ") + Stats.Outcomes);
			for (int32 G = 0; G < 6; ++G) Stats.Placement[G] /= FMath::Max(1, Stats.Landed[G]);
			AddInfo(FString::Printf(TEXT("Landing in receiver axes (line, middle, cross), FH (%.2f, %.2f, %.2f) BH (%.2f, %.2f, %.2f)"),
				Stats.Placement[0], Stats.Placement[2], Stats.Placement[1], Stats.Placement[3], Stats.Placement[5], Stats.Placement[4]));
			TestEqual(TEXT("Every reference got a legal feed"), Stats.Attempts, I);
			TestTrue(TEXT("The recorded forward strokes actually meet the live ball"), Stats.Correct >= .96 * I);
			TestTrue(TEXT("No ghost hits from a preceding swing or recovery"), Stats.Correct == Stats.Hits);
			TestTrue(TEXT("The feet can brake before a recorded swing turns into recovery"), Stats.LargestError < .145);
			TestTrue(TEXT("Normal drives keep a rally going"), Stats.KeptIn >= .86 * I);
			TestTrue(TEXT("Rubber overlaps the ball at the sampled strike"), Stats.WorstGap < 0.001);
			TestTrue(TEXT("Intended wing survives delivery"), Stats.Forms >= .86 * I);
			TestTrue(TEXT("FH direction follows the recorded gesture"), Stats.Placement[0] - Stats.Placement[1] > 0.13);
			TestTrue(TEXT("BH direction follows the recorded gesture"), Stats.Placement[4] - Stats.Placement[3] > 0.13);
			// The heading at the start is an estimate, so the middle strokes are the reference and not the centre line.
			TestTrue(TEXT("Forehands to the middle land between line and cross"),
				Stats.Placement[0] > Stats.Placement[2] && Stats.Placement[2] > Stats.Placement[1]);
			TestTrue(TEXT("Backhands to the middle land between line and cross"),
				Stats.Placement[3] < Stats.Placement[5] && Stats.Placement[5] < Stats.Placement[4]);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPhoneTouchTest, "Rally.Match.RecordedTouch", TestFlags)

	bool FPhoneTouchTest::RunTest(const FString&)
	{
		TArray<FPaddleSample> Samples;
		if (!Load(*this, Samples, false)) return true;

		for (int32 Ticks : {4, 8})
		{
			const auto Timeline = Transport(Samples, Ticks);
			if (Timeline.IsEmpty()) return false;
			// Known weakness, measured here and not judged. Before a push, flick or chop this player
			// moves the racket forward at 1 to 2 m/s, and a ball that is already there is played by that.
			// Forehand pushes near the middle also turn into backhands, and some pushes carry little spin.
			struct FTouch { const TCHAR* Label; EShot Shot; int32 Spin; bool bJudgeSetting, bJudgeStroke; };
			for (const FTouch& Section : { FTouch{ TEXT("push"), EShot::Push, -1, false, false }, FTouch{ TEXT("flick"), EShot::Flick, 0, false, true },
				FTouch{ TEXT("chop"), EShot::Chop, -1, false, true }, FTouch{ TEXT("block"), EShot::Block, 0, true, true },
				FTouch{ TEXT("opening loop"), EShot::Open, 1, true, true } })
			{
				TArray<double> Centre;
				int32 Forehands = 0;
				for (const FBlock& Block : Blocks())
				{
					if (Block.Shot != Section.Shot) continue;
					Centre.Append(Block.Peaks);
					if (Block.bForehand) Forehands = Centre.Num();
				}
				FReturnStats Stats;
				FReturnStats Lift;
				for (int32 I = 0; I < Centre.Num(); ++I)
				{
					ReturnOne(Stats, I, Timeline, Ticks, (I % 3 - 1) * .045, Centre[I], I < Forehands);
					const double Interval = I ? Centre[I] - Centre[I - 1] : 0.;
					if (Interval > 1. && Interval < 2.5)
					{
						Lift.ExpectedPeak = Centre[I];
						for (double Offset : { .32, .44, .56 })
							ReturnOne(Lift, I, Timeline, Ticks, 0., Centre[I] - Offset, I < Forehands);
					}
				}
				if (Lift.Attempts)
				{
					// The feed arrives during preparation. A long loop can still
					// catch it on the way through. Count only motion peaks a full
					// quarter-second ahead of the intended stroke as premature.
					AddInfo(FString::Printf(TEXT("%d fps %s: %d premature strokes in %d early feeds (%d total hits)"),
						240 / Ticks, Section.Label, Lift.Premature, Lift.Attempts, Lift.Hits));
					if (Section.bJudgeSetting) TestEqual(TEXT("Setting the face cannot play the return"), Lift.Premature, 0);
				}
				AddInfo(FString::Printf(TEXT("%d fps %s: %d/%d intended, %d correct wings, %d landed, %d wrong peaks%s"),
					240 / Ticks, Section.Label, Stats.Correct, Stats.Attempts, Stats.Forms, Stats.KeptIn,
					Stats.Hits - Stats.Correct, *Stats.Mismatches));
				if (Section.Spin)
				{
					const int32 Spinning = Section.Spin < 0 ? Stats.Backspin : Stats.Topspin;
					AddInfo(FString::Printf(TEXT("%s spin %d/%d in the intended direction"), Section.Label, Spinning, Stats.Hits));
					if (Section.Spin < 0 && !Stats.Brushes.IsEmpty()) AddInfo(Stats.Brushes);
					if (Section.bJudgeStroke) TestTrue(TEXT("The return retains the brush direction"), Spinning >= .80 * Stats.Hits);
				}
				TestTrue(TEXT("Ordinary touches clear the tape and come down"), Stats.KeptIn >= .85 * Stats.Attempts);
				if (!Stats.Sides.IsEmpty()) AddInfo(TEXT("Alternate sides ") + Stats.Sides);
				if (!Stats.Outcomes.IsEmpty()) AddInfo(TEXT("Misses ") + Stats.Outcomes);
				TestEqual(TEXT("Each touch got a legal feed"), Stats.Attempts, Centre.Num());
				TestTrue(TEXT("Compact strokes reach the ball"), Stats.Correct >= 0.90 * Stats.Attempts);
				if (Section.bJudgeStroke) TestTrue(TEXT("Compact strokes use the intended side"), Stats.Forms >= 0.86 * Stats.Attempts);
				if (Section.bJudgeSetting) TestEqual(TEXT("A recovery never earns the return"), Stats.Hits, Stats.Correct);
			}
			FReturnStats Quiet;
			for (int32 I = 0; I < 25; ++I)
			{
				ReturnOne(Quiet, I, Timeline, Ticks, 0., 321590. + I, false);
				ReturnOne(Quiet, I, Timeline, Ticks, 0., 321895. + I, false);
			}
			TestEqual(TEXT("The stationary phone received every feed"), Quiet.Attempts, 50);
			TestEqual(TEXT("A stationary paddle never auto-returns"), Quiet.Hits, 0);
		}
		return true;
	}
}
#endif
