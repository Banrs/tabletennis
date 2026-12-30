#include "Tests/TestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/SimulatedPerson.h"
#include "World/RallyCamera.h"
#include "World/RallyCrowd.h"

using namespace Rally;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyCameraTest, "Rally.View.Camera", TestFlags)
/** The camera drifts with its player, slowly, and never loses the ball, the opponent or the paddle while a point is on. Alone, and in each half of a shared screen. */
bool FRallyCameraTest::RunTest(const FString&)
{
	struct FView { const TCHAR* Name; int32 Player; double Aspect, Zoom; };
	const FView Screens[] = { { TEXT("whole screen"), 0, 16. / 10., 1. }, { TEXT("left half"), 0, 8. / 10., FRallyCamera::HalfScreen }, { TEXT("right half"), 1, 8. / 10., FRallyCamera::HalfScreen } };
	struct FSeen { int32 Frames = 0, BallLost = 0, OtherLost = 0, PaddleLost = 0; double Left = 0., Right = 0., Fastest = 0., Turning = 0., Jolt = 0.; };
	// One match can hold a rare run of high lobs, so judge three together.
	constexpr int32 Views = UE_ARRAY_COUNT(Screens), Games = 3;
	FSeen Seen[Views * Games];
	SideBySide(Views * Games, [&](int32 N)
	{
		const FView& Screen = Screens[N / Games];
		const int32 Game = N % Games;
		FSeen& S = Seen[N];
		const double Dir = FMatch::Direction(Screen.Player);
		constexpr int32 Every = 4;
		constexpr double Frame = Every * FMatch::TickSeconds;
		FMatch Match(21 + Game, Screen.Zoom == 1.);
		FSimulatedPerson People[2] = { { 8 + Game, 0.05, 5.6, 1.5 }, { 9 + Game, 0.05, 5.6, 1.5, 1 } };
		FRallyCamera Camera;
		Camera.Player = Screen.Player;
		Camera.Zoom = Screen.Zoom;
		Camera.Cut(Match);
		double LastRate = 0.;
		FVector LastEye = Camera.Eye;
		FRotator LastAim = (Camera.Look - Camera.Eye).Rotation();
		for (int32 I = 0; I < 240 * 300; ++I)
		{
			const FPlayerInput First = People[0].Step(Match);
			Match.Tick(First, People[1].Step(Match));
			Match.TakeEvents();
			if (I % Every) continue;
			Camera.Update(Match, Frame);
			const FRotator Aim = (Camera.Look - Camera.Eye).Rotation();
			const double Rate = FMath::RadiansToDegrees(Aim.Quaternion().AngularDistance(LastAim.Quaternion())) / Frame;
			const double Speed = FVector::Dist(Camera.Eye, LastEye) / Frame;
			LastEye = Camera.Eye;
			LastAim = Aim;
			if (Camera.JustCut() || Match.Phase != EPhase::Rally || I < 240) { LastRate = Rate; continue; }
			++S.Frames;
			S.Fastest = FMath::Max(S.Fastest, Speed);
			S.Turning = FMath::Max(S.Turning, Rate);
			S.Jolt = FMath::Max(S.Jolt, FMath::Abs(Rate - LastRate));
			LastRate = Rate;
			S.Left = FMath::Min(S.Left, Camera.Eye.Y);
			S.Right = FMath::Max(S.Right, Camera.Eye.Y);
			const double Wide = FMath::Tan(FMath::DegreesToRadians(0.5 * Camera.FieldOfView)), High = Wide / Screen.Aspect;
			const auto Inside = [&](double X, double Y, double Z)
			{
				const FVector V = Aim.UnrotateVector(FVector(X * Dir, Y * Dir, Z) - Camera.Eye);
				return V.X > 0. && FMath::Abs(V.Y) < Wide * V.X && FMath::Abs(V.Z) < High * V.X;
			};
			const FVector& Ball = Match.Ball.Position;
			S.BallLost += FMath::Abs(Ball.X) < 2.2 && FMath::Abs(Ball.Y) < 1.1 && !Inside(Ball.X, Ball.Y, Ball.Z);
			const FVector2D Other = Match.Bodies[1 - Screen.Player].Position, Own = Match.Bodies[Screen.Player].Position;
			S.OtherLost += FMath::Abs(Other.X) < 3. && !Inside(Other.X, Other.Y, 0.85);
			S.PaddleLost += FMath::Abs(Own.X) < 2.6 && !Inside(Own.X + .35 * Dir, Own.Y, 0.05);
		}
	});
	for (int32 View = 0; View < Views; ++View)
	{
		FSeen All;
		for (int32 Game = 0; Game < Games; ++Game)
		{
			const FSeen& S = Seen[Games * View + Game];
			All.Frames += S.Frames; All.BallLost += S.BallLost; All.OtherLost += S.OtherLost; All.PaddleLost += S.PaddleLost;
			All.Left = FMath::Min(All.Left, S.Left);
			All.Right = FMath::Max(All.Right, S.Right);
			All.Fastest = FMath::Max(All.Fastest, S.Fastest);
			All.Turning = FMath::Max(All.Turning, S.Turning);
			All.Jolt = FMath::Max(All.Jolt, S.Jolt);
		}
		AddInfo(FString::Printf(TEXT("%s: drifts from %.2f to %.2f m, at most %.2f m/s and %.0f degrees a second, changing by %.1f a frame. Out of the picture: ball %.1f%%, opponent %.1f%%, paddle %.1f%%"),
			Screens[View].Name, All.Left, All.Right, All.Fastest, All.Turning, All.Jolt, 100. * All.BallLost / All.Frames, 100. * All.OtherLost / All.Frames, 100. * All.PaddleLost / All.Frames));
		TestTrue(TEXT("it moves with its player"), All.Right - All.Left > .25);
		TestTrue(TEXT("it drifts and never chases"), All.Fastest < 1.6 && All.Turning < 24.);
		TestTrue(TEXT("it never jerks"), All.Jolt < 3.);
		TestTrue(TEXT("the ball stays in the picture"), All.BallLost < 0.015 * All.Frames);
		TestTrue(TEXT("the opponent stays in the picture"), All.OtherLost < 0.02 * All.Frames);
		TestTrue(TEXT("the player sees their own paddle"), All.PaddleLost < 0.03 * All.Frames);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyLobViewTest, "Rally.View.Lob", TestFlags)
bool FRallyLobViewTest::RunTest(const FString&)
{
	double Highest = 0., Edge = 0.;
	FString Worst;
	for (int32 Steps : { 2, 4, 8 })
	for (double Zoom : { 1., FRallyCamera::HalfScreen })
	for (double Direction : { 1., -1. })
	for (double Up : { 5.9, 7., 7.6 })
	{
		FMatch Match(42, false);
		Match.Phase = EPhase::Rally;
		Match.Ball = { FVector(-1.65 * Direction, .38, .22), FVector::ZeroVector, FVector(0., 70. * Direction, 0.) };
		FRallyCamera Camera;
		Camera.Zoom = Zoom;
		Camera.Cut(Match);
		Match.Ball.Velocity = FVector(3.3 * Direction, -.2, Up);
		const double Aspect = Zoom == 1. ? 1.6 : .8;
		for (int32 I = 0; I < 720; ++I)
		{
			Fly(Match.Ball, Match.BallSeconds(FMatch::TickSeconds));
			if (Match.Ball.Position.Z < Court::BallRadius || FMath::Abs(Match.Ball.Position.X) > 2.4) break;
			if ((I + 1) % Steps != 0) continue;
			Camera.Update(Match, Steps * FMatch::TickSeconds);
			const FVector V = (Camera.Look - Camera.Eye).Rotation().UnrotateVector(Match.Ball.Position - Camera.Eye);
			const double Half = V.X * FMath::Tan(FMath::DegreesToRadians(.5 * Camera.FieldOfView)) / Aspect;
			Highest = FMath::Max(Highest, Match.Ball.Position.Z);
			if ((FMath::Abs(V.Z) + .03) / Half > Edge)
			{
				Edge = (FMath::Abs(V.Z) + .03) / Half;
				Worst = FString::Printf(TEXT("zoom %.2f, direction %.0f, up %.1f, %.2f s in, ball %s, %s edge"), Zoom, Direction, Up, I / 240.,
					*Match.Ball.Position.ToCompactString(), V.Z > 0. ? TEXT("top") : TEXT("bottom"));
			}
		}
	}
	AddInfo(FString::Printf(TEXT("Lobs up to %.2f m above the net base use %.1f%% of the vertical half-frame. Tightest: %s"), Highest, Edge * 100., *Worst));
	TestTrue(TEXT("Full and split views keep the entire lob in frame"), Edge < .99 && Highest > 2.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyServeViewTest, "Rally.View.Serve", TestFlags)
bool FRallyServeViewTest::RunTest(const FString&)
{
	for (double Zoom : {1., FRallyCamera::HalfScreen})
	{
		for (int32 P : {0, 1})
		{
			FMatch Game(31, false);
			Game.Server = P;
			FRallyCamera Camera;
			Camera.Player = P;
			Camera.Zoom = Zoom;
			Camera.Cut(Game);
			const double Dir = FMatch::Direction(P);
			double Least = 100.;
			int32 Frames = 0;
			for (int32 I = 0; I < 240 * 4; ++I)
			{
				FPlayerInput Inputs[2];
				Inputs[P].bMainPressed = I == 300;
				Game.Tick(Inputs[0], Inputs[1]);
				if (I % 4) continue;
				Camera.Update(Game, 1. / 60.);
				if (Game.Phase != EPhase::Toss) continue;
				const FRotator Aim = (Camera.Look - Camera.Eye).Rotation();
				const FVector Ball = Aim.UnrotateVector(Game.Ball.Position * FVector(Dir, Dir, 1.) - Camera.Eye);
				const FVector Post = Aim.UnrotateVector(FVector(0., -Court::NetHalfWidth, Court::NetHeight) - Camera.Eye);
				const double Width = FMath::Abs(Ball.Y - Ball.X * Post.Y / Post.X);
				Least = FMath::Min(Least, Width / (2. * Court::BallRadius));
				++Frames;
			}
			AddInfo(FString::Printf(TEXT("P%d %.2fx: %.1f ball widths to post"), P + 1, Zoom, Least));
			TestTrue(TEXT("Toss clears the near post in the serving player's view"), Frames > 35 && Least > 1.25);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRallyCrowdTest, "Rally.View.Crowd", TestFlags)
/** The guests clap for every point, get up only for the good ones, and are quiet from the toss until the point ends. */
bool FRallyCrowdTest::RunTest(const FString&)
{
	FMatch Match(21, true);
	FSimulatedPerson Person{ 8, 0.05, 5.6, 1.5 };
	FCrowd Guests;
	int32 Points = 0, Cheers = 0, Claps = 0;
	double Calm = 1., Wild = 0.;
	for (int32 I = 0; I < 240 * 420 && Match.Phase != EPhase::GameOver; ++I)
	{
		Match.Tick(Person.Step(Match), {});
		for (const FMatchEvent& Event : Match.TakeEvents())
		{
			const FCrowd::ESound Sound = Guests.Hear(Match, Event);
			if (Event.Kind != EMatchEvent::Point) continue;
			++Points;
			const FHighlight Point = FHighlight::From(Match);
			TestTrue(TEXT("Thrill stays between 0 and 1"), Point.Thrill >= 0. && Point.Thrill <= 1.);
			TestTrue(TEXT("Every point is heard"), Sound == FCrowd::ESound::Clap || Sound == FCrowd::ESound::Cheer);
			TestTrue(TEXT("A long rally is always special"), Match.RallyLength < FHighlight::Long || Point.Kind != EHighlight::None);
			(Sound == FCrowd::ESound::Cheer ? Cheers : Claps)++;
			(Sound == FCrowd::ESound::Cheer ? Wild : Calm) = Sound == FCrowd::ESound::Cheer ? FMath::Max(Wild, Point.Thrill) : FMath::Min(Calm, Point.Thrill);
		}
		Guests.Update(Match, FMatch::TickSeconds);
		const bool bLive = Match.Phase == EPhase::Rally && Match.PhaseTime > .6 && Match.RallyLength > 1;
		if (bLive && (Guests.Clapping > .35 || Guests.Cheering > .2)) { AddError(TEXT("They clapped through a rally")); return false; }
	}
	TestTrue(TEXT("Most of a game was played"), Points >= 7);
	TestTrue(TEXT("Some points are ordinary"), Claps > 0);
	AddInfo(FString::Printf(TEXT("%d points, %d cheers, thrill %.2f to %.2f"), Points, Cheers, Calm, Wild));
	return true;
}

#endif
