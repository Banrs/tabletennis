#include "World/RallyHud.h"

#include "HAL/IConsoleManager.h"
#include "World/RallyCourt.h"
#include "World/RallyCrowd.h"
#include "World/RallyStyle.h"
#include "World/StrokeTiming.h"

#define LOCTEXT_NAMESPACE "RallyHud"

using namespace Rally;
using namespace Rally::UI;

namespace
{
	TAutoConsoleVariable<int32> CVarReturnCue(TEXT("Rally.ReturnCue"), 1, TEXT("Return timing cue. 0 off, 1 first two points, 2 always."));

	FString Athlete(int32 Index)
	{
		return (Index == 0 ? LOCTEXT("Near", "Noa") : LOCTEXT("Far", "Teo")).ToString();
	}

	FText Reason(const FMatch& Game)
	{
		const FText Player = FText::FromString(Athlete(1 - Game.PointWinner));
		switch (Game.PointReason)
		{
		case EPointReason::Unreturned: return LOCTEXT("Unreturned", "No return");
		case EPointReason::Missed: return FText::Format(LOCTEXT("Miss", "{0} missed"), Player);
		case EPointReason::Early: return FText::Format(LOCTEXT("Early", "{0} swung early"), Player);
		case EPointReason::Late: return FText::Format(LOCTEXT("Late", "{0} swung late"), Player);
		case EPointReason::Body: return FText::Format(LOCTEXT("Body", "Ball hit {0}"), Player);
		case EPointReason::DoubleBounce: return LOCTEXT("DoubleBounce", "Two bounces");
		case EPointReason::SpinBack: return LOCTEXT("SpinBack", "Spun back over the net");
		case EPointReason::Obstruction: return LOCTEXT("Obstruction", "Blocked before the bounce");
		case EPointReason::Net: return FText::Format(LOCTEXT("Net", "{0} hit the net"), Player);
		case EPointReason::Short: return FText::Format(LOCTEXT("Short", "{0} fell short"), Player);
		case EPointReason::Long: return FText::Format(LOCTEXT("Long", "{0} hit long"), Player);
		case EPointReason::Wide: return FText::Format(LOCTEXT("Wide", "{0} hit wide"), Player);
		case EPointReason::ServiceFault: return LOCTEXT("ServiceFault", "Service fault");
		default: return {};
		}
	}

	FText Landed(EStroke Stroke)
	{
		switch (Stroke)
		{
		case EStroke::Loop:  return LOCTEXT("LoopIn", "Loop landed");
		case EStroke::Drive: return LOCTEXT("DriveIn", "Drive landed");
		case EStroke::Block: return LOCTEXT("BlockIn", "Block landed");
		case EStroke::Push:  return LOCTEXT("PushIn", "Push landed");
		case EStroke::Chop:  return LOCTEXT("ChopIn", "Chop landed");
		case EStroke::Flick: return LOCTEXT("FlickIn", "Flick landed");
		case EStroke::Lob:   return LOCTEXT("LobIn", "Lob landed");
		case EStroke::Smash: return LOCTEXT("SmashIn", "Smash landed");
		default: return LOCTEXT("Landed", "Return in");
		}
	}

	float Rise(double T, float Duration)
	{
		return float(FMath::Sin(UE_DOUBLE_PI * FMath::Clamp(T / Duration, 0., 1.)));
	}

	void ReturnCue(FCourtCanvas& C, const FMatch& Game, int32 Player, bool bKeyboard)
	{
		const int32 Setting = CVarReturnCue.GetValueOnGameThread();
		if (!Setting || (Setting == 1 && !Game.Practising() && Game.Score[0] + Game.Score[1] >= 2) ||
			Game.HasLet() || Game.Hitter == Player) return;
		const FPlayerBody& Receiver = Game.Bodies[Player];
		if (!Receiver.Plan.bValid) return;
		// Work in real seconds, including on the faster setting. Close the
		// brackets a stroke ahead of contact so there is time to accelerate.
		const double Until = Game.Real(Receiver.Plan.Time);
		const bool bCut = Receiver.Plan.bUnderspin && Receiver.Plan.bLeavesTable;
		// Let GET LOW appear as the knees load. The gold cue still marks
		// the same playable window for keyboard and phone.
		const double ReadyLead = bCut ? .84 : Receiver.Plan.Position.Z > .40 ? .72 : .62;
		const float Visibility = float(FMath::SmoothStep(-.04, .05, Until) *
			(1. - FMath::SmoothStep(ReadyLead - .12, ReadyLead, Until)));
		if (Visibility <= 0.f) return;
		const float X = C.W * .5f, Y = C.H - 36.f;
		const float Approach = float(FMath::SmoothStep(.205, ReadyLead - .03, Until));
		const bool bNow = Until <= FStrokeTiming::CueLead;
		const FLinearColor Accent = bNow ? Gold : Paper;
		const float Gap = 59.f + 34.f * Approach;
		C.Box(X - 114.f, Y - 19.f, 228.f, 38.f, Fade(Navy, Visibility * .87f), 2.f, -.12f);
		for (float Side : {-1.f, 1.f})
		{
			const float End = X + Gap * Side;
			C.Line({{End + Side * 7.f, Y - 8.f}, {End, Y}, {End + Side * 7.f, Y + 8.f}}, Fade(Accent, Visibility), 2.5f);
		}
		const FText Key = Receiver.Plan.Position.Z > .40 ? LOCTEXT("HitHigh", "J  SMASH") :
			bCut ? LOCTEXT("HitLoop", "I  LOOP") :
			FMath::Abs(Receiver.Plan.Position.X) < Court::HalfLength - .09 ? LOCTEXT("HitFlick", "F  FLICK") : LOCTEXT("Drive", "UP");
		const FText Swing = bCut ? LOCTEXT("Lift", "BRUSH UP") : LOCTEXT("Swing", "SWING");
		const FText Ready = bCut ? LOCTEXT("Lower", "GET LOW") : LOCTEXT("Ready", "READY");
		const FText Word = bNow ? (bKeyboard ? Key : Swing) : Ready;
		C.Label(Word.ToString(), X, Y, 13.f, Fade(Accent, Visibility), TEXT("BlackItalic"), .5f, 60, 105.f);
	}
}

void URallyHud::Watch(ARallyCourt* InCourt, int32 InPlayer)
{
	Court = InCourt;
	Player = InPlayer;
	SetVisibility(ESlateVisibility::HitTestInvisible);
	SetIsEnabled(true);
	ForceVolatile(true);
}

int32 URallyHud::NativePaint(const FPaintArgs& Args, const FGeometry& Bounds, const FSlateRect& Clip,
	FSlateWindowElementList& List, int32 Layer, const FWidgetStyle& Style, bool bEnabled) const
{
	Layer = Super::NativePaint(Args, Bounds, Clip, List, Layer, Style, bEnabled);
	if (!Court.IsValid() || Court->IsDemo() || Court->IsMenuOpen() || !Court->GetMatch()) return Layer;
	const bool bSplit = Court->IsTwoPlayers() && Player != Everyone;
	FCourtCanvas Canvas(Bounds, List, Layer, FCourtCanvas::PlayScale(Bounds, bSplit));
	if (Player == Everyone) Scoreboard(Canvas);
	else
	{
		Marks(Canvas);
		Banner(Canvas);
		PlayerPrompt(Canvas);
		StepMark(Canvas);
	}
	return Canvas.Layer;
}

void URallyHud::Scoreboard(FCourtCanvas& C) const
{
	const FMatch& Game = *Court->GetMatch();
	const bool bSplit = Court->IsTwoPlayers() && !Court->IsGameOver();
	const bool bPoint = Game.Phase == EPhase::PointOver;
	const bool bOver = Game.Phase == EPhase::GameOver;
	const float Mid = C.W * .5f;
	const float X = bSplit ? Mid : 194.f;
	constexpr float Y = 31.f;
	constexpr float D = 53.f;
	constexpr float Slant = -.12f;
	if (bSplit) C.Box(Mid - 1.5f, 0, 3.f, C.H, Fade(Navy, .88f));
	C.Box(X - 161.f, Y + 3.f, 322.f, D, Fade(Navy, .30f), 3.f, Slant);
	C.Box(X - 161.f, Y, 322.f, D, Fade(Navy, .95f), 3.f, Slant);
	if (Game.Practising())
	{
		C.Box(X + 39.f, Y, 122.f, D, Foam, 2.f, Slant);
		C.Label(LOCTEXT("Backspin", "BACKSPIN").ToString(), X - 61.f, Y + 18.f, 16.f, Paper, TEXT("BlackItalic"), .5f, 46);
		C.Label(LOCTEXT("Received", "RETURNS IN").ToString(), X - 61.f, Y + 38.f, 10.f, Quiet, TEXT("Bold"), .5f, 119);
		const FString Tally = FString::Printf(TEXT("%d / %d"), Game.Score[0], Game.Score[0] + Game.Score[1]);
		C.Label(Tally, X + 100.f, Y + 26.f, 19.f, Navy, TEXT("BlackItalic"), .5f, 0, 106.f);
		if (!bPoint && !Game.HasLet()) return;
	}
	else
	{
		for (int32 P : {0, 1})
		{
			const float Side = P == 0 ? -1.f : 1.f;
			const FLinearColor Tint = P == 0 ? Coral : Foam;
			const float Number = X + 31.f * Side;
			const float Pop = bPoint && P == Game.PointWinner ? Rise(Game.PhaseTime, .28f) : 0.f;
			C.Box(Number - 29.f, Y, 58.f, D, Tint, 0.f, Slant);
			C.Label(FString::FromInt(Game.Score[P]), Number, Y + D * .48f, 25.f + 4.f * Pop,
				Navy, TEXT("BlackItalic"), .5f, -24, 49.f);
			const float Name = X + 104.f * Side;
			C.Label(Athlete(P).ToUpper(), Name, Y + D * .49f, 14.f, Paper, TEXT("BlackItalic"), .5f, 20);
			if (!bPoint && !bOver && P == Game.Server)
			{
				C.Box(X + Side * 142.f - 4.5f, Y + D * .5f - 4.5f, 9.f, 9.f, Gold, 4.5f);
			}
		}
		const bool bDeciding = FMath::Max(Game.Score[0], Game.Score[1]) >= Game.TargetScore() - 1;
		const float Bar = bSplit ? Mid : X - 93.f;
		if (Game.Phase == EPhase::Rally && Game.RallyLength >= 3 && !Game.HasLet())
		{
			C.Box(Bar - 70.f, Y + D, 140.f, 32.f, Fade(Navy, .88f), 1.f, Slant);
			C.Label(LOCTEXT("Exchange", "RALLY").ToString(), Bar - 18.f, Y + D + 16.f, 10.f, Paper, TEXT("Bold"), .5f, 116);
			C.Label(FString::FromInt(Game.RallyLength), Bar + 34.f, Y + D + 16.f,
				15.f + 2.f * Rise(Game.PhaseTime, .22f), Gold, TEXT("BlackItalic"), .5f);
		}
		else if (bDeciding && !bPoint && !bOver && !Game.HasLet())
		{
			const bool bDeuce = Game.Score[0] == Game.Score[1];
			const FText State = bDeuce ? LOCTEXT("Deuce", "DEUCE") : LOCTEXT("GamePoint", "GAME POINT");
			C.Box(Bar - 70.f, Y + D, 140.f, 32.f, Fade(Navy, .94f), 1.f, Slant);
			C.Label(State.ToString(), Bar, Y + D + 16.f, 11.f, Gold, TEXT("BlackItalic"), .5f, 70, 122.f);
		}
	}
	if (Game.HasLet() || bPoint || bOver)
	{
		const FText Who = FText::FromString(Athlete(Game.PointWinner));
		FText Call = Game.HasLet() ? LOCTEXT("Let", "Let   /   Serve again") :
			FText::Format(bOver ? LOCTEXT("Game", "{0} wins") : LOCTEXT("Point", "Point   /   {0}"), Who);
		FText Detail = Reason(Game);
		if (Game.Practising() && bPoint)
		{
			Call = Game.PointWinner == 0 ? Landed(Game.Bodies[0].Stroke) : Detail;
			const int32 Spin = FMath::RoundToInt(FMath::Abs(Game.ReturnSpin));
			if (Game.PointReason == EPointReason::Late || Game.PointReason == EPointReason::Body)
				Detail = LOCTEXT("SoonerTip", "Start the lift sooner");
			else if (Game.RallyLength < 2) Detail = LOCTEXT("LateTip", "Lift after the bounce");
			else if (Spin < 3) Detail = LOCTEXT("FlatReturn", "Flat return");
			else Detail = FText::Format(Game.ReturnSpin > 0. ? LOCTEXT("Topspin", "Topspin   /   {0} rev/s") :
				LOCTEXT("Cut", "Backspin   /   {0} rev/s"), FText::AsNumber(Spin));
		}
		const float Visibility = bPoint ? 1.f - float(FMath::SmoothStep(1., 1.42, Game.PhaseTime)) : 1.f;
		const float Baseline = C.H - 89.f + 18.f * (1.f - Visibility);
		const float Height = bPoint ? 85.f : 56.f;
		const FLinearColor Accent = Game.HasLet() ? Gold : Game.PointWinner ? Foam : Coral;
		C.Box(Mid - 146.f, Baseline - Height * .5f, 292.f, Height, Fade(Navy, Visibility * .95f), 3.f, Slant);
		C.Box(Mid - 146.f, Baseline - Height * .5f, 6.f, Height, Fade(Accent, Visibility), 0.f, Slant);
		C.Label(Call.ToString().ToUpper(), Mid, Baseline - (bPoint ? 15.f : 1.f),
			19.f, Fade(Paper, Visibility), TEXT("BlackItalic"), .5f, 22, 248.f);
		if (bPoint) C.Label(Detail.ToString(), Mid, Baseline + 17.f, 14.f, Fade(Quiet, Visibility), TEXT("Medium"), .5f, 0, 248.f);
	}
}

void URallyHud::Marks(FCourtCanvas& C) const
{
	const FMatch& Game = *Court->GetMatch();
	FVector2D At;
	// The speed of a big hit, where it was hit. The ball is shown slower than this, so say it.
	const FPlayerBody& Hitter = Game.Bodies[Game.Hitter];
	constexpr double BigHit = 60.;
	const double Speed = 3.6 * Game.LaunchSpeed;
	const bool bLive = Game.Phase == EPhase::Rally || Game.Phase == EPhase::PointOver;
	if (bLive && Game.RallyLength > 0 && Speed >= BigHit && Hitter.SinceStrike < .8 &&
		Court->Project(Player, Hitter.StrikePoint + FVector(0., 0., .22), At))
	{
		const float T = float(Hitter.SinceStrike);
		const float Shown = FMath::SmoothStep(0.f, .06f, T) * (1.f - FMath::SmoothStep(.55f, .8f, T));
		const float Big = float(FMath::SmoothStep(BigHit, 110., Speed));
		const float Size = 19.f + 11.f * Big + 7.f * Rise(T, .20f);
		const float X = FMath::Clamp(float(At.X) * C.W, 90.f, C.W - 90.f), Y = FMath::Max(float(At.Y) * C.H - 26.f - 22.f * T, 110.f);
		const FString Text = FText::Format(LOCTEXT("Kilometres", "{0} km/h"), FText::AsNumber(FMath::RoundToInt(Speed))).ToString();
		C.Label(Text, X + 2.f, Y + 2.5f, Size, Fade(Navy, .75f * Shown), TEXT("BlackItalic"), .5f, 0);
		C.Label(Text, X, Y, Size, Fade(FMath::Lerp(FLinearColor(Paper), FLinearColor(Gold), .35f + .65f * Big), Shown), TEXT("BlackItalic"), .5f, 0);
	}
	// A swing that was over before the ball came gives a weak shot. Say why, to whoever hit it.
	else if (bLive && Game.Hitter == Player && Hitter.Spent > .15 && Hitter.SinceStrike < .8 &&
		Court->Project(Player, Hitter.StrikePoint + FVector(0., 0., .22), At))
	{
		const float T = float(Hitter.SinceStrike);
		const float Shown = FMath::SmoothStep(0.f, .06f, T) * (1.f - FMath::SmoothStep(.55f, .8f, T));
		const float X = FMath::Clamp(float(At.X) * C.W, 90.f, C.W - 90.f), Y = FMath::Max(float(At.Y) * C.H - 26.f - 22.f * T, 110.f);
		const FString Text = LOCTEXT("EarlyMark", "EARLY").ToString();
		C.Label(Text, X + 2.f, Y + 2.5f, 17.f, Fade(Navy, .75f * Shown), TEXT("BlackItalic"), .5f, 30);
		C.Label(Text, X, Y, 17.f, Fade(Paper, Shown), TEXT("BlackItalic"), .5f, 30);
	}
	if (Court->HasOutMark() && Court->Project(Player, Court->GetOutMark(), At))
	{
		const float T = float(Court->GetOutAge());
		const float Shown = FMath::SmoothStep(0.f, .05f, T) * (1.f - FMath::SmoothStep(.9f, 1.2f, T));
		const float X = FMath::Clamp(float(At.X) * C.W, 60.f, C.W - 60.f);
		const float Y = FMath::Clamp(float(At.Y) * C.H - 30.f - 9.f * Rise(T, .24f), 120.f, C.H - 150.f);
		C.Box(X - 34.f, Y - 16.f, 68.f, 32.f, Fade(Coral, Shown), 3.f, -.12f);
		C.Label(LOCTEXT("Out", "OUT").ToString(), X, Y, 17.f, Fade(Navy, Shown), TEXT("BlackItalic"), .5f, 30);
	}
}

/** Big words for the big moments, between points only. Nothing covers the ball in play. */
void URallyHud::Banner(FCourtCanvas& C) const
{
	const FMatch& Game = *Court->GetMatch();
	if (Game.Practising() || Game.HasLet()) return;
	FText Words;
	FLinearColor Band = Gold;
	double T = 0., Life = 1.25;
	if (Game.Phase == EPhase::PointOver)
	{
		T = Game.PhaseTime - .10;
		Band = Game.PointWinner == 0 ? Coral : Foam;
		switch (Court->GetHighlight().Kind)
		{
		case EHighlight::Smash: Words = LOCTEXT("SmashBanner", "SMASH!"); break;
		case EHighlight::Ace: Words = LOCTEXT("AceBanner", "ACE!"); break;
		case EHighlight::LongRally: Words = FText::Format(LOCTEXT("RallyBanner", "{0}-HIT RALLY!"), FText::AsNumber(Game.RallyLength)); break;
		default: return;
		}
	}
	else if (Game.Phase == EPhase::Serve)
	{
		const int32 Top = FMath::Max(Game.Score[0], Game.Score[1]);
		if (Top < Game.TargetScore() - 1) return;
		T = Game.PhaseTime;
		Life = 1.;
		Words = Game.Score[0] == Game.Score[1] ? LOCTEXT("DeuceBanner", "DEUCE") : LOCTEXT("GamePointBanner", "GAME POINT");
	}
	if (Words.IsEmpty() || T <= 0. || T >= Life) return;
	const float In = 1.f - FMath::Cube(1.f - float(FMath::Clamp(T / .20, 0., 1.)));
	const float Out = float(FMath::SmoothStep(Life - .22, Life, T));
	const float Shown = In * (1.f - Out);
	const float Size = 46.f * FMath::Min(1.f, C.W / 700.f) * (1.f + .16f * Rise(T, .26f));
	const float X = C.W * .5f + 26.f * Out - 40.f * (1.f - In), Y = C.H * .43f;
	const float W = FMath::Min(C.W * .92f, (float(Words.ToString().Len()) * .66f + 1.6f) * Size) * In;
	C.Box(X - .5f * W + 7.f, Y - .72f * Size + 7.f, W, 1.44f * Size, Fade(Navy, .35f * Shown), 2.f, -.16f);
	C.Box(X - .5f * W, Y - .72f * Size, W, 1.44f * Size, Fade(Band, .96f * Shown), 2.f, -.16f);
	C.Label(Words.ToString(), X, Y - 1.f, Size, Fade(Navy, Shown), TEXT("BlackItalic"), .5f, 24, W * .9f);
}

void URallyHud::PlayerPrompt(FCourtCanvas& C) const
{
	const FMatch& Game = *Court->GetMatch();
	if (Game.Phase == EPhase::Rally)
	{
		ReturnCue(C, Game, Player, Court->IsUsingKeyboard());
		return;
	}
	const FString Words = Court->GetPrompt(Player).ToString();
	if (Words.IsEmpty()) return;
	const bool bToss = Game.Phase == EPhase::Toss && Game.Server == Player;
	const bool bDown = bToss && Game.Ball.Velocity.Z < 0.;
	const float W = Game.Practising() ? 314.f : bToss ? 264.f : 222.f;
	const float X = C.W * (Court->IsTwoPlayers() ? .735f : .5f);
	const float Y = C.H - 66.f;
	C.Box(X - .5f * W, Y - 24.f, W, 48.f, bDown ? Gold : Fade(Navy, .93f), 3.f, -.12f);
	const bool bIcon = !bToss && !Game.Practising() && !Court->IsUsingKeyboard();
	if (bIcon) C.Phone(X - 79.f, Y, 22.f, Gold);
	C.Label(Words, X + (bIcon ? 11.f : 0.f), Y - 1.f, 16.f, bDown ? Navy : Paper, TEXT("Bold"), .5f, 0, W - (bIcon ? 56.f : 27.f));
	if (bToss)
	{
		// Same height on the rise and fall, with the actual apex changing
		// the colour. The player can see how much of the descent is left.
		const float Progress = float(FMath::Clamp((Game.Ball.Position.Z - Game.Presentation(Player).Z) / .34, 0., 1.));
		C.Box(X - .5f * W * Progress, Y + 20.f, W * Progress, 4.f, bDown ? Navy : Gold);
	}
}

#undef LOCTEXT_NAMESPACE
