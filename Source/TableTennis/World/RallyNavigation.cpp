#include "World/RallyCourt.h"

#if !UE_BUILD_SHIPPING
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "World/RallyMenu.h"

using namespace Rally;

// Rally.ReviewUI runs in the packaged Development game as well as the editor.
// Keep it with the other diagnostics since the game target omits Tests/.
// The fixed 60 Hz replay uses Slate and Enhanced Input without system events.
void ARallyCourt::ReviewNavigation(int32 Mode)
{
	if (!Menu) return;
	const auto Key = [this](FKey Which)
	{
		Menu->OnKeyDown(FGeometry(), FKeyEvent(Which, FModifierKeysState(), 0, false, 0, 0));
	};
	const auto Select = [&](int32 Down)
	{
		for (int32 I = 0; I < Down; ++I) Key(EKeys::Down);
		Key(EKeys::Enter);
	};
	const auto PlayKey = [this](FKey Which, bool bDown)
	{
		if (auto* PC = GetWorld()->GetFirstPlayerController())
		{
			PC->InputKey(FInputKeyEventArgs::CreateSimulated(Which, bDown ? IE_Pressed : IE_Released, bDown ? 1.f : 0.f));
		}
	};
	if (Mode == 2 || Mode == 3)
	{
		// Without a renderer Slate doesn't tick the pairing page. Wait
		// on the title screen for real, calibrated handsets so the same
		// menu choice can go straight into the match.
		static const bool bHeadless = FParse::Param(FCommandLine::Get(), TEXT("nullrhi"));
		const bool bSelect = bHeadless ? bDemo && IsPhoneReady(0) && (Mode == 3 || IsPhoneReady(1)) : TraceFrame == 15;
		if (bSelect) Select(Mode == 2 ? 1 : 0);
		return;
	}
	const auto Expect = [this](bool bOK, const TCHAR* What)
	{
		if (!bOK)
		{
			UE_LOG(LogTemp, Error, TEXT("Rally UI failed at %d, expected %s"), TraceFrame, What);
		}
		else
		{
			UE_LOG(LogTemp, Display, TEXT("Rally UI verified %s"), What);
		}
	};
	if (TraceFrame > 941 && TraceFrame < 1120 && Practising())
	{
		const auto& Plan = Match->Bodies[0].Plan;
		if (Plan.bValid && !Inputs[0].Swing.Id && Match->Real(Plan.Time) < .065)
			PlayKey(EKeys::I, true);
	}
	switch (TraceFrame)
	{
	case 15: Expect(Menu->GetPage() == ERallyPage::Title && bDemo, TEXT("title")); break;
	case 32: Select(0); break;
	case 54: Expect(Menu->GetPage() == ERallyPage::Pair, TEXT("solo pairing")); break;
	case 62: Key(EKeys::Escape); Select(1); break;
	case 88: Expect(Menu->GetPage() == ERallyPage::Pair, TEXT("local pairing")); break;
	case 92: Key(EKeys::Escape); Select(3); break;
	case 118: Expect(Menu->GetPage() == ERallyPage::Help, TEXT("help")); break;
	case 122: Key(EKeys::Enter); Select(4); break;
	case 148: Expect(Menu->GetPage() == ERallyPage::Settings, TEXT("settings")); break;
	case 152: Key(EKeys::Escape); Select(0); Select(0); break;
	case 172:
		Expect(!IsMenuOpen() && bKeyboard && Match->WaitingForToss(), TEXT("keyboard mode"));
		// Give Teo match point. Let the simulation finish the point, award
		// the game and open its own results page.
		Match->Score[1] = Match->TargetScore() - 1;
		break;
	case 184: PlayKey(EKeys::SpaceBar, true); break;
	case 186: PlayKey(EKeys::SpaceBar, false); break;
	case 211: Expect(Match->Phase == EPhase::Toss, TEXT("toss")); break;
	case 230: PlayKey(EKeys::Up, true); break;
	case 232: PlayKey(EKeys::Up, false); break;
	case 253: Expect(Match->Phase == EPhase::Rally && Match->RallyLength, TEXT("serve")); break;
	case 269: PlayKey(EKeys::P, true); break;
	case 271: PlayKey(EKeys::P, false); break;
	case 293: Expect(Menu->GetPage() == ERallyPage::Pause && GetWorld()->IsPaused(), TEXT("pause")); break;
	case 305: Key(EKeys::Escape); break;
	case 313: Expect(!IsMenuOpen() && !GetWorld()->IsPaused(), TEXT("resume")); break;
	case 765:
		Expect(Menu->GetPage() == ERallyPage::Results && IsGameOver() &&
			GetScore(1) == Match->TargetScore() && GetScore(0) == 0, TEXT("match point and results"));
		break;
	case 790: Key(EKeys::Enter); break;
	case 814: Expect(!IsMenuOpen() && !IsGameOver() && !GetScore(1) && bKeyboard, TEXT("play again")); break;
	case 828: PlayKey(EKeys::P, true); break;
	case 830: PlayKey(EKeys::P, false); break;
	case 858: Select(5); break;
	case 890: Expect(bDemo && Menu->GetPage() == ERallyPage::Title, TEXT("back to title")); break;
	case 902: Select(2); break;
	case 925: Expect(Menu->GetPage() == ERallyPage::Pair, TEXT("practice pairing")); Select(0); break;
	case 941:
		Expect(!IsMenuOpen() && Practising() && bKeyboard && Match->Server == 1, TEXT("practice receiver"));
		PlayKey(EKeys::S, true);
		break;
	case 1050: Expect(Match->Hitter == 1 && Match->Bodies[0].Plan.bUnderspin, TEXT("practice cut")); break;
	case 1120: PlayKey(EKeys::I, false); PlayKey(EKeys::S, false); break;
	case 1150: Expect(GetScore(0) == 1 && Match->ReturnSpin > 35., TEXT("practice loop landed")); break;
	case 1162: PlayKey(EKeys::P, true); break;
	case 1164: PlayKey(EKeys::P, false); break;
	case 1185:
		Expect(Menu->GetPage() == ERallyPage::Pause && GetWorld()->IsPaused(), TEXT("pause practice"));
		Select(1);
		break;
	case 1208:
		Expect(!IsMenuOpen() && Practising() && bKeyboard && !GetScore(0) && !GetScore(1) &&
			Match->Server == 1 && Match->ReturnSpin == 0., TEXT("reset practice and feed"));
		break;
	case 1218: PlayKey(EKeys::P, true); break;
	case 1220: PlayKey(EKeys::P, false); break;
	case 1245: Select(5); break;
	case 1274: Expect(bDemo && Menu->GetPage() == ERallyPage::Title && !Practising(), TEXT("leave practice")); break;
	default: break;
	}
}
#endif
