#include "World/BodyPlay.h"
#include "World/RallyCourt.h"
#include "World/RallyHud.h"
#include "World/RallyMenu.h"
#include "World/RallyStyle.h"

#define LOCTEXT_NAMESPACE "StepPage"

using namespace Rally;
using namespace Rally::UI;

namespace
{
	/** What a player can read from where they stand, 2 to 3 metres away. */
	constexpr float FarText = 38.f;

	const EJoint Bones[][2] = {
		{ EJoint::Head, EJoint::Neck }, { EJoint::Neck, EJoint::Root },
		{ EJoint::Neck, EJoint::LeftShoulder }, { EJoint::LeftShoulder, EJoint::LeftElbow }, { EJoint::LeftElbow, EJoint::LeftWrist },
		{ EJoint::Neck, EJoint::RightShoulder }, { EJoint::RightShoulder, EJoint::RightElbow }, { EJoint::RightElbow, EJoint::RightWrist },
		{ EJoint::Root, EJoint::LeftHip }, { EJoint::LeftHip, EJoint::LeftKnee }, { EJoint::LeftKnee, EJoint::LeftAnkle },
		{ EJoint::Root, EJoint::RightHip }, { EJoint::RightHip, EJoint::RightKnee }, { EJoint::RightKnee, EJoint::RightAnkle } };

	/** Joints only. The picture itself never gets here. */
	void Figure(FCourtCanvas& C, const FSeenBody& Body, FVector2f Middle, float Height, float Right, FLinearColor Colour, float Thick)
	{
		const auto Place = [&](EJoint Joint) { return Middle + FVector2f(float(Body[Joint].At.X) * Right, -float(Body[Joint].At.Y)) * Height; };
		for (const auto& Bone : Bones)
			if (FMath::Min(Body[Bone[0]].Confidence, Body[Bone[1]].Confidence) > .15) C.Line({ Place(Bone[0]), Place(Bone[1]) }, Colour, Thick);
		if (Body[EJoint::Head].Confidence > .15)
		{
			const FVector2f Head = Place(EJoint::Head);
			const float R = 1.9f * Thick;
			C.Box(Head.X - R, Head.Y - R, 2.f * R, 2.f * R, Colour, R);
		}
	}

	/** The floor from above: the middle, how far a step has to go to each side, and where everybody is. */
	void Floor(FCourtCanvas& C, const FBodyTracker& Track, float Centre, float Y, float Half)
	{
		constexpr double Reach = .60;
		const EBodySetup Stage = Track.Setup();
		const auto Tint = [Stage](EBodySetup Part)
		{
			return Stage == Part ? Gold : Stage > Part ? Fade(Foam, .55f) : Fade(Paper, .16f);
		};
		double Goal = 0.;
		for (int32 P = 0; P < Track.NumPlayers(); ++P) Goal = FMath::Max(Goal, Track.Goal(P));
		const float Near = Half * float(FMath::Min(Goal / Reach, .9));
		C.Box(Centre - Half, Y - 1.f, 2.f * Half, 2.f, Fade(Paper, .30f), 1.f);
		C.Box(Centre - 9.f, Y - 9.f, 18.f, 18.f, Tint(EBodySetup::Stand), 4.f);
		C.Box(Centre + Near, Y - 9.f, Half - Near, 18.f, Tint(EBodySetup::Right), 4.f);
		C.Box(Centre - Half, Y - 9.f, Half - Near, 18.f, Tint(EBodySetup::Left), 4.f);
		if (Stage == EBodySetup::Stand) return;
		for (int32 P = 0; P < Track.NumPlayers(); ++P)
		{
			const float At = Centre + Half * float(FMath::Clamp(Track.Offset(P) / Reach, -1., 1.));
			C.Box(At - 14.f, Y - 14.f, 28.f, 28.f, Navy, 14.f);
			C.Box(At - 11.f, Y - 11.f, 22.f, 22.f, P ? Foam : Coral, 11.f);
		}
	}
}

FText SRallyMenu::StepValue(EChoice Choice) const
{
	const FBodyPlay* Feet = Court.IsValid() ? Court->GetSteps() : nullptr;
	if (!Feet) return FText::GetEmpty();
	switch (Choice)
	{
	case EChoice::Steps:
	case EChoice::UseCamera: return Feet->IsOn() ? LOCTEXT("On", "On") : LOCTEXT("Off", "Off");
	case EChoice::Camera: return Feet->CameraName();
	case EChoice::People: return FText::AsNumber(Feet->PagePlayers());
	default: return FText::GetEmpty();
	}
}

void SRallyMenu::StepChoice(EChoice Choice, int32 Direction)
{
	FBodyPlay* Feet = Court.IsValid() ? Court->GetSteps() : nullptr;
	if (!Feet) return;
	switch (Choice)
	{
	case EChoice::UseCamera:
	{
		Feet->SetOn(!Feet->IsOn());
		// The other rows come and go with it. Stay on this one.
		const float Was = Shown;
		Open(ERallyPage::Steps);
		Shown = Was;
		break;
	}
	case EChoice::Camera: Feet->NextCamera(Direction); break;
	case EChoice::People: Feet->SetPagePlayers(3 - Feet->PagePlayers()); break;
	case EChoice::StartAgain: Feet->StartAgain(); break;
	default: break;
	}
}

void SRallyMenu::DrawSteps(FCourtCanvas& C, float X, float Y) const
{
	const FBodyPlay* Feet = Court->GetSteps();
	if (!Feet) return;
	C.Label(LOCTEXT("Heading", "STEP CAMERA").ToString(), X, Y + 179, 46.f, Paper, TEXT("BlackItalic"), 0.f, -22);
	const auto Note = [&](float At, const FText& Text, FLinearColor Colour) { C.Label(Text.ToString(), X + 2.f, Y + At, 16.f, Colour, TEXT("Medium"), 0.f, 0, 420.f); };
	Note(252, LOCTEXT("What1", "Step in your room and your player steps too."), Paper);
	Note(278, LOCTEXT("What2", "Before you serve, step to pick your spot."), Paper);
	Note(304, LOCTEXT("What3", "Stand still and the game does the footwork."), Paper);
	Note(346, LOCTEXT("How1", "Put this Mac at table height, facing you."), Quiet);
	Note(372, LOCTEXT("How2", "Stand 2 to 3 metres away with your hips in view."), Quiet);
	Note(398, LOCTEXT("How3", "Light should fall on you, not come from behind."), Quiet);
	Note(440, LOCTEXT("Private1", "Pictures stay in this Mac’s memory."), Foam);
	Note(466, LOCTEXT("Private2", "Nothing is saved or sent."), Foam);

	FText Title, Detail;
	Feet->Say(Title, Detail);
	const EBodyState State = Feet->State();
	const bool bReady = State == EBodyState::Ready, bWorks = bReady || State == EBodyState::Checking || State == EBodyState::Off;
	const FBodyTracker& Track = Feet->Tracker();

	const float Left = X + 476.f, Wide = FMath::Max(300.f, C.W - Left - 56.f);
	const float Top = Y + 168.f, High = 644.f;
	C.Box(Left, Top, Wide, High, Fade(Navy, .93f), 6.f);
	C.Box(Left, Top, Wide, 4.f, bReady ? Foam : Gold);
	const float Centre = Left + .5f * Wide;
	const double Now = FPlatformTime::Seconds();
	const FSeenFrame& Frame = Track.Last();
	const float Tall = FMath::Min(370.f, (Wide - 48.f) / float(FMath::Max(1., Frame.Width)));
	const FVector2f Middle(Centre, Top + 24.f + 185.f);
	const float Half = .5f * Tall * float(Frame.Width);
	if (Feet->IsOn() && (bWorks || State == EBodyState::View) && Now - Frame.Taken < 1.)
	{
		// Drawn like a mirror, so the player's right is on the right.
		const float Right = Track.bMirrored ? 1.f : -1.f;
		C.Box(Middle.X - Half, Middle.Y - .5f * Tall, 2.f * Half, Tall, Fade(Paper, .05f), 4.f);
		for (const FSeenBody& Body : Frame.Bodies)
		{
			const FLinearColor Colour = &Body == Track.Seen(0) ? Coral : &Body == Track.Seen(1) ? Foam : Fade(Quiet, .45f);
			Figure(C, Body, Middle, Tall, Right, Colour, 5.f);
		}
	}
	else C.Sun(Centre - 60.f, Middle.Y - 40.f, 120.f, Fade(Gold, .5f));
	if (State == EBodyState::Checking || bReady)
	{
		const EBodySetup Stage = Track.Setup();
		if (Stage == EBodySetup::Right || Stage == EBodySetup::Left)
		{
			const float Way = Stage == EBodySetup::Right ? 1.f : -1.f;
			const float Slide = 10.f * float(FMath::Abs(FMath::Sin(3.2 * Now)));
			const float Tip = Middle.X + Way * (Half - 34.f + Slide);
			C.Line({ { Tip - Way * 26.f, Middle.Y - 30.f }, { Tip, Middle.Y }, { Tip - Way * 26.f, Middle.Y + 30.f } }, Gold, 9.f);
		}
		Floor(C, Track, Centre, Top + 424.f, FMath::Min(300.f, .5f * Wide - 40.f));
		constexpr int32 Parts = int32(EBodySetup::Done);
		const FText Where = !bReady ? FText::Format(LOCTEXT("Part", "{0} OF {1}"), int32(Stage) + 1, Parts) :
			Court->IsPhoneReady(0) ? LOCTEXT("EndPhone", "TAP YOUR PHONE TO FINISH") : LOCTEXT("EndKey", "PRESS ESC TO FINISH");
		C.Label(Where.ToString(), Centre, Top + 460.f, 14.f, bReady ? Foam : Gold, TEXT("Black"), .5f, 112);
		// One bar for each part.
		const float Long = (Wide - 68.f - 10.f * (Parts - 1)) / Parts;
		for (int32 I = 0; I < Parts; ++I)
		{
			const float Bar = Left + 34.f + I * (Long + 10.f);
			const float Done = I < int32(Stage) ? 1.f : I == int32(Stage) ? float(Track.Progress()) : 0.f;
			C.Box(Bar, Top + High - 30.f, Long, 6.f, Fade(Paper, .14f), 3.f);
			if (Done > 0.f) C.Box(Bar, Top + High - 30.f, Long * Done, 6.f, Done < 1.f ? Gold : Foam, 3.f);
		}
	}
	C.Label(Title.ToString(), Centre, Top + 500.f, FarText, bReady ? Foam : bWorks ? Paper : Gold, TEXT("BlackItalic"), .5f, -10, Wide - 40.f);
	// Two lines at most, split near the middle.
	FString First = Detail.ToString(), Second;
	if (First.Len() > 46)
	{
		int32 Cut = INDEX_NONE;
		for (int32 I = 1; I < First.Len() - 1; ++I)
			if (First[I] == TEXT(' ') && (Cut == INDEX_NONE || FMath::Abs(I - First.Len() / 2) < FMath::Abs(Cut - First.Len() / 2))) Cut = I;
		if (Cut != INDEX_NONE)
		{
			Second = First.Mid(Cut + 1);
			First.LeftInline(Cut);
		}
	}
	C.Label(First, Centre, Top + 550.f, 22.f, Paper, TEXT("Medium"), .5f, 0, Wide - 40.f);
	if (!Second.IsEmpty()) C.Label(Second, Centre, Top + 582.f, 22.f, Paper, TEXT("Medium"), .5f, 0, Wide - 40.f);
}

void URallyHud::StepMark(FCourtCanvas& C) const
{
	const FBodyPlay* Feet = Court->GetSteps();
	if (!Feet || !Feet->IsPlaying() || !Feet->IsOn() || Player < 0 || Player > 1 || Court->IsGameOver()) return;
	const EBodyState State = Feet->State();
	if (State == EBodyState::Off || State == EBodyState::Unavailable) return;
	const float Trust = float(Feet->Trust(Player));
	const float X = 40.f, Y = C.H - 44.f;
	const FLinearColor Colour = FMath::Lerp(Fade(Gold, .85f), Fade(Foam, .75f), Trust);
	// A small person on a line as long as a full step to each side.
	const float At = X + 34.f + 26.f * float(Feet->Side(Player)) * Trust;
	C.Box(X, Y + 13.f, 68.f, 2.f, Fade(Paper, .30f), 1.f);
	C.Box(At - 3.5f, Y - 16.f, 7.f, 7.f, Colour, 3.5f);
	C.Box(At - 5.f, Y - 7.f, 10.f, 18.f, Colour, 4.f);
	if (Trust > .3f) return;
	const bool bWaits = State == EBodyState::Checking || State == EBodyState::Starting || State == EBodyState::Ready;
	const FText Words = State == EBodyState::Checking ? LOCTEXT("MarkStand", "Stand still a moment") :
		State == EBodyState::View ? (Feet->Sight() == EBodySight::Dark ? LOCTEXT("MarkDark", "Too dark") : Feet->Sight() == EBodySight::Close ? LOCTEXT("MarkClose", "Step back a little") : LOCTEXT("MarkView", "Step into view")) :
		State == EBodyState::Denied || State == EBodyState::NoCamera || State == EBodyState::Stalled ? LOCTEXT("MarkNone", "No camera") : FText::GetEmpty();
	if (!Words.IsEmpty()) C.Label(Words.ToString(), X + 84.f, Y + 1.f, 14.f, Fade(bWaits ? Paper : Gold, .85f * (1.f - Trust / .3f)), TEXT("Bold"));
}

#undef LOCTEXT_NAMESPACE
