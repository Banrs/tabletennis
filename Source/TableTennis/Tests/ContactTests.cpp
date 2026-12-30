#include "Tests/TestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/SimulatedPerson.h"
#include "World/FlightTrail.h"

using namespace Rally;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyBallTest, "Rally.Match.BallNeverWaits", TestFlags)
/** In a rally the ball goes exactly where the physics alone would take it, in every step and at one pace, and every swing meets it where the bat was sent. */
bool FRallyBallTest::RunTest(const FString&)
{
	FMatch Match(17);
	FSimulatedPerson Person(17, 0.08, 4.6, 0.9);
	double Worst = 0., Aim[2] = {}, Shortest = 1.;
	int32 Steps = 0, Hits = 0, BodyHits = 0, SwingLost = 0;
	double Gained = -100.;
	for (int32 I = 0; I < 240 * 600; ++I)
	{
		const FBallState Start = Match.Ball;
		FBallState Free = Start;
		// One flight keeps one pace. A hit starts the next at its own.
		const double Step = FMatch::TickSeconds / Match.Real(1.), Pace = Match.Real(1.);
		const double Speed = Free.Velocity.Size();
		const bool bRally = Match.Phase == EPhase::Rally;
		const FMeeting Meetings[2] = { Match.Bodies[0].Meeting, Match.Bodies[1].Meeting };
		Match.Tick(Person.Step(Match), {});
		bool bBody = false;
		int32 Striker = INDEX_NONE;
		for (const FMatchEvent& E : Match.TakeEvents())
		{
			if (E.Kind == EMatchEvent::Body)
			{
				// A player in the way is physics too, and can only take speed from the ball beyond what their own walking gives it.
				bBody = true;
				++BodyHits;
				SwingLost += Meetings[E.Player].bValid && !Meetings[E.Player].bFreeSwing;
				Gained = FMath::Max(Gained, Match.Ball.Velocity.Size() - Speed - 1.4 * Match.Real(Match.Bodies[E.Player].Velocity.Size()));
			}
			if (E.Kind != EMatchEvent::Strike) continue;
			Striker = E.Player;
			if (!Meetings[E.Player].bValid) continue;
			++Hits;
			if (FVector::Distance(Meetings[E.Player].Position, E.Position) > 0.001)
			{
				const FPlayerBody& Body = Match.Bodies[E.Player];
				AddInfo(FString::Printf(TEXT("Unexpected contact tick %d player %d %+6.2f ms to go, target %s, actual %s, blade %s, face %s, body %s"),
					I, E.Player, 1000. * Meetings[E.Player].In, *Meetings[E.Player].Position.ToString(), *E.Position.ToString(),
					*Body.Path.Contact.Centre.ToString(), *Body.Path.Contact.Face(Body.bForehand).ToString(), *Body.Position.ToString()));
			}
			Aim[E.Player] = FMath::Max(Aim[E.Player], FVector::Dist(Meetings[E.Player].Position, E.Position));
		}
		if (!bRally || Match.Phase == EPhase::Serve) continue;
		++Steps;
		if (Speed < .2 && Speed < Shortest)
			AddInfo(FString::Printf(TEXT("Slow flight at %d, ball %s v %s after %d"), I,
				*Start.Position.ToString(), *Start.Velocity.ToString(), int32(Match.Bodies[Match.Hitter].Stroke)));
		Shortest = FMath::Min(Shortest, Speed);
		FBallContacts Bounces;
		Advance(Free, Step, &Bounces);
		if (Striker != INDEX_NONE)
		{
			// Independently follow both parts of a tick that includes a strike.
			// The ball must stay on the incoming chord right up to first touch.
			const FPlayerBody& Body = Match.Bodies[Striker];
			const double Left = Body.SinceStrike / Pace;
			if (!TestTrue(TEXT("Strike inside this tick"), Left >= 0. && Left <= Step + 1.e-10)) break;
			// A ball can bounce in the same tick, on either side of the hit. Stay on the part of the flight that was struck.
			FBallState From = Start;
			double Begin = 0., End = Step;
			for (const FBallContact& Bounce : Bounces)
			{
				if (Bounce.Time > Step - Left)
				{
					Free = Bounce.Before();
					End = Bounce.Time;
					break;
				}
				From = Bounce.After();
				Begin = Bounce.Time;
			}
			const double T = (Step - Left - Begin) / (End - Begin);
			Free = { FMath::Lerp(From.Position, Free.Position, T), FMath::Lerp(From.Velocity, Free.Velocity, T),
				FMath::Lerp(From.Spin, Free.Spin, T) };
			Worst = FMath::Max(Worst, FVector::Dist(Free.Position, Body.StrikePoint));
			if (!TestTrue(TEXT("Ball actually closed on rubber"), StrikeWithRubber(Free, Body.StrikeNormal, Body.StrikeVelocity))) break;
			FAssistTuning Help;
			Help.ContactError = Body.StrikeError;
			Free = AssistShot(Free, FMatch::Direction(Striker), Help);
			Advance(Free, Left);
		}
		if (!bBody) Worst = FMath::Max(Worst, FVector::Dist(Free.Position, Match.Ball.Position));
	}
	AddInfo(FString::Printf(TEXT("%d steps of rallies: slowest ball %.2f m/s, at most %.4f mm from where physics puts it. %d hits, at most %.2f and %.2f mm from where the bat was sent"), Steps, Shortest, 1000. * Worst, Hits, 1000. * Aim[0], 1000. * Aim[1]));
	AddInfo(FString::Printf(TEXT("%d balls ran into a player, %d of them while a good swing was on its way"), BodyHits, SwingLost));
	TestTrue(TEXT("a body never speeds the ball up"), Gained < 0.05);
	TestTrue(TEXT("the body does not get in the way of a swing"), SwingLost * 100 <= Hits);
	TestTrue(TEXT("the ball never stops in a rally"), Shortest > 0.2);
	TestTrue(TEXT("nothing but physics moves it"), Worst < 1e-6);
	TestTrue(TEXT("the bat is sent to where the ball will be"), Hits > 200 && Aim[0] < 0.001 && Aim[1] < 0.001);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyFreeContactTest, "Rally.Match.FreeSwingContact", TestFlags)
bool FRallyFreeContactTest::RunTest(const FString&)
{
	struct FCount
	{
		int32 Free = 0, Caught = 0, Strikes = 0, PastRubber = 0, PartialTicks = 0, Hurried = 0;
		double WorstFree = 0., WorstAssisted = 0., WorstContact = 0., WorstFace = 0., WorstDraw = 0., WorstTime = 0.;
		bool bOrdered = true;
	};
	// The usual 130 ms timing spread rarely leaves the full playable arc.
	// Also try genuinely early and late hands and check the very same
	// rubber and display errors, including the unassisted swings.
	const double Spreads[] = { .13, .26 };
	const int32 Seeds[] = { 5, 13, 19, 35, 145 };
	constexpr int32 Hands = UE_ARRAY_COUNT(Spreads), Games = UE_ARRAY_COUNT(Seeds);
	FCount Counts[Hands * Games];
	SideBySide(Hands * Games, [&](int32 M)
	{
		const int32 Seed = Seeds[M % Games];
		const double TimingSpread = Spreads[M / Games];
		FCount& N = Counts[M];
		FMatch Match(Seed);
		FSimulatedPerson Player(73 + Seed, TimingSpread, 4.6, 1.3);
		FBallFrame Frame;
		int32 LastId[2] = {};
		for (int32 I = 0; I < 240 * 300; ++I)
		{
			const double Step = Match.BallSeconds(FMatch::TickSeconds), Pace = Match.Real(1.);
			const FMeeting Before[2] = { Match.Bodies[0].Meeting, Match.Bodies[1].Meeting };
			for (int32 P : {0, 1})
			{
				if (Before[P].bValid && Before[P].bFreeSwing && Before[P].Id != LastId[P])
				{
					LastId[P] = Before[P].Id;
					++N.Free;
				}
			}
			Frame.Begin(Match.Ball, FQuat::Identity, Step);
			Match.Tick(Player.Step(Match), {});
			const TArray<FMatchEvent> Events = Match.TakeEvents();
			double LastTime = 0.;
			for (const FMatchEvent& E : Events)
			{
				if (E.FlightTime < 0.) continue;
				if (!(LastTime <= E.FlightTime && E.FlightTime <= Step + 1.e-10))
				{
					N.bOrdered = false;
					return;
				}
				LastTime = E.FlightTime;
				Frame.Impact(E.FlightTime, E.Position, E.SpinAfter);
			}
			for (const FMatchEvent& E : Events)
			{
				if (E.Kind == EMatchEvent::Strike && Before[E.Player].bValid && Before[E.Player].In > 1.5 * FMatch::TickSeconds) ++N.Hurried;
				if (E.Kind == EMatchEvent::Contact)
				{
					const FPlayerBody& Body = Match.Bodies[E.Player];
					const double Error = FVector::Dist(E.Position + Court::BallRadius * Body.StrikeNormal, Body.StrikePoint);
					N.WorstContact = FMath::Max(N.WorstContact, Error);
					N.PastRubber += Error > .001;
					N.PartialTicks += Body.SinceStrike > 0. && Body.SinceStrike < FMatch::TickSeconds;
					N.WorstFace = FMath::Max(N.WorstFace, FMath::Abs(BladeGap(Body.Path.Sample(0.), Body.StrikePoint)));
				}
				if (E.Kind == EMatchEvent::Strike || E.Kind == EMatchEvent::TableBounce)
				{
					FVector Display;
					FQuat Turn;
					Frame.Sample(E.FlightTime / Step, Match.Ball.Position, Display, Turn);
					N.WorstDraw = FMath::Max(N.WorstDraw, FVector::Dist(Display, E.Position));
					if (E.Kind == EMatchEvent::Strike)
						N.WorstTime = FMath::Max(N.WorstTime, FMath::Abs(E.FlightTime + Match.Bodies[E.Player].SinceStrike / Pace - Step));
				}
				// A swing can change its mind on the very last tick. Judge the ones that were due.
				if (E.Kind != EMatchEvent::Strike || !Before[E.Player].bValid || Before[E.Player].In > 1.5 * FMatch::TickSeconds) continue;
				const FMeeting& Aim = Before[E.Player];
				++N.Strikes;
				N.Caught += Aim.bFreeSwing;
				const double Error = FVector::Dist(Aim.Position, E.Position);
				double& Worst = Aim.bFreeSwing ? N.WorstFree : N.WorstAssisted;
				Worst = FMath::Max(Error, Worst);
			}
		}
	});
	FCount All;
	for (const FCount& N : Counts)
	{
		All.Free += N.Free; All.Caught += N.Caught; All.Strikes += N.Strikes;
		All.PastRubber += N.PastRubber; All.PartialTicks += N.PartialTicks; All.Hurried += N.Hurried;
		All.WorstFree = FMath::Max(All.WorstFree, N.WorstFree);
		All.WorstAssisted = FMath::Max(All.WorstAssisted, N.WorstAssisted);
		All.WorstContact = FMath::Max(All.WorstContact, N.WorstContact);
		All.WorstFace = FMath::Max(All.WorstFace, N.WorstFace);
		All.WorstDraw = FMath::Max(All.WorstDraw, N.WorstDraw);
		All.WorstTime = FMath::Max(All.WorstTime, N.WorstTime);
		TestTrue(TEXT("Surface and blade contacts are in order within a single physics step"), N.bOrdered);
	}
	AddInfo(FString::Printf(TEXT("%d hits. %d of %d unassisted attempts connected. Prediction error %.3f mm free, %.3f mm assisted."),
		All.Strikes, All.Caught, All.Free, All.WorstFree * 1000., All.WorstAssisted * 1000.));
	AddInfo(FString::Printf(TEXT("Ball centre at first rubber contact: maximum error %.3f mm, %d off by over 1 mm."),
		All.WorstContact * 1000., All.PastRubber));
	AddInfo(FString::Printf(TEXT("%d contacts between ticks. Maximum separation from the displayed stroke path %.3f mm."),
		All.PartialTicks, All.WorstFace * 1000.));
	TestTrue(TEXT("Exercise split flight steps"), All.PartialTicks > 0);
	TestTrue(TEXT("The visible ball follows each reversal to the surface"), All.WorstDraw < .0001);
	TestTrue(TEXT("The animation and outgoing flight share the impact clock"), All.WorstTime < 1.e-9);
	TestTrue(TEXT("Strike originates one ball radius from the contact patch"), All.WorstContact < .001);
	TestTrue(TEXT("Animation and collision use the same moment"), All.WorstFace < .001);
	AddInfo(FString::Printf(TEXT("%d hits came forward on their last tick"), All.Hurried));
	TestTrue(TEXT("Exercise plenty of hits"), All.Strikes > 1000);
	TestTrue(TEXT("A hit almost never arrives without warning"), All.Hurried * 50 < All.Strikes);
	TestTrue(TEXT("Contact tick prediction within a millimetre"), FMath::Max(All.WorstFree, All.WorstAssisted) < .001);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyCrossoverTest, "Rally.Match.Crossovers", TestFlags)
bool FRallyCrossoverTest::RunTest(const FString&)
{
	// At both ends, prepare on the wrong rubber, then roll over into the
	// opposite stroke just as the swing begins. Include a delayed first sample.
	for (const double Speed : { 0.62, 1. })
	{
		FMatchTuning Tuning;
		Tuning.BallTimeScale = Speed;
		FMatch Match(9, false, Tuning);
		FPlayerInput Pad[2];
		int32 Attempts[2] = {}, Hits[2] = {}, Backhands[2] = {};
		int32 Id[2] = {};
		bool bStarted[2] = {};
		for (int32 Frame = 0; Frame < 240 * 240; ++Frame)
		{
			for (int32 P = 0; P < 2; ++P)
			{
				FPlayerInput& Input = Pad[P];
				const FPlayerBody& Body = Match.Bodies[P];
				Input.bMainPressed = Match.Phase == EPhase::Serve || Match.Phase == EPhase::GameOver;
				const bool bServe = Match.Phase == EPhase::Toss && Match.Server == P;
				const bool bReturn = Match.Phase == EPhase::Rally && Match.Hitter != P && Body.Plan.bValid;
				if (!bServe && !bReturn) { bStarted[P] = false; continue; }
				if (bStarted[P]) continue;
				const bool bForehand = bServe || Attempts[P] % 2 == 0;
				Input.Pose.Face.X = bForehand ? -1. : 1.;
				if (bServe ? Match.PhaseTime < 0.56 : Match.Real(Body.Plan.Time) > 0.105) continue;
				bStarted[P] = true;
				Input.Pose.Face.X *= -1.;
				Input.Swing = {};
				Input.Swing.Id = ++Id[P];
				Input.Swing.bFinished = true;
				Input.SwingAgeAtRead = 0.025;
				Input.Swing.bForehand = bForehand;
				Input.Swing.Face = Input.Pose.Face;
				Input.Swing.Velocity = FVector(2.6, (Attempts[P] % 4 < 2 ? 0.52 : -0.52), 0.65);
				Attempts[P] += bReturn;
			}
			Match.Tick(Pad[0], Pad[1]);
			for (const FMatchEvent& E : Match.TakeEvents())
			{
				if (E.Kind != EMatchEvent::Strike || Match.RallyLength == 1) continue;
				++Hits[E.Player];
				Backhands[E.Player] += !Match.Bodies[E.Player].bForehand;
			}
		}
		for (int32 P = 0; P < 2; ++P)
		{
			AddInfo(FString::Printf(TEXT("Speed %.2f, end %d, crossovers %d/%d, %d backhands"), Speed, P, Hits[P], Attempts[P], Backhands[P]));
			TestTrue(TEXT("Timed changes of side register"), Attempts[P] > 45 && Hits[P] >= 0.94 * Attempts[P] && Hits[P] <= Attempts[P]);
			// Keep the quarter boundaries exact even when the number of shots is odd.
			TestTrue(TEXT("Both wings actually played"), 4 * Backhands[P] > Hits[P] && 4 * Backhands[P] < 3 * Hits[P]);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyReloadTest, "Rally.Match.PullbackAndReturn", TestFlags)
bool FRallyReloadTest::RunTest(const FString&)
{
	FMatch Match(7, false);
	FPlayerInput Server, Receiver;
	Receiver.Pose.bTracked = true;
	bool bBooked = false, bReleased = false, bReplaced = false;
	for (int32 Tick = 0; Tick < 240 * 5; ++Tick)
	{
		Server.bMainPressed = Tick == 90;
		if (Match.Phase == EPhase::Toss && Match.PhaseTime > 0.6)
		{
			Server.Swing.Id = 1;
			Server.Swing.Velocity = FVector(2.3, 0., 0.);
		}
		const FPlayerBody& Body = Match.Bodies[1];
		if (Body.Plan.bValid)
		{
			const double Until = Match.Real(Body.Plan.Time);
			if (Receiver.Swing.Id == 0 && Until < 0.30)
			{
				Receiver.Swing.Id = 1;
				Receiver.bSwinging = true;
				Receiver.Swing.Velocity = FVector(0.83, 0., 0.);
			}
			if (Until < 0.25 && Receiver.Swing.Id == 1)
			{
				Receiver.bSwinging = false;
				Receiver.Swing.bWithdrawn = true;
			}
			if (Until < 0.12 && Receiver.Swing.Id == 1)
			{
				Receiver.Swing = {};
				Receiver.Swing.Id = 2;
				Receiver.bSwinging = true;
				Receiver.Swing.bForehand = false;
				Receiver.Swing.Velocity = FVector(5., 0., 1.);
				// Fastest as it gets there. A swing that is already over would meet the ball with less.
				Receiver.Swing.PeakTime = Receiver.Swing.SampleTime = .10;
			}
		}
		Match.Tick(Server, Receiver);
		if (Receiver.Swing.Id == 1)
		{
			bBooked |= Body.Meeting.bValid;
			bReleased |= bBooked && Receiver.Swing.bWithdrawn && !Body.Meeting.bValid;
		}
		if (Match.RallyLength == 2)
		{
			bReplaced = Receiver.Swing.Id == 2 && Body.StrikeVelocity.Size() > 4.;
			break;
		}
	}
	TestTrue(TEXT("A pullback frees the booked intercept"), bBooked && bReleased);
	TestTrue(TEXT("Only the new forward stroke hits"), bReplaced);
	return true;
}

#endif
