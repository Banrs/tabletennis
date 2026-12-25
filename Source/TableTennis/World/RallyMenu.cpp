#include "World/RallyMenu.h"

#include "InputCoreTypes.h"
#include "World/BodyPlay.h"
#include "World/FlightTrail.h"
#include "World/RallyCourt.h"
#include "World/RallyEffects.h"
#include "World/RallyStyle.h"

#define LOCTEXT_NAMESPACE "RallyMenu"

using namespace Rally::UI;

namespace
{
	constexpr float EntryWidth = 411.f;
	float LeftEdge(float W) { return FMath::Clamp(.061f * W, 64.f, 128.f); }
	float TopEdge(float H) { return (H - 900.f) * .5f; }
	int32 Turn(int32 Value, int32 Step, int32 Num) { return (Value + Step + Num) % Num; }
}

void SRallyMenu::Construct(const FArguments& Arguments, ARallyCourt* InCourt)
{
	Court = InCourt;
	Options.Load();
	Options.Apply();
	Options.ApplyPicture(InCourt->IsTwoPlayers());
	SetVisibility(EVisibility::Collapsed);
}

void SRallyMenu::Open(ERallyPage Next)
{
	if (!Court.IsValid()) return;
	Options.ApplyFrameLimit(Next == ERallyPage::None);
#if PLATFORM_MAC
	TrackMatch(Next == ERallyPage::None);
#endif
	if (Next == ERallyPage::Title || Next == ERallyPage::Pause || Next == ERallyPage::Results)
	{
		Parent = Next;
		bTwo = Court->IsTwoPlayers();
		bJoining = false;
		bPractice = Next == ERallyPage::Pause && Court->Practising();
	}
	if (Rally::FBodyPlay* Feet = Court->GetSteps())
	{
		if (Next != ERallyPage::Steps) Feet->ClosePage();
		else if (Page != Next) Feet->OpenPage();
	}
	Page = Next;
	Cursor = 0;
	Pressed = INDEX_NONE;
	Shown = Ready = 0.f;
	Items.Reset();
	const auto Add = [this](EChoice Choice, float Y, float Height, bool bMajor = false)
	{
		Items.Add(FRow{Choice, Y, Height, bMajor});
	};
	switch (Page)
	{
	case ERallyPage::Title:
		Add(EChoice::Solo, 403, 68, true);
		Add(EChoice::Local, 481, 68, true);
		Add(EChoice::Practice, 559, 49);
		Add(EChoice::Help, 611, 49);
		Add(EChoice::Settings, 663, 49);
		Add(EChoice::Quit, 715, 49);
		break;
	case ERallyPage::Pair:
		if (!bTwo && !bJoining) Add(EChoice::Keyboard, 666, 53);
		Add(EChoice::Back, 728, 53);
		break;
	case ERallyPage::Pause:
		Add(EChoice::Resume, 357, 66, true);
		Add(EChoice::Restart, 442, 55);
		if (bPractice && !Court->IsUsingKeyboard()) Add(EChoice::Keyboard, 501, 55);
		else Add(EChoice::Join, 501, 55);
		Add(EChoice::Settings, 560, 55);
		Add(EChoice::Help, 619, 55);
		Add(EChoice::Title, 678, 55);
		break;
	case ERallyPage::Results:
		Add(EChoice::Restart, 608, 68, true);
		Add(EChoice::Title, 695, 54);
		break;
	case ERallyPage::Help:
		Add(EChoice::Back, 751, 55);
		break;
	case ERallyPage::Settings:
		for (EChoice Setting : { EChoice::Pace, EChoice::Rival, EChoice::RivalStyle, EChoice::Points,
			EChoice::ReturnCue, EChoice::Graphics, EChoice::Screen, EChoice::Music, EChoice::Sound })
		{
			Add(Setting, 236 + Items.Num() * 44, 42);
		}
		Add(EChoice::Steps, 236 + Items.Num() * 44, 42);
		Add(EChoice::Back, 756, 56);
		break;
	case ERallyPage::Steps:
		if (const Rally::FBodyPlay* Feet = Court->GetSteps())
		{
			TArray<EChoice, TInlineAllocator<4>> Rows = { EChoice::UseCamera };
			// A match knows how many play it.
			if (!Feet->IsPlaying()) Rows.Add(EChoice::People);
			if (Feet->IsOn()) Rows.Append({ EChoice::Camera, EChoice::StartAgain });
			for (EChoice Row : Rows) Add(Row, 498 + Items.Num() * 48, 45);
		}
		Add(EChoice::Back, 756, 56);
		break;
	default: break;
	}
	SetVisibility(Page == ERallyPage::None ? EVisibility::Collapsed : EVisibility::Visible);
	Invalidate(EInvalidateWidgetReason::Paint);
}

void SRallyMenu::SetSplitView(bool bSplit)
{
	Options.ApplyPicture(bSplit, false);
	Options.ApplyFrameLimit(Page == ERallyPage::None);
}

void SRallyMenu::Pair(bool bLocal, bool bJoiningMatch)
{
	bTwo = bLocal;
	bJoining = bJoiningMatch;
	if (Court->IsPhoneReady(0) && (!bTwo || Court->IsPhoneReady(1)))
	{
		if (bJoining) Court->JoinGame(bTwo);
		else Court->PlayGame(bTwo, false, bPractice);
		return;
	}
	Open(ERallyPage::Pair);
}

void SRallyMenu::Back()
{
	if (!Court.IsValid()) return;
	if (Page == ERallyPage::Pause && Court->CanResume()) Court->ResumeGame();
	else if (Page == ERallyPage::Results) Court->ShowTitle();
	else if (Page == ERallyPage::Steps) Open(ERallyPage::Settings);
	else if (Page != Parent) Open(Parent);
}

void SRallyMenu::Tap()
{
	if (!Court.IsValid() || (Shown < .32f && Page != ERallyPage::Results)) return;
	if (Page == ERallyPage::Title)
	{
		Choose(Court->IsPhoneReady(1) ? EChoice::Local : EChoice::Solo);
	}
	else if (Page == ERallyPage::Pause) Choose(EChoice::Resume);
	else if (Page == ERallyPage::Results) Choose(EChoice::Restart);
	else if (Page == ERallyPage::Help) Choose(EChoice::Back);
	else if (Page == ERallyPage::Steps)
	{
		// The players stand away from the Mac. A tap ends a finished setup, and one by accident does not stop it halfway.
		const Rally::FBodyPlay* Feet = Court->GetSteps();
		if (!Feet || !Feet->IsOn() || Feet->State() == Rally::EBodyState::Ready) Open(Parent);
	}
}

void SRallyMenu::Choose(EChoice Choice, int32 Direction)
{
	ARallyCourt* Host = Court.Get();
	if (!Host) return;
	if (IsSetting(Choice))
	{
		Step(Choice, Direction);
		Host->Effects->Tap();
		return;
	}
	Host->Effects->Tap();
	switch (Choice)
	{
	case EChoice::Solo: Pair(false, false); break;
	case EChoice::Local: Pair(true, false); break;
	case EChoice::Practice: bPractice = true; Pair(false, false); break;
	case EChoice::Keyboard: Host->PlayGame(false, true, bPractice); break;
	case EChoice::Join: Pair(!Host->IsUsingKeyboard() && !Host->IsTwoPlayers(), true); break;
	case EChoice::Resume:
		if (Host->CanResume()) Host->ResumeGame();
		else Pair(Host->IsTwoPlayers(), true);
		break;
	case EChoice::Restart:
		if (Host->IsUsingKeyboard()) Host->PlayGame(false, true, bPractice);
		else Pair(Host->IsTwoPlayers(), false);
		break;
	case EChoice::Title: Host->ShowTitle(); break;
	case EChoice::Settings: Open(ERallyPage::Settings); break;
	case EChoice::Help: Open(ERallyPage::Help); break;
	case EChoice::Steps: Open(ERallyPage::Steps); break;
	case EChoice::StartAgain: StepChoice(Choice, Direction); break;
	case EChoice::Quit: Host->QuitGame(); break;
	case EChoice::Back: Back(); break;
	default: break;
	}
}

void SRallyMenu::Tick(const FGeometry& Geometry, double Now, float Delta)
{
	SLeafWidget::Tick(Geometry, Now, Delta);
	if (Page == ERallyPage::None || !Court.IsValid()) return;
	Shown += Delta;
	Invalidate(EInvalidateWidgetReason::Paint);
	if (Page != ERallyPage::Pair) return;
	const bool bHere = Court->IsPhoneReady(0) && (!bTwo || Court->IsPhoneReady(1));
	Ready = bHere ? Ready + Delta : 0.f;
	if (Ready >= .72f) Pair(bTwo, bJoining);
}

bool SRallyMenu::IsSetting(EChoice Choice) const
{
	return Choice >= EChoice::Pace;
}

FText SRallyMenu::Label(EChoice Choice) const
{
	switch (Choice)
	{
	case EChoice::Solo: return LOCTEXT("Solo", "Single player");
	case EChoice::Local: return LOCTEXT("Local", "Two players");
	case EChoice::Practice: return LOCTEXT("Practice", "Backspin practice");
	case EChoice::Help: return LOCTEXT("Help", "How to play");
	case EChoice::Settings: return LOCTEXT("Settings", "Settings");
	case EChoice::Quit: return LOCTEXT("Quit", "Quit game");
	case EChoice::Back: return LOCTEXT("Back", "Back");
	case EChoice::Keyboard: return LOCTEXT("Keyboard", "Use keyboard");
	case EChoice::Resume: return Court->CanResume() ? LOCTEXT("Resume", "Resume") : LOCTEXT("Reconnect", "Reconnect");
	case EChoice::Join:
		if (Court->IsTwoPlayers()) return LOCTEXT("AgainstCPU", "Continue vs CPU");
		return Court->IsUsingKeyboard() ? LOCTEXT("Control", "Use iPhone") : LOCTEXT("Add", "Add second player");
	case EChoice::Restart: return bPractice ? LOCTEXT("ResetPractice", "Restart practice") :
		Page == ERallyPage::Results ? LOCTEXT("Again", "Play again") : LOCTEXT("Restart", "Restart game");
	case EChoice::Title: return LOCTEXT("MainMenu", "Main menu");
	case EChoice::Pace: return LOCTEXT("Pace", "Ball speed");
	case EChoice::Rival: return LOCTEXT("Rival", "CPU level");
	case EChoice::RivalStyle: return LOCTEXT("RivalStyle", "CPU style");
	case EChoice::ReturnCue: return LOCTEXT("ReturnCue", "Return cue");
	case EChoice::Points: return LOCTEXT("Points", "Points to win");
	case EChoice::Graphics: return LOCTEXT("Graphics", "Graphics");
	case EChoice::Screen: return LOCTEXT("Window", "Full screen");
	case EChoice::Music: return LOCTEXT("Music", "Music");
	case EChoice::Sound: return LOCTEXT("Sound", "Sound effects");
	case EChoice::Steps: return LOCTEXT("Steps", "Step camera");
	case EChoice::UseCamera: return LOCTEXT("UseCamera", "Use the camera");
	case EChoice::Camera: return LOCTEXT("Camera", "Camera");
	case EChoice::People: return LOCTEXT("People", "Players");
	case EChoice::StartAgain: return LOCTEXT("StartAgain", "Start again");
	}
	return FText::GetEmpty();
}

FText SRallyMenu::Value(EChoice Choice) const
{
	switch (Choice)
	{
	case EChoice::Solo: return FText::Format(LOCTEXT("Versus", "CPU  /  {0}"), Value(EChoice::Rival).ToUpper());
	case EChoice::Local: return LOCTEXT("Split", "SPLIT SCREEN");
	case EChoice::Pace:
		return Options.Pace == 0 ? LOCTEXT("Slow", "Relaxed") : Options.Pace == 1 ? LOCTEXT("Default", "Standard") : LOCTEXT("Fast", "Fast");
	case EChoice::Rival:
		return Options.Rival == 0 ? LOCTEXT("Casual", "Casual") : Options.Rival == 1 ? LOCTEXT("ClubLevel", "Club") : LOCTEXT("Expert", "Expert");
	case EChoice::RivalStyle:
		switch (Options.RivalStyle)
		{
		case 1: return LOCTEXT("Attacker", "Attacker");
		case 2: return LOCTEXT("Blocker", "Blocker");
		case 3: return LOCTEXT("Defender", "Defender");
		default: return LOCTEXT("AllRound", "All-round");
		}
	case EChoice::ReturnCue:
		return Options.ReturnCue == 0 ? LOCTEXT("Off", "Off") :
			Options.ReturnCue == 1 ? LOCTEXT("Learn", "First 2 points") : LOCTEXT("Always", "Always");
	case EChoice::Points: return FText::AsNumber(FRallyOptions::Lengths()[Options.Length]);
	case EChoice::Graphics:
		return Options.Picture == 0 ? LOCTEXT("Quick", "Performance") :
			Options.Picture == 1 ? LOCTEXT("Balanced", "Balanced") : LOCTEXT("Quality", "Quality");
	case EChoice::Screen: return Options.bFullScreen ? LOCTEXT("On", "On") : LOCTEXT("Off", "Off");
	case EChoice::Music: return FText::AsPercent(Options.Music * .1);
	case EChoice::Sound: return FText::AsPercent(Options.Sound * .1);
	default: return StepValue(Choice);
	}
}

void SRallyMenu::Step(EChoice Choice, int32 Direction)
{
	switch (Choice)
	{
	case EChoice::Pace: Options.Pace = Turn(Options.Pace, Direction, FRallyOptions::Paces().Num()); break;
	case EChoice::Rival: Options.Rival = Turn(Options.Rival, Direction, 3); break;
	case EChoice::RivalStyle: Options.RivalStyle = Turn(Options.RivalStyle, Direction, 4); break;
	case EChoice::ReturnCue: Options.ReturnCue = Turn(Options.ReturnCue, Direction, 3); break;
	case EChoice::Points: Options.Length = Turn(Options.Length, Direction, FRallyOptions::Lengths().Num()); break;
	case EChoice::Graphics: Options.Picture = Turn(Options.Picture, Direction, 3); break;
	case EChoice::Screen: Options.bFullScreen = !Options.bFullScreen; break;
	case EChoice::Music: Options.Music = FMath::Clamp(Options.Music + Direction, 0, 10); break;
	case EChoice::Sound: Options.Sound = FMath::Clamp(Options.Sound + Direction, 0, 10); break;
	default: StepChoice(Choice, Direction); return;
	}
	Options.Apply();
	if (Choice == EChoice::Graphics || Choice == EChoice::Screen)
	{
		Options.ApplyPicture(Court.IsValid() && Court->IsTwoPlayers());
		Options.ApplyFrameLimit(Page == ERallyPage::None);
	}
	Options.Save();
}

FReply SRallyMenu::OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Key)
{
	if (Items.IsEmpty()) return FReply::Unhandled();
	const FKey K = Key.GetKey();
	if (K == EKeys::Up || K == EKeys::Down) Cursor = Turn(Cursor, K == EKeys::Up ? -1 : 1, Items.Num());
	else if ((K == EKeys::Left || K == EKeys::Right) && IsSetting(Items[Cursor].Choice))
	{
		Choose(Items[Cursor].Choice, K == EKeys::Left ? -1 : 1);
	}
	else if (K == EKeys::Enter || K == EKeys::SpaceBar)
	{
		if (!Key.IsRepeat()) Choose(Items[Cursor].Choice);
	}
	else if (K == EKeys::Escape || (K == EKeys::P && Page == ERallyPage::Pause))
	{
		if (!Key.IsRepeat()) Back();
	}
	else if (K == EKeys::K && Page == ERallyPage::Title) Choose(EChoice::Keyboard);
	else return FReply::Unhandled();
	return FReply::Handled();
}

int32 SRallyMenu::FindRow(const FGeometry& Geometry, const FPointerEvent& Event, int32& Direction) const
{
	const float Scale = FCourtCanvas::MenuScale(Geometry);
	const FVector2D Point = Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()) / Scale;
	const FVector2D Extent = Geometry.GetLocalSize() / Scale;
	const float X = float(Point.X) - LeftEdge(float(Extent.X));
	const float Y = float(Point.Y) - TopEdge(float(Extent.Y));
	if (X < -4.f || X > EntryWidth + 8.f) return INDEX_NONE;
	Direction = X > 206.f && X < 306.f ? -1 : 1;
	for (int32 I = 0; I < Items.Num(); ++I)
	{
		if (Y >= Items[I].Top && Y <= Items[I].Top + Items[I].Height) return I;
	}
	return INDEX_NONE;
}

FReply SRallyMenu::OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event)
{
	int32 Direction = 1;
	const int32 Row = FindRow(Geometry, Event, Direction);
	if (Row != INDEX_NONE && !Event.GetCursorDelta().IsNearlyZero()) Cursor = Row;
	return FReply::Handled();
}

FReply SRallyMenu::OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event)
{
	if (Event.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
	int32 Direction = 1;
	Pressed = FindRow(Geometry, Event, Direction);
	if (Pressed != INDEX_NONE) Cursor = Pressed;
	return FReply::Handled().SetUserFocus(SharedThis(this), EFocusCause::Mouse);
}

FReply SRallyMenu::OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event)
{
	if (Event.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
	int32 Direction = 1;
	const int32 Row = FindRow(Geometry, Event, Direction);
	if (Row == Pressed && Items.IsValidIndex(Row)) Choose(Items[Row].Choice, Direction);
	Pressed = INDEX_NONE;
	return FReply::Handled();
}

void SRallyMenu::DrawChoice(FCourtCanvas& C, float X, float Y, int32 Index) const
{
	const FRow& Row = Items[Index];
	const bool bActive = Cursor == Index;
	const bool bValue = IsSetting(Row.Choice);
	const FLinearColor Accent = Pressed == Index ? Foam : Gold;
	const float Mid = Y + Row.Top + Row.Height * .5f;
	const float Height = Row.Height;
	const float W = EntryWidth;
	X += bActive ? 5.f : 0.f;
	if (bActive)
	{
		C.Box(X, Mid - .5f * Height, W, Height, Accent, 3.f, -.12f);
	}
	else if (Row.bMajor)
	{
		C.Box(X, Mid - .5f * Height, W, Height, Fade(Paper, .12f), 3.f, -.12f);
		C.Box(X, Mid - .5f * Height, 4.f, Height, Foam, 0.f, -.12f);
	}
	else if (bValue) C.Box(X + 10.f, Mid + .5f * Height, W - 20.f, 1.f, Fade(Paper, .20f));

	const FLinearColor Ink = bActive ? Navy : Paper;
	const FLinearColor Detail = bActive ? Fade(Navy, .79f) : Quiet;
	const FText Name = Label(Row.Choice);
	const FText Current = Value(Row.Choice);
	if (Row.bMajor)
	{
		C.Label(Name.ToString().ToUpper(), X + 22.f, Mid - 1.f, 19.f, Ink, TEXT("BlackItalic"), 0.f, 2, Current.IsEmpty() ? 307.f : 200.f);
		if (!Current.IsEmpty()) C.Label(Current.ToString(), X + W - 70.f, Mid, 10.f, Detail, TEXT("Bold"), 1.f, 86, 111.f);
		C.Arrow(X + W - 35.f, Mid, 1.f, Ink);
	}
	else
	{
		C.Label(Name.ToString(), X + 21.f, Mid - 1.f, 17.f, Ink, TEXT("Bold"), 0.f, 0, bValue ? 182.f : 326.f);
		if (bValue)
		{
			for (float Side : {-1.f, 1.f})
			{
				const float Edge = X + 304.f + Side * 77.f;
				C.Line({{Edge - Side * 5.f, Mid - 5.f}, {Edge, Mid}, {Edge - Side * 5.f, Mid + 5.f}}, Detail, 2.f);
			}
		}
		else if (bActive) C.Arrow(X + W - 34.f, Mid, Row.Choice == EChoice::Back ? -1.f : 1.f, Ink);
		C.Label(Current.ToString(), X + 304.f, Mid, 14.f, bActive ? Navy : Foam, TEXT("Bold"), .5f, 0, 125.f);
	}
}

void SRallyMenu::DrawPairing(FCourtCanvas& C, float X, float Y) const
{
	const FText Heading = bTwo ? LOCTEXT("PairTwo", "PAIR TWO IPHONES") : LOCTEXT("PairSolo", "PAIR YOUR IPHONE");
	C.Label(Heading.ToString(), X, Y + 179, 40.f, Paper, TEXT("BlackItalic"), 0.f, -24, 489.f);
	C.Label(LOCTEXT("Wifi", "Use the same Wi-Fi as this Mac.").ToString(), X, Y + 249, 17.f, Quiet, TEXT("Medium"));
	const FString Code = Court->GetPairingCode();
	const FText Line = Code.IsEmpty() ? LOCTEXT("NoPhoneLink", "Phone link unavailable. Restart the game.") :
		LOCTEXT("Code", "Open TT Paddle and enter this code.");
	C.Label(Line.ToString(), X, Y + 281, 17.f, Paper, TEXT("Medium"));
	for (int32 I = 0; I < 4; ++I)
	{
		const float Centre = X + 42.f + 103.f * I;
		C.Label(Code.IsValidIndex(I) ? Code.Mid(I, 1) : TEXT("–"), Centre, Y + 371, 59.f, Gold, TEXT("Black"), .5f);
		C.Box(Centre - 38.f, Y + 428.f, 76.f, 3.f, Fade(Quiet, .64f));
	}
	for (int32 P = 0; P < (bTwo ? 2 : 1); ++P)
	{
		const bool bHere = Court->IsPhoneConnected(P);
		const bool bSet = Court->IsPhoneReady(P);
		const float Mid = Y + 484.f + 56.f * P;
		C.Phone(X + 12.f, Mid, 28.f, P == 0 ? Coral : Foam);
		C.Label(P == 0 ? TEXT("01   NOA") : TEXT("02   TEO"), X + 43.f, Mid, 15.f, Paper, TEXT("BlackItalic"), 0.f, 18);
		const FText State = bSet ? LOCTEXT("Ready", "Ready") :
			bHere ? LOCTEXT("SetGrip", "Tap to set grip") : LOCTEXT("Searching", "Waiting for iPhone");
		C.Label(State.ToString(), X + 396.f, Mid, 15.f, bSet ? Foam : Quiet, TEXT("Bold"), 1.f, 0, 228.f);
	}
	const FText Tip = Ready > 0.f ? LOCTEXT("Starting", "Get ready to play") :
		LOCTEXT("Grip", "Hold it upright, screen facing you, then tap.");
	C.Label(Tip.ToString(), X, Y + 606, 15.f, Ready > 0.f ? Gold : Paper, TEXT("Medium"), 0.f, 0, 448.f);
	if (Ready > 0.f) C.Box(X, Y + 631.f, 400.f * FMath::Min(Ready / .72f, 1.f), 2.f, Gold);
}

void SRallyMenu::DrawHelp(FCourtCanvas& C, float X, float Y) const
{
	C.Label(LOCTEXT("Play", "HOW TO PLAY").ToString(), X, Y + 175, 43.f, Paper, TEXT("BlackItalic"), 0.f, -27);
	const auto Detail = [&](float At, const FText& Topic, const FText& First, const FText& Second)
	{
		C.Label(Topic.ToString(), X, Y + At, 13.f, Gold, TEXT("Black"), 0.f, 112);
		C.Label(First.ToString(), X, Y + At + 35.f, 16.f, Paper, TEXT("Medium"), 0.f, 0, 530.f);
		C.Label(Second.ToString(), X, Y + At + 64.f, 16.f, Paper, TEXT("Medium"), 0.f, 0, 530.f);
	};
	Detail(250, LOCTEXT("Hold", "GRIP"),
		LOCTEXT("Hold1", "Hold the phone upright with the screen facing you."),
		LOCTEXT("Hold2", "Tap to centre. Leave space for a short swing."));
	Detail(352, LOCTEXT("Toss", "SERVE"),
		LOCTEXT("Toss1", "The gold dot marks the server. Tap to toss."),
		LOCTEXT("Toss2", "Brush under the falling ball for a short backspin serve."));
	Detail(454, LOCTEXT("PlayOn", "RETURN"),
		LOCTEXT("Play1", "Screen forward for forehand, toward you for backhand."),
		LOCTEXT("Play2", "Brush up to loop, cut down to chop, lift an open face to lob."));
	C.Label(LOCTEXT("Trail", "BALL TRAIL").ToString(), X, Y + 556.f, 13.f, Gold, TEXT("Black"), 0.f, 112);
	const TPair<Rally::ESpin, FText> Key[] = { { Rally::ESpin::Top, LOCTEXT("TrailTop", "Topspin") }, { Rally::ESpin::Back, LOCTEXT("TrailBack", "Backspin") },
		{ Rally::ESpin::Side, LOCTEXT("TrailSide", "Sidespin") }, { Rally::ESpin::Flat, LOCTEXT("TrailFlat", "Flat") } };
	for (int32 I = 0; I < UE_ARRAY_COUNT(Key); ++I)
	{
		// A light rim, so the violet shows on the dark panel.
		C.Box(X + 132.f * I - 2.f, Y + 584.f, 30.f, 13.f, Paper, 6.5f);
		C.Box(X + 132.f * I, Y + 586.f, 26.f, 9.f, Rally::SpinColour(Key[I].Key), 4.5f);
		C.Label(Key[I].Value.ToString(), X + 36.f + 132.f * I, Y + 591.f, 16.f, Paper, TEXT("Medium"));
	}
	Detail(634, LOCTEXT("Keys", "KEYBOARD"),
		LOCTEXT("Test1", "Space toss  ·  W/S depth  ·  Left/Right aim  ·  Up drive  ·  Down push"),
		LOCTEXT("Test2", "F flick  ·  H block  ·  I loop  ·  J smash  ·  K chop  ·  L lob  ·  B backhand"));
}

int32 SRallyMenu::OnPaint(const FPaintArgs& Args, const FGeometry& Bounds, const FSlateRect& Clip,
	FSlateWindowElementList& List, int32 Layer, const FWidgetStyle& Style, bool bEnabled) const
{
	if (!Court.IsValid() || Page == ERallyPage::None) return Layer;
	FCourtCanvas C(Bounds, List, Layer, FCourtCanvas::MenuScale(Bounds));
	const float Arrival = FMath::SmoothStep(0.f, .21f, Shown);
	const float X = LeftEdge(C.W) - 16.f * (1.f - Arrival);
	const float Y = TopEdge(C.H);
	const float RightEdge = X + (Page == ERallyPage::Help ? 544.f : 383.f);
	const float Edge = FMath::Min(C.W, RightEdge + 354.f);
	const FLinearColor Shadow = FLinearColor::FromSRGBColor(FColor(5, 23, 40));
	const float Opacity = Page == ERallyPage::Title ? .79f : .92f;
	C.Shade(0, 0, RightEdge, C.H, true, Fade(Shadow, .97f), Fade(Shadow, Opacity));
	C.Shade(RightEdge, 0, Edge - RightEdge, C.H, true, Fade(Shadow, Opacity), Fade(Shadow, 0.f));
	C.Shade(0, C.H - 209.f, C.W, 209.f, false, Fade(Shadow, 0.f), Fade(Shadow, .40f));

	C.Sun(X + 2.f, Y + 66.f, 50.f, Gold);
	C.Label(TEXT("SOLIS"), X + 67.f, Y + 83.f, 21.f, Paper, TEXT("Black"), 0.f, 84);
	C.Box(X + 169.f, Y + 72.f, 1.5f, 22.f, Fade(Paper, .51f));
	C.Label(LOCTEXT("Club", "RACQUET CLUB").ToString(), X + 188.f, Y + 84.f, 11.f, Quiet, TEXT("Bold"), 0.f, 157);
	switch (Page)
	{
	case ERallyPage::Title:
	{
		C.Label(LOCTEXT("Table", "TABLE").ToString(), X + 14.f, Y + 204.f, 93.f, Paper, TEXT("BlackItalic"), 0.f, -44, 405.f);
		C.Label(LOCTEXT("Tennis", "TENNIS").ToString(), X - 3.f, Y + 305.f, 93.f, Paper, TEXT("BlackItalic"), 0.f, -44, 447.f);
		const bool bReady = Court->IsPhoneReady(0);
		C.Phone(X + 13.f, Y + 793.f, 26.f, bReady ? Foam : Quiet);
		const FText Hint = Court->IsPhoneReady(1) && bReady ? LOCTEXT("PairOK", "Two iPhones ready") :
			bReady ? LOCTEXT("OneOK", "iPhone ready") : LOCTEXT("Phone", "Use your iPhone as a paddle");
		C.Label(Hint.ToString(), X + 42.f, Y + 793.f, 15.f, bReady ? Foam : Quiet, TEXT("Medium"));
		C.Box(X + 1.f, Y + 821.f, 25.f, 24.f, Fade(Paper, .16f), 3.f);
		C.Label(TEXT("K"), X + 13.5f, Y + 833.f, 12.f, Paper, TEXT("Bold"), .5f);
		C.Label(LOCTEXT("KeyHint", "Play with keyboard").ToString(), X + 42.f, Y + 833.f, 15.f, Quiet, TEXT("Medium"));
		break;
	}
	case ERallyPage::Pair: DrawPairing(C, X, Y); break;
	case ERallyPage::Help: DrawHelp(C, X, Y); break;
	case ERallyPage::Steps: DrawSteps(C, X, Y); break;
	case ERallyPage::Settings:
		C.Label(Label(EChoice::Settings).ToString().ToUpper(), X, Y + 179, 46.f, Paper, TEXT("BlackItalic"), 0.f, -22);
		C.Label(LOCTEXT("Changes", "Speed and CPU settings change on the next serve.").ToString(),
			X + 16.f, Y + 696.f, 14.f, Quiet, TEXT("Medium"), 0.f, 0, 423.f);
		C.Label(LOCTEXT("LengthChange", "The new target score applies next game.").ToString(),
			X + 16.f, Y + 722.f, 14.f, Quiet, TEXT("Medium"), 0.f, 0, 423.f);
		break;
	case ERallyPage::Pause:
	case ERallyPage::Results:
	{
		const bool bEnd = Page == ERallyPage::Results;
		const FText Win = Court->GetScore(0) > Court->GetScore(1) ? LOCTEXT("Noa", "NOA WINS") : LOCTEXT("Teo", "TEO WINS");
		const FText Heading = bEnd ? Win : LOCTEXT("Paused", "PAUSED");
		C.Label(Heading.ToString(), X, Y + 190.f, 52.f, Paper, TEXT("BlackItalic"), 0.f, -35, 475.f);
		const float Mid = Y + (bEnd ? 286.f : 272.f);
		if (bPractice)
		{
			C.Label(Label(EChoice::Practice).ToString().ToUpper(), X + 4.f, Mid, 16.f, Foam, TEXT("BlackItalic"), 0.f, 18, 262.f);
			const FString Tally = FString::Printf(TEXT("%d / %d"), Court->GetScore(0), Court->GetScore(0) + Court->GetScore(1));
			C.Label(Tally, X + 397.f, Mid, 22.f, Paper, TEXT("BlackItalic"), 1.f, 0, 125.f);
			break;
		}
		C.Label(TEXT("NOA"), X + 4.f, Mid, 19.f, Coral, TEXT("BlackItalic"));
		C.Label(FString::FromInt(Court->GetScore(0)), X + 136.f, Mid, 32.f, Paper, TEXT("BlackItalic"), .5f, 0, 76.f);
		C.Box(X + 190.f, Mid, 21.f, 4.f, Quiet);
		C.Label(FString::FromInt(Court->GetScore(1)), X + 264.f, Mid, 32.f, Paper, TEXT("BlackItalic"), .5f, 0, 76.f);
		C.Label(TEXT("TEO"), X + 397.f, Mid, 19.f, Foam, TEXT("BlackItalic"), 1.f);
		if (bEnd && Court->GetMatch())
		{
			const Rally::FGameRecord* Records = Court->GetMatch()->Records;
			const auto Row = [&](float At, const FText& What, auto Read)
			{
				C.Box(X + 6.f, Y + At - 27.f, 392.f, 1.f, Fade(Quiet, .25f));
				C.Label(Read(Records[0]), X + 30.f, Y + At, 17.f, Paper, TEXT("Bold"), .5f, 0, 84.f);
				C.Label(What.ToString(), X + 202.f, Y + At, 15.f, Quiet, TEXT("Medium"), .5f, 0, 228.f);
				C.Label(Read(Records[1]), X + 373.f, Y + At, 17.f, Paper, TEXT("Bold"), .5f, 0, 84.f);
			};
			Row(361.f, LOCTEXT("OnServe", "Serve points won"), [](const Rally::FGameRecord& Record)
			{
				return Record.Served ? FString::Printf(TEXT("%d/%d"), Record.WonOnServe, Record.Served) : FString(TEXT("–"));
			});
			Row(415.f, LOCTEXT("Unreturned", "Unreturned shots"), [](const Rally::FGameRecord& Record)
			{
				return FString::FromInt(Record.Unreturned);
			});
			Row(469.f, LOCTEXT("Fastest", "Top speed  (km/h)"), [](const Rally::FGameRecord& Record)
			{
				return Record.Fastest > 0. ? FString::FromInt(FMath::RoundToInt(Record.Fastest * 3.6)) : FString(TEXT("–"));
			});
			C.Box(X + 6.f, Y + 496.f, 392.f, 1.f, Fade(Quiet, .25f));
			const FText Longest = FText::Format(LOCTEXT("BestRally", "Longest rally   /   {0} {0}|plural(one=hit,other=hits)"), FText::AsNumber(Court->GetLongestRally()));
			C.Label(Longest.ToString(), X + 202.f, Y + 544.f, 17.f, Gold, TEXT("Bold"), .5f, 0, 388.f);
		}
		else if (!Court->CanResume())
		{
			const FText Waiting = Court->IsPhoneReady(0) ? LOCTEXT("WaitFar", "Waiting for Teo’s iPhone") : LOCTEXT("WaitNear", "Waiting for Noa’s iPhone");
			C.Label(Waiting.ToString(), X + 6.f, Y + 322.f, 14.f, Gold, TEXT("Medium"));
		}
		break;
	}
	default: break;
	}
	for (int32 I = 0; I < Items.Num(); ++I) DrawChoice(C, X, Y, I);
	return C.Layer;
}

#undef LOCTEXT_NAMESPACE
