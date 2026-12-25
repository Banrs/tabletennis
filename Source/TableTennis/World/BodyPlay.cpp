#include "World/BodyPlay.h"

#include "HAL/IConsoleManager.h"
#include "Misc/ConfigCacheIni.h"

#define LOCTEXT_NAMESPACE "BodyPlay"

DEFINE_LOG_CATEGORY_STATIC(LogStepCamera, Log, All);

namespace Rally
{
	namespace
	{
		const TCHAR* Section = TEXT("Rally");
		/** A short pause keeps the camera ready. A long one turns it off. */
		constexpr double PauseGrace = 12.;
	}

	FBodyPlay::FBodyPlay(FMake InMake, bool bInKeeps) : Make(MoveTemp(InMake)), bKeeps(bInKeeps)
	{
		if (!Make)
		{
			Make = [](const FBodyTracker& Tracker) -> TUniquePtr<IBodyCamera>
			{
#if !UE_BUILD_SHIPPING
				if (TUniquePtr<IBodyCamera> Script = MakeScriptedCamera(Tracker)) return Script;
#endif
				return MakeBodyCamera();
			};
		}
		Load();
	}

	FBodyPlay::~FBodyPlay()
	{
		Halt();
	}

	void FBodyPlay::Load()
	{
		if (!bKeeps) return;
		GConfig->GetBool(Section, TEXT("StepCamera"), bOn, GGameUserSettingsIni);
		GConfig->GetString(Section, TEXT("StepCameraDevice"), Wanted, GGameUserSettingsIni);
		GConfig->GetBool(Section, TEXT("StepCameraMirrored"), Track.bMirrored, GGameUserSettingsIni);
		for (int32 P = 0; P < 2; ++P)
		{
			GConfig->GetDouble(Section, P ? TEXT("StepLength2") : TEXT("StepLength1"), Track.Step[P], GGameUserSettingsIni);
			Track.Step[P] = FMath::Clamp(Track.Step[P], .28, .60);
		}
	}

	void FBodyPlay::Save() const
	{
		if (!bKeeps) return;
		GConfig->SetBool(Section, TEXT("StepCamera"), bOn, GGameUserSettingsIni);
		GConfig->SetString(Section, TEXT("StepCameraDevice"), *Wanted, GGameUserSettingsIni);
		GConfig->SetBool(Section, TEXT("StepCameraMirrored"), Track.bMirrored, GGameUserSettingsIni);
		GConfig->SetDouble(Section, TEXT("StepLength1"), Track.Step[0], GGameUserSettingsIni);
		GConfig->SetDouble(Section, TEXT("StepLength2"), Track.Step[1], GGameUserSettingsIni);
		GConfig->Flush(false, GGameUserSettingsIni);
	}

	void FBodyPlay::Halt()
	{
		if (bRunning && Pace.Rate > 0.)
		{
			UE_LOG(LogStepCamera, Display, TEXT("Step camera: %.0f pictures a second, %.0f ms from picture to pose, %.0f ms of that finding it"),
				Pace.Rate, 1000. * Pace.Delay, 1000. * Pace.Work);
		}
		Pace = {};
		if (Camera) Camera->Stop();
		bRunning = false;
	}

	void FBodyPlay::Begin(int32 Players, bool bGuided)
	{
		// Keep the places of a setup that was just done for the same people.
		if (!bGuided && Track.IsReady() && Track.NumPlayers() == Players) return;
		Checked = Players;
		Track.Begin(Players);
		Track.BeginSetup(bGuided);
		bSaved = !bGuided;
	}

	void FBodyPlay::Update(double Time, int32 InPlayers, bool bPaused)
	{
		if (!bPaused) PausedAt = -1.;
		else if (PausedAt < 0.) PausedAt = Time;
		const bool bRests = bPaused && Time - PausedAt > PauseGrace;
		if (InPlayers != Playing)
		{
			Playing = InPlayers;
			if (Playing && bOn && !bPage) Begin(Playing, false);
		}
		Seen = EBodySight::Waiting;
		if (!bOn || (!bPage && (!Playing || bRests)))
		{
			if (bRunning) Halt();
			Now = EBodyState::Off;
			return;
		}
		if (!bMade)
		{
			bMade = true;
			Camera = Make(Track);
		}
		if (!Camera)
		{
			Now = EBodyState::Unavailable;
			return;
		}
		if (bRunning && bPage && !bMayAsk)
		{
			// A match started it quietly. The page may ask.
			bMayAsk = true;
			Camera->Start(Wanted, true);
		}
		if (!bRunning)
		{
			bRunning = true;
			bMayAsk = bPage;
			if (Track.NumPlayers() != (bPage ? Checked : Playing)) Begin(bPage ? Checked : Playing, bPage);
			Camera->Start(Wanted, bPage);
		}
		FSeenFrame Frame;
		while (Camera->Take(Frame)) Track.See(Frame);
		if (const FString Current = Camera->Current(); Current != Using)
		{
			Using = Current;
			Names = Camera->List();
		}
		if (const FCameraPace Fresh = Camera->Pace(); Fresh.Rate > 0.) Pace = Fresh;
		Seen = Track.Sight(Time);
		switch (Camera->State())
		{
		case ECameraState::Off: Now = bPage ? EBodyState::Starting : EBodyState::Denied; break;
		case ECameraState::Asking: Now = EBodyState::Asking; break;
		case ECameraState::Denied: Now = EBodyState::Denied; break;
		case ECameraState::Missing: Now = EBodyState::NoCamera; break;
		case ECameraState::Starting: Now = EBodyState::Starting; break;
		case ECameraState::Stalled: Now = EBodyState::Stalled; break;
		case ECameraState::Running:
			Now = Seen == EBodySight::Waiting ? EBodyState::Starting :
				Track.IsReady() && (Seen == EBodySight::Good || Seen == EBodySight::Edge) ? EBodyState::Ready :
				// A step to the side may well end near the edge. The middle may not.
				Seen == EBodySight::Good || (Seen == EBodySight::Edge && Track.Setup() != EBodySetup::Stand) ? EBodyState::Checking : EBodyState::View;
			break;
		}
		if (Track.IsReady() && !bSaved)
		{
			bSaved = true;
			Save();
		}
	}

	FBodyInput FBodyPlay::At(int32 Player, double Time)
	{
		if (!bRunning || !Playing || Player < 0 || Player >= Track.NumPlayers())
		{
			if (Player >= 0 && Player < 2) Weights[Player] = Sides[Player] = 0.;
			return {};
		}
		LastRead = FMath::Max(LastRead, Time);
		const FBodyReading Read = Track.Read(Player, LastRead);
		Weights[Player] = Read.Weight;
		Sides[Player] = Read.Side;
		return { Read.Side, Read.Back, Read.Weight };
	}

	void FBodyPlay::Swing(int32 Player, const FVector& HandVelocity)
	{
		Track.SetSwing(Player, FMath::SmoothStep(.8, 2.4, HandVelocity.Size()));
	}

	void FBodyPlay::Rest(int32 Player, double Seconds)
	{
		if (bRunning && !bPage) Track.Rest(Player, Seconds);
	}

	void FBodyPlay::Recentre(int32 Player)
	{
		// The tap that leaves the page may come from the end of the last step.
		if (bRunning && !bPage) Track.Recentre(Player);
	}

	void FBodyPlay::OpenPage()
	{
		bPage = true;
		if (Playing) Checked = Playing;
		if (bOn && (!Track.IsReady() || Track.NumPlayers() != Checked)) Begin(Checked, true);
	}

	void FBodyPlay::ClosePage()
	{
		if (!bPage) return;
		bPage = false;
		// An unfinished setup becomes the quiet one, which only needs the players to stand still for a moment.
		// So does one for another number of people than are playing.
		if (bOn && (!Track.IsReady() || (Playing && Track.NumPlayers() != Playing))) Begin(Playing ? Playing : Checked, false);
	}

	void FBodyPlay::SetOn(bool bInOn)
	{
		if (bOn == bInOn) return;
		bOn = bInOn;
		Save();
		if (bOn) Begin(Checked, true);
		else Halt();
	}

	void FBodyPlay::StartAgain()
	{
		if (!bOn) return;
		Begin(Checked, true);
		if (bRunning && Camera && Now != EBodyState::Checking && Now != EBodyState::Ready && Now != EBodyState::View) Camera->Start(Wanted, bPage);
	}

	void FBodyPlay::SetPagePlayers(int32 InPlayers)
	{
		Checked = FMath::Clamp(InPlayers, 1, 2);
		StartAgain();
	}

	void FBodyPlay::NextCamera(int32 Direction)
	{
		if (!Camera) return;
		Names = Camera->List();
		if (Names.IsEmpty()) return;
		int32 At = Names.IndexOfByPredicate([this](const FCameraName& Name) { return Name.Id == Wanted; });
		if (At == INDEX_NONE)
		{
			At = FMath::Max(0, Names.IndexOfByPredicate([this](const FCameraName& Name) { return Name.Id == Using; }));
		}
		if (Names.Num() < 2) return;
		Wanted = Names[(At + Direction + Names.Num()) % Names.Num()].Id;
		// Another camera stands somewhere else, and may not mirror.
		Track.bMirrored = false;
		Save();
		Begin(Checked, true);
		if (bRunning) Camera->Start(Wanted, bPage);
	}

	FText FBodyPlay::CameraName() const
	{
		const FCameraName* Found = Names.FindByPredicate([this](const FCameraName& Name) { return Name.Id == (Using.IsEmpty() ? Wanted : Using); });
		return Found ? FText::FromString(Found->Name) : LOCTEXT("Usual", "Automatic");
	}

	void FBodyPlay::Say(FText& Title, FText& Detail) const
	{
		const bool bTwo = Track.NumPlayers() > 1;
		switch (Now)
		{
		case EBodyState::Off:
			Title = LOCTEXT("OffTitle", "Your steps can move your player");
			Detail = LOCTEXT("OffDetail", "The camera watches you, and small steps are enough. The game still helps with the footwork.");
			return;
		case EBodyState::Unavailable:
			Title = LOCTEXT("NoneTitle", "No camera in this run");
			Detail = LOCTEXT("NoneDetail", "Footwork stays automatic.");
			return;
		case EBodyState::Asking:
			Title = LOCTEXT("AskTitle", "Allow the camera");
			Detail = LOCTEXT("AskDetail", "macOS is asking for your permission in another window.");
			return;
		case EBodyState::Denied:
			Title = LOCTEXT("DeniedTitle", "Camera access is off");
			Detail = LOCTEXT("DeniedDetail", "Open System Settings, Privacy & Security, Camera. Turn on this game, then start it again.");
			return;
		case EBodyState::NoCamera:
			Title = LOCTEXT("MissingTitle", "No camera found");
			Detail = LOCTEXT("MissingDetail", "Connect one, or close another app that is using it.");
			return;
		case EBodyState::Starting:
			Title = LOCTEXT("StartTitle", "Starting the camera");
			Detail = LOCTEXT("StartDetail", "This takes a second or two.");
			return;
		case EBodyState::Stalled:
			Title = LOCTEXT("StallTitle", "No picture");
			Detail = LOCTEXT("StallDetail", "Check that the lid is open and nothing covers the camera.");
			return;
		case EBodyState::Ready:
			Title = LOCTEXT("ReadyTitle", "Ready");
			Detail = LOCTEXT("ReadyDetail", "Go back to the middle. Your player goes with your steps now.");
			return;
		case EBodyState::View:
			switch (Seen)
			{
			case EBodySight::Dark:
				Title = LOCTEXT("DarkTitle", "Too dark");
				Detail = LOCTEXT("DarkDetail", "Turn on a light in front of you, or face a window.");
				return;
			case EBodySight::Missing:
				Title = LOCTEXT("OneTitle", "Only one of you is in view");
				Detail = LOCTEXT("OneDetail", "Stand side by side with an arm’s length between you.");
				return;
			case EBodySight::Close:
				Title = LOCTEXT("CloseTitle", "Too close");
				Detail = LOCTEXT("CloseDetail", "Step back until your hips are in view, about 2 metres from the camera.");
				return;
			case EBodySight::Far:
				Title = LOCTEXT("FarTitle", "Too far away");
				Detail = LOCTEXT("FarDetail", "Come closer. Between 2 and 3 metres works well.");
				return;
			case EBodySight::Edge:
				Title = LOCTEXT("EdgeTitle", "Near the edge");
				Detail = LOCTEXT("EdgeDetail", "Move toward the middle of the picture, so there is room for a step on both sides.");
				return;
			default:
				Title = LOCTEXT("NobodyTitle", "Nobody in view");
				Detail = LOCTEXT("NobodyDetail", "Stand in front of the camera with your head and hips in view, 2 to 3 metres away.");
				return;
			}
		case EBodyState::Checking:
			switch (Track.Setup())
			{
			case EBodySetup::Right:
				Title = LOCTEXT("RightTitle", "Step to your right");
				Detail = bTwo ? LOCTEXT("RightTwo", "Both of you, one comfortable step into the gold. Then stay there.") : LOCTEXT("RightDetail", "One comfortable step into the gold. Then stay there.");
				return;
			case EBodySetup::Left:
				Title = LOCTEXT("LeftTitle", "Now to your left");
				Detail = bTwo ? LOCTEXT("LeftTwo", "Both of you, past the middle and into the gold on the other side. Then stay there.") : LOCTEXT("LeftDetail", "Past the middle and into the gold on the other side. Then stay there.");
				return;
			default:
				Title = LOCTEXT("StandTitle", "Stand in the middle");
				Detail = bTwo ? LOCTEXT("StandTwo", "Side by side, Noa on the left and Teo on the right. Stand still for a moment.") : LOCTEXT("StandDetail", "Where you want to play, with room for a step on both sides. Stand still for a moment.");
				return;
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
