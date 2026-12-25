#include "World/RallyCourt.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/CommandLine.h"
#include "World/BodyPlay.h"
#include "World/ContactFeedback.h"
#include "World/RallyAnim.h"
#include "World/RallyBallPath.h"
#include "World/RallyEffects.h"
#include "World/RallyFootShadows.h"
#include "World/RallyHud.h"
#include "World/RallyMenu.h"
#include "World/RallyPlayer.h"
#include "World/RallyPlayerController.h"

using namespace Rally;

DEFINE_LOG_CATEGORY_STATIC(LogRallyCourt, Log, All);

#if !UE_BUILD_SHIPPING
static TAutoConsoleVariable<int32> CVarAutoplay(TEXT("Rally.Autoplay"), 0, TEXT("Testing only. 1 solo, 2 split screen, 3 backspin practice."));
#endif
static TAutoConsoleVariable<float> CVarBallSpeed(TEXT("Rally.BallSpeed"), 0.f, TEXT("Share of real time the ball flies at, from the next serve on. 0 uses the match's own."));
static TAutoConsoleVariable<int32> CVarRival(TEXT("Rally.Rival"), 1, TEXT("Computer opponent from the next serve. 0 Casual, 1 Club, 2 Expert."));
static TAutoConsoleVariable<int32> CVarRivalStyle(TEXT("Rally.RivalStyle"), 0, TEXT("Playing style from the next serve. 0 All-round, 1 Attacker, 2 Blocker, 3 Defender."));
static TAutoConsoleVariable<int32> CVarPoints(TEXT("Rally.Points"), 0, TEXT("Points to win a game, from the next match on. 0 uses the court's own setting."));

ARallyCourt::ARallyCourt()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PrePhysics;
	// The phones still have to be read while the game is paused.
	PrimaryActorTick.bTickEvenWhenPaused = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("TableCentre"));
	BallMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Ball"));
	BallMesh->SetupAttachment(RootComponent);
	BallMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	BallMesh->SetCastShadow(true);
	BallMesh->SetAffectDynamicIndirectLighting(true);
	BallMesh->SetAffectDistanceFieldLighting(true);
	BallMesh->SetVisibleInRayTracing(true);
	Effects = CreateDefaultSubobject<URallyEffects>(TEXT("Effects"));
	NearPlayerClass = FarPlayerClass = ARallyPlayer::StaticClass();
}

void ARallyCourt::BeginPlay()
{
	Super::BeginPlay();
#if !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(), TEXT("RallyRecordMotion"))) StartMotionRecording();
#endif
	if (Effects->Set && Effects->Set->BallPathMaterial)
	{
		BallPath = NewObject<URallyBallPath>(this);
		BallPath->SetupAttachment(RootComponent);
		BallPath->SetMaterial(0, Effects->Set->BallPathMaterial);
		BallPath->RegisterComponent();
	}
	if (const UStaticMesh* Mesh = BallMesh->GetStaticMesh())
	{
		BallScale = 100. * Court::BallRadius / Mesh->GetBounds().BoxExtent.Z;
		BallMiddle = Mesh->GetBounds().Origin;
	}
	for (int32 P = 0; P < 2; ++P)
	{
		Views[P].Player = P;
		Cameras[P] = GetWorld()->SpawnActor<ACameraActor>();
		UCameraComponent* Lens = Cameras[P]->GetCameraComponent();
		Lens->bConstrainAspectRatio = false;
		// The framing math is horizontal, including a narrow vertical split.
		Lens->bOverrideAspectRatioAxisConstraint = true;
		Lens->SetAspectRatioAxisConstraint(AspectRatio_MaintainXFOV);
		// Keep the character associated with its camera for view-specific presentation.
		FActorSpawnParameters Parameters;
		Parameters.Owner = Cameras[P];
		UClass* Class = P == 0 ? NearPlayerClass.Get() : FarPlayerClass.Get();
		Players.Add(GetWorld()->SpawnActor<ARallyPlayer>(Class ? Class : ARallyPlayer::StaticClass(), FTransform::Identity, Parameters));
		if (ARallyPlayer* Player = Players[P])
		{
			if (const USkeletalMesh* Body = Player->Body->GetSkeletalMeshAsset())
			{
				if (USkeletalMesh* Mounted = PlayerSkins.FindRef(Body->GetFName()))
					Player->Body->SetSkeletalMesh(Mounted);
			}
			if (MatchPaddle) Player->Paddle->SetStaticMesh(MatchPaddle);
			if (ClearSurface) Player->ClearMaterials = { ClearSurface };
			for (FName Name : Player->Body->GetMaterialSlotNames())
			{
				if (UMaterialInterface* Surface = PlayerSurfaces.FindRef(Name))
					Player->Body->SetMaterialByName(Name, Surface);
			}
		}
	}
	if (BallPath)
	{
		URallyFootShadows* Contacts = NewObject<URallyFootShadows>(this);
		Contacts->SetupAttachment(RootComponent);
		Contacts->SetMaterial(0, Effects->Set->BallPathMaterial);
		for (ARallyPlayer* Player : Players)
			if (Player) Contacts->Follow(Player->Body);
		Contacts->RegisterComponent();
	}
	Phones = MakeUnique<FPaddleHost>();
	if (Phones->Start())
	{
		UE_LOG(LogRallyCourt, Display, TEXT("Rally: phones can join on port %d"), Phones->GetPort());
	}
	else
	{
		UE_LOG(LogRallyCourt, Error, TEXT("Rally: could not open the phone connection"));
	}

	Feet = MakeShared<FBodyPlay>();
	APlayerController* Controller = GetWorld()->GetFirstPlayerController();
	if (Controller) Controller->SetViewTarget(Cameras[0]);

	Huds[0] = MakeHud(0, Controller);
	Board = MakeHud(URallyHud::Everyone, Controller);
	if (UGameViewportClient* Viewport = GetWorld()->GetGameViewport())
	{
		SAssignNew(Menu, SRallyMenu, this);
		Viewport->AddViewportWidgetContent(Menu.ToSharedRef(), 10);
	}
	ShowTitle();
	// Spawned athletes share the origin in their bind poses. Place and solve
	// them before the first frame, including a launch that pauses immediately
	// for pairing. No time elapses on the match or animation clocks.
	UpdateWorld(0.f, false);
	for (ARallyPlayer* Player : Players)
	{
		if (!Player || !Player->Body->GetAnimInstance()) continue;
		Player->Body->TickAnimation(0.f, false);
		Player->Body->RefreshBoneTransforms();
	}
}

void ARallyCourt::OpenMenu(ERallyPage Page)
{
	if (!Menu) return;
	if (Page > ERallyPage::Steps) return;
	Menu->Open(Page);
	APlayerController* Controller = GetWorld()->GetFirstPlayerController();
	if (!Controller) return;
	const bool bOpen = Page != ERallyPage::None;
	Controller->SetShowMouseCursor(bOpen);
	if (bOpen)
	{
		FInputModeUIOnly Mode;
		Mode.SetWidgetToFocus(Menu);
		Controller->SetInputMode(Mode);
	}
	else Controller->SetInputMode(FInputModeGameOnly());
}

bool ARallyCourt::IsMenuOpen() const
{
	return Menu && Menu->GetPage() != ERallyPage::None;
}

bool ARallyCourt::NeedsPhone(int32 Player) const
{
	if (bDemo || bAutoplay) return false;
	return Player == 0 ? !bKeyboard : Player == 1 && bTwoPlayers;
}

bool ARallyCourt::IsPhoneReady(int32 Player) const
{
	if (Player < 0 || Player >= 2 || !IsPhoneConnected(Player)) return false;
	const FPhoneInput& Phone = Handsets[Player];
	return Phone.IsReady() && Phone.GetSession() == Phones->GetSession(Player) && Phone.HasSignal(FPlatformTime::Seconds());
}

bool ARallyCourt::CanResume() const
{
	for (int32 P = 0; P < 2; ++P)
	{
		if (NeedsPhone(P) && !IsPhoneReady(P)) return false;
	}
	return true;
}

bool ARallyCourt::Practising() const
{
	return Match && Match->Practising();
}

void ARallyCourt::PlayGame(bool bLocal, bool bUseKeys, bool bPractice)
{
	const bool bAgain = !bDemo && !bPractice && IsGameOver() && bTwoPlayers == bLocal && bKeyboard == bUseKeys;
	if (!SetTwoPlayers(bLocal)) return;
	bDemo = false;
	bKeyboard = bUseKeys && !bLocal;
	if (bAgain)
	{
		const int32 Points = CVarPoints.GetValueOnGameThread();
		Match->Rematch(Points > 0 ? Points : PointsToWin);
		Practice.Cancel();
		for (FPlayerInput& Input : Inputs) Input = {};
		for (FPhoneInput& Phone : Handsets) Phone.DiscardGesture();
		BallFrame.Begin(Match->Ball, BallTurn, 0.);
		LongestRally = 0;
		OutAge = 100.;
		PlaceCamera(0.f);
	}
	else StartMatch(bPractice && !bLocal);
	UGameplayStatics::SetGamePaused(this, false);
	OpenMenu(ERallyPage::None);
}

void ARallyCourt::JoinGame(bool bLocal)
{
	// Only an explicit choice in the pause menu can replace the computer.
	if (!Match || !IsPhoneReady(0) || (bLocal && !IsPhoneReady(1))) return;
	if (!SetTwoPlayers(bLocal)) return;
	Match->SetComputer(!bLocal);
	if (bKeyboard) Match->ChangeControls(0);
	bKeyboard = false;
	PlaceCamera(0.f);
	ResumeGame();
}

void ARallyCourt::PauseGame()
{
	if (bDemo || !Match || IsGameOver() || GetWorld()->IsPaused()) return;
	Practice.Cancel();
	for (FPlayerInput& Input : Inputs) Input = {};
	UGameplayStatics::SetGamePaused(this, true);
	OpenMenu(ERallyPage::Pause);
}

void ARallyCourt::ResumeGame()
{
	if (!CanResume()) return;
	for (FPhoneInput& Phone : Handsets) Phone.DiscardGesture();
	UGameplayStatics::SetGamePaused(this, false);
	OpenMenu(ERallyPage::None);
}

void ARallyCourt::ShowTitle()
{
	UGameplayStatics::SetGamePaused(this, false);
	SetTwoPlayers(false);
	bDemo = true;
	bKeyboard = bAutoplay = false;
	StartMatch();
	OpenMenu(ERallyPage::Title);
}

void ARallyCourt::QuitGame()
{
	UKismetSystemLibrary::QuitGame(this, GetWorld()->GetFirstPlayerController(), EQuitPreference::Quit, false);
}

void ARallyCourt::StartMatch(bool bPractice)
{
	int32 Seed = FPlatformTime::Cycles();
	FParse::Value(FCommandLine::Get(), TEXT("RallySeed="), Seed);
	FMatchTuning Rules;
	Rules.bBackspinPractice = bPractice;
	Rules.bExhibition = (bDemo || bAutoplay) && !bPractice && !FPracticePaddle::CyclesStrokes();
#if !UE_BUILD_SHIPPING
	FString Swings;
	if (bAutoplay && FParse::Value(FCommandLine::Get(), TEXT("RallySwings="), Swings))
	{
		Recorded = {};
		Serving = {};
		Rules.bExhibition &= !Recorded.Load(Swings, Seed);
	}
#endif
	const int32 Points = CVarPoints.GetValueOnGameThread();
	Rules.PointsToWin = Points > 0 ? Points : PointsToWin;
	Match = MakeUnique<FMatch>(Seed, !bTwoPlayers || bAutoplay, Rules);
	BallTurn = FQuat::Identity;
	BallFrame.Begin(Match->Ball, BallTurn, 0.);
	BallShown = 1.f;
	LongestRally = 0;
	OutAge = 100.;
	Guests = {};
	Highlight = {};
	Owed = 0.;
	LastPhase = EPhase::GameOver;
	Practice.Reset(Seed);
	for (int32 P = 0; P < 2; ++P)
	{
		Inputs[P] = {};
		Steps[P] = 0;
		Handsets[P].DiscardGesture();
		if (Players[P]) Players[P]->ResetForMatch();
	}
	PlaceCamera(0.f);
}

URallyHud* ARallyCourt::MakeHud(int32 Player, APlayerController* Owner)
{
	if (!Owner) return nullptr;
	URallyHud* Made = CreateWidget<URallyHud>(Owner, URallyHud::StaticClass());
	Made->Watch(this, Player);
	if (Player == URallyHud::Everyone) Made->AddToViewport(1);
	else Made->AddToPlayerScreen();
	return Made;
}

bool ARallyCourt::SetTwoPlayers(bool bTwo)
{
	if (bTwo == bTwoPlayers) return true;
	if (bTwo)
	{
		SecondView = UGameplayStatics::CreatePlayer(this, -1, true);
		if (!SecondView)
		{
			UE_LOG(LogRallyCourt, Error, TEXT("Could not open the second local view"));
			return false;
		}
		SecondView->SetViewTarget(Cameras[1]);
		Huds[1] = MakeHud(1, SecondView);
	}
	else
	{
		if (Huds[1]) Huds[1]->RemoveFromParent();
		Huds[1] = nullptr;
		if (SecondView) UGameplayStatics::RemovePlayer(SecondView, true);
		SecondView = nullptr;
	}
	bTwoPlayers = Effects->bTwoPeople = bTwo;
	if (Menu) Menu->SetSplitView(bTwo);
	Phones->KeepPlayerOrder(bTwo);
	return true;
}

void ARallyCourt::EndPlay(const EEndPlayReason::Type Reason)
{
#if !UE_BUILD_SHIPPING
	FinishTrace();
#endif
	for (URallyHud* Hud : Huds) if (Hud) Hud->RemoveFromParent();
	if (Board) Board->RemoveFromParent();
	if (Menu && GetWorld()->GetGameViewport()) GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(Menu.ToSharedRef());
	Menu.Reset();
	Feet.Reset();
	if (Phones) Phones->Stop();
	Phones.Reset();
	if (bSharedFinish && GetWorld()->GetGameViewport()) GetWorld()->GetGameViewport()->SetForceDisableSplitscreen(false);
	if (SecondView && Reason != EEndPlayReason::EndPlayInEditor && Reason != EEndPlayReason::Quit) UGameplayStatics::RemovePlayer(SecondView, true);
	Super::EndPlay(Reason);
}

void ARallyCourt::PollControls(float Delta)
{
	FPracticeKeys Keys;
	if (auto* Controller = Cast<ARallyPlayerController>(GetWorld()->GetFirstPlayerController()))
	{
		Keys = Controller->ConsumeKeys();
	}
	FPaddleLinkEvent Link;
	while (Phones->DequeueLinkEvent(Link))
	{
		UE_LOG(LogRallyCourt, Display, TEXT("Paddle %d %s"), Link.Slot + 1,
			Link.Type == EPaddleLinkEventType::Connected ? TEXT("joined") : TEXT("left"));
		if (Link.Type == EPaddleLinkEventType::Connected) Effects->Join();
	}
	FPhoneButtons Edges[2];
	bool bPause = Keys.bPause;
	bool bChoose = false;
	for (int32 P = 0; P < 2; ++P)
	{
		FPhoneInput& Phone = Handsets[P];
		const uint32 Session = Phones->GetSession(P);
		if (Session != Phone.GetSession())
		{
			Phone.Attach(Session);
			if (NeedsPhone(P))
			{
				PauseGame();
				Match->ChangeControls(P, true);
			}
		}
		FPaddleMotionEvent Motion;
		const bool bServing = Match->Server == P && Match->Phase == EPhase::Toss;
		Phone.BeginFrame();
		while (Phones->DequeueMotion(P, Motion))
		{
			Phone.Sample(Motion, bServing);
#if !UE_BUILD_SHIPPING
			if (P == 0 && !RecordingDir.IsEmpty() && Session && Motion.Session == Session) RecordMotion(Motion);
#endif
		}
		FPaddleButtonEvent Button;
		while (Phones->DequeueButton(P, Button)) Phone.Button(Button, Edges[P]);
#if !UE_BUILD_SHIPPING
		// The reader applies button edges after the last sample in this
		// frame. Keep that order for a replay, especially on re-centre.
		if (P == 0 && !RecordingDir.IsEmpty() && (Edges[P].bCentre || Edges[P].bMain || Edges[P].bPause))
			ControlRows += FString::Printf(TEXT("%d,%d,%d,%d\n"), TraceFrame, int32(Edges[P].bCentre),
				int32(Edges[P].bMain), int32(Edges[P].bPause));
#endif
		if (Edges[P].bCentre)
		{
			Effects->Tap();
			if (Feet && Match->Phase != EPhase::Rally) Feet->Recentre(P);
		}
		if (NeedsPhone(P)) bPause |= Edges[P].bPause;
		if (IsMenuOpen() || GetWorld()->IsPaused())
		{
			Phone.DiscardGesture();
			if (bDemo || NeedsPhone(P)) bChoose |= Edges[P].bMain;
		}
	}

	// Navigation consumes the whole tap, even if both players pressed together.
	if (IsMenuOpen())
	{
		if (bPause && Menu->GetPage() == ERallyPage::Pause) ResumeGame();
		else if (bChoose) Menu->Tap();
		return;
	}
	if (bPause || !CanResume())
	{
		PauseGame();
		return;
	}
	if (GetWorld()->IsPaused()) return;
	if (bKeyboard) Practice.Request(Keys, Inputs[0]);
	const double Now = FPlatformTime::Seconds();
	for (int32 P = 0; P < 2; ++P)
	{
		if (!NeedsPhone(P)) continue;
		const bool bMain = !IsGameOver() && (Edges[P].bMain || Inputs[P].bMainPressed);
		Inputs[P] = Handsets[P].Read(Now, FrameSeconds);
		Inputs[P].bMainPressed = bMain;
	}
}

void ARallyCourt::PublishState()
{
	for (int32 P = 0; P < 2; ++P)
	{
		if (!IsPhoneConnected(P)) continue;
		const bool bPlaying = NeedsPhone(P);
		EPaddleState State = EPaddleState::Waiting;
		if (!IsPhoneReady(P)) State = EPaddleState::Recentre;
		else if (bPlaying)
		{
			if (GetWorld()->IsPaused()) State = EPaddleState::Paused;
			else if (IsGameOver()) State = IsMenuOpen() ? EPaddleState::Result : EPaddleState::Waiting;
			else if (Match->Phase == EPhase::Serve)
			{
				if (Match->Server == P) State = EPaddleState::Serve;
			}
			else if (Match->Phase != EPhase::PointOver) State = EPaddleState::Rally;
		}
		Handsets[P].Publish(*Phones, P, State, bPlaying ? Match->Score[P] : 0, bPlaying ? Match->Score[1-P] : 0);
		if (State == EPaddleState::Serve && LastPhase != EPhase::Serve)
		{
			Phones->SendFeedback(P, EPaddleFeedbackKind::YourServe, 0.5f, 0.5f);
		}
	}
	LastPhase = Match->Phase;
}

void ARallyCourt::Tick(float Delta)
{
	Super::Tick(Delta);
	if (!Match) return;
#if !UE_BUILD_SHIPPING
	Trace(Delta);
	if (bDemo && CVarAutoplay.GetValueOnGameThread() > 0)
	{
		bAutoplay = true;
		const int32 Mode = CVarAutoplay.GetValueOnGameThread();
		PlayGame(Mode == 2, Mode == 3, Mode == 3);
	}
#endif
	PollControls(Delta);
	if (Feet)
	{
		// Only people with phones step. A test match does with made-up ones.
		const bool bPeople = !bDemo && !bKeyboard && (!bAutoplay || FBodyPlay::IsScripted());
		Feet->Update(FPlatformTime::Seconds(), !bPeople ? 0 : bTwoPlayers ? 2 : 1, IsMenuOpen() || GetWorld()->IsPaused());
		for (int32 P = 0; P < 2; ++P) Feet->Swing(P, Inputs[P].HandVelocity);
		// A server may stand to one side on purpose. That is a choice of place, not a new home.
		for (int32 P = 0; P < 2; ++P)
			if (Match->Phase == EPhase::GameOver || (Match->Server != P && (Match->Phase == EPhase::Serve || Match->Phase == EPhase::PointOver))) Feet->Rest(P, Delta);
	}
	if (GetWorld()->IsPaused()) Effects->Ambience(false, Match->RallyLength, 0.f, false);
	if (!GetWorld()->IsPaused() && Delta > 0.f)
	{
		FrameSeconds = FMath::Lerp(FrameSeconds, FMath::Clamp(double(Delta), 1. / 144., 1. / 30.), 0.12);
		bool bReplay = false;
#if !UE_BUILD_SHIPPING
		if (bAutoplay && Recorded.IsLoaded())
		{
			// The practice paddle serves. Recorded swings play everything else. Each keeps its own swing count.
			const FPlayerInput Hand = Recorded.Read(*Match, 0, Delta, FrameSeconds);
			const bool bWas = bReplaying;
			bReplay = bReplaying = Match->Phase == EPhase::Rally && Match->RallyLength > 0;
			if (bReplay && !bWas) { Serving = Inputs[0]; Practice.Cancel(); }
			if (bWas && !bReplay) Inputs[0] = Serving;
			if (bReplay) Inputs[0] = Hand;
		}
#endif
		if (bAutoplay && !bReplay && !Match->ComputerPlays(0)) Practice.Demonstrate(*Match, Inputs[0]);
		if (!bDemo && !bAutoplay && !IsMenuOpen() && IsGameOver() && Match->PhaseTime > 2.6)
		{
			OpenMenu(ERallyPage::Results);
		}
		AdvanceMatch(Delta);
	}
	PublishState();
}

void ARallyCourt::AdvanceMatch(float Delta)
{
	if (const float Share = CVarBallSpeed.GetValueOnGameThread(); Share > 0.f) Match->SetBallSpeed(Share);
	if (!bDemo && Match->Phase == EPhase::Serve)
	{
		Match->SetRival(ERivalLevel(FMath::Clamp(CVarRival.GetValueOnGameThread(), 0, 2)),
			ERivalStyle(FMath::Clamp(CVarRivalStyle.GetValueOnGameThread(), 0, 3)));
	}
	Owed = FMath::Min(Owed + Delta, 0.1);
	const double Now = FPlatformTime::Seconds();
	const bool bPhone[] = { NeedsPhone(0), NeedsPhone(1) };
	bool bJumped = false;
	while (Owed >= FMatch::TickSeconds)
	{
		Owed -= FMatch::TickSeconds;
		Practice.Advance(Inputs[0]);
		if (BallPath && Match->Phase == EPhase::Rally) BallPath->Record(Match->Ball);
		const FVector BallBefore = Match->Ball.Position;
		BallFrame.Begin(Match->Ball, BallTurn, Match->BallSeconds(FMatch::TickSeconds));
		const EPhase PreviousPhase = Match->Phase;
		const bool bRematch = IsGameOver();
		// Draw the latest hand pose, but sweep the bat with the motion
		// available at this step, including both sides of a fast reversal.
		FPlayerInput First = bPhone[0] ? Handsets[0].AtStep(Inputs[0], Now, Owed) : Inputs[0];
		FPlayerInput Second = bPhone[1] ? Handsets[1].AtStep(Inputs[1], Now, Owed) : Inputs[1];
		if (Feet)
		{
			First.Body = Feet->At(0, Now - Owed);
			Second.Body = Feet->At(1, Now - Owed);
		}
		Match->Tick(First, Second);
		if (bRematch && !IsGameOver()) LongestRally = 0;
		for (FPlayerInput& Input : Inputs) Input.bMainPressed = false;
		// The dead ball can finish very close to the next server. Even
		// then, never interpolate from its last position into the palm.
		const bool bNewBall = Match->Phase == EPhase::Serve && PreviousPhase != EPhase::Serve;
		if (bNewBall || FVector::DistSquared(BallBefore, Match->Ball.Position) > 0.09)
		{
			BallFrame.Begin(Match->Ball, BallTurn, 0.);
			bJumped = true;
		}
		for (const FMatchEvent& Event : Match->TakeEvents())
		{
			if (Event.FlightTime >= 0.) BallFrame.Impact(Event.FlightTime, Event.Position, Event.SpinAfter);
			Tell(Event);
		}
		BallTurn = BallFrame.EndRotation();
	}
	LongestRally = FMath::Max(LongestRally, Match->RallyLength);
	UpdateWorld(Delta, bJumped);
}

void ARallyCourt::UpdateWorld(float Delta, bool bJumped)
{
#if !UE_BUILD_SHIPPING
	if (bAutoplay && Players[0] && Players[0]->ReadyClip) Survey(Delta);
#endif
	FVector Ball;
	FQuat Orientation;
	BallFrame.Sample(Owed / FMatch::TickSeconds, Match->Ball.Position, Ball, Orientation);
	const bool bPointLive = !bDemo && Match->Phase != EPhase::PointOver && Match->Phase != EPhase::GameOver;
	for (int32 P = 0; P < Players.Num(); ++P)
	{
		if (!Players[P]) continue;
		bool bOwnPose = NeedsPhone(P);
#if !UE_BUILD_SHIPPING
		bOwnPose |= P == 0 && bAutoplay && Recorded.IsLoaded();
#endif
		Players[P]->Follow(*Match, P, bOwnPose ? &Inputs[P] : nullptr, GetActorTransform(), Ball, FMatch::TickSeconds - Owed, Delta);
		Players[P]->SetClear(bPointLive && (P == 0 || bTwoPlayers), Delta);
	}
	for (int32 P = 0; P < FMath::Min(Players.Num(), 2); ++P)
	{
		const URallyAnim* Anim = Players[P] ? Cast<URallyAnim>(Players[P]->Body->GetAnimInstance()) : nullptr;
		if (Anim && Anim->StepsLanded() != Steps[P])
		{
			Steps[P] = Anim->StepsLanded();
			Effects->Step(Players[P]->GetActorLocation(), Match->Bodies[P].Velocity.Size());
		}
	}
	const FVector Drawn = GetActorTransform().TransformPosition(Ball * 100.);
	OutAge += Delta;
	// A new ball grows into the hand instead of appearing there.
	BallShown = bJumped ? 0.f : FMath::Min(1.f, BallShown + Delta / 0.22f);
	if (BallPath)
	{
		if (bJumped || Match->Phase != EPhase::Rally) BallPath->ResetPath();
		BallPath->DrawPath(Ball, BallShown, Delta);
	}
	Effects->Ambience(!bDemo && Match->Phase == EPhase::Rally, Match->RallyLength, Delta, bDemo);
	Guests.Update(*Match, Delta);
	if (UMaterialParameterCollectionInstance* Mood = Crowd ? GetWorld()->GetParameterCollectionInstance(Crowd) : nullptr)
	{
		Mood->SetScalarParameterValue(TEXT("Clap"), float(Guests.Clapping));
		Mood->SetScalarParameterValue(TEXT("Cheer"), float(Guests.Cheering));
		Mood->SetVectorParameterValue(TEXT("Ball"), FLinearColor(Drawn));
	}
	const double Scale = BallScale * FMath::Max(0.01f, FMath::SmoothStep(0.f, 1.f, BallShown));
	if (BallPath) BallPath->PlaceBall(Drawn);
	const FQuat Spun = GetActorQuat() * Orientation;
	// It spins about its middle, so the middle is what has to follow the path.
	BallMesh->SetWorldTransform(FTransform(Spun, Drawn - Spun.RotateVector(BallMiddle * Scale), FVector(Scale)));
	PlaceCamera(Delta);
}

void ARallyCourt::Tell(const FMatchEvent& Event)
{
#if !UE_BUILD_SHIPPING
	if (Event.Kind == EMatchEvent::Contact) TraceContact = FVector2D(Event.Strength, Event.Slip);
#endif
	// A game ends with the winner, wherever the last ball went.
	const ARallyPlayer* Winner = Event.Kind == EMatchEvent::Game && Players.IsValidIndex(Event.Player) ? Players[Event.Player].Get() : nullptr;
	if (BallPath && Event.Kind == EMatchEvent::Strike)
	{
		BallPath->ResetPath();
		BallPath->Burst(Event.Position, Match->Bodies[Event.Player].StrikeNormal, Match->Ball);
	}
	if (BallPath && Event.Kind == EMatchEvent::TableBounce) BallPath->Ripple(Event.Position, Match->LaunchSpeed);
	if (Event.Kind == EMatchEvent::Point) Highlight = FHighlight::From(*Match);
	Effects->Guests(Guests.Hear(*Match, Event), float(Guests.Loudness));
	const bool bOut = Match->PointReason == EPointReason::Long || Match->PointReason == EPointReason::Wide;
	if (Event.Kind == EMatchEvent::FloorBounce && Match->Phase == EPhase::PointOver && bOut && OutAge > Match->PhaseTime + .1)
	{
		OutPlace = Event.Position;
		OutAge = 0.;
	}
	Effects->Show(Event, Winner ? Winner->GetActorLocation() : GetActorTransform().TransformPosition(Event.Position * 100.), Match->Ball.Velocity.Size());
	for (int32 P = 0; P < 2; ++P)
	{
		if (!NeedsPhone(P) || !IsPhoneConnected(P)) continue;
		if (Event.Kind == EMatchEvent::Contact && Event.Player == P)
		{
			const FContactFeedback Hit = FContactFeedback::From(Event.Strength, Event.Slip);
			Phones->SendFeedback(P, EPaddleFeedbackKind::Contact, Hit.Intensity, Hit.Sharpness);
		}
		else if (Event.Kind == EMatchEvent::Whiff && Event.Player == P)
		{
			// A free swing can pass through air before the actual
			// return. Keep its swish, but do not buzz the hand while
			// the ball is playable or double-tap a point already lost.
			if (Match->Phase == EPhase::Toss ||
				(Match->Phase == EPhase::Rally && Match->Bodies[P].Plan.Closes <= 0.))
			{
				Phones->SendFeedback(P, EPaddleFeedbackKind::Miss, 0.2f, 0.1f);
			}
		}
		else if (Event.Kind == EMatchEvent::Point) Phones->SendFeedback(P, Event.Player == P ? EPaddleFeedbackKind::PointWon : EPaddleFeedbackKind::PointLost, 0.6f, 0.4f);
	}
}

void ARallyCourt::PlaceCamera(float Delta)
{
	const FTransform& Court = GetActorTransform();
	// Two phones, one celebration. Keep both players registered for a rematch.
	const bool bFinish = !bDemo && IsGameOver();
	if (bSharedFinish != (bTwoPlayers && bFinish))
	{
		bSharedFinish = bTwoPlayers && bFinish;
		if (UGameViewportClient* Port = GetWorld()->GetGameViewport())
			Port->SetForceDisableSplitscreen(bSharedFinish);
	}
	const bool bSplit = bTwoPlayers && !bSharedFinish;
	int32 Width = 0, Height = 0;
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController()) PC->GetViewportSize(Width, Height);
	// Maintain the designed vertical coverage on wide displays, including an ultrawide split.
	const double Aspect = Height > 0 ? double(Width) / Height : 1.6;
	const double Widen = FMath::Clamp(Aspect / 1.6, 1., 1.85);
	for (int32 P = 0; P < (bSplit ? 2 : 1); ++P)
	{
		FRallyCamera& View = Views[P];
		View.HomeEye = CameraEye;
		View.HomeLook = CameraLook;
		View.HomeFieldOfView = CameraFieldOfView;
		View.Zoom = bSplit ? FRallyCamera::HalfScreen : 1.;
		if (Delta > 0.f) View.Update(*Match, Delta, bDemo);
		else View.Cut(*Match, bDemo);
		const double HalfAngle = FMath::DegreesToRadians(View.FieldOfView * .5);
		const double Fov = 2. * FMath::RadiansToDegrees(FMath::Atan(FMath::Tan(HalfAngle) * Widen));
		UCameraComponent* Lens = Cameras[P]->GetCameraComponent();
		Lens->SetFieldOfView(float(Fov));
		const FVector Turn(FMatch::Direction(P), FMatch::Direction(P), 1.);
		const FVector From = Court.TransformPosition(View.Eye * Turn * 100.), Toward = Court.TransformPosition(View.Look * Turn * 100.) - From;
		// Isolate the athletes on the title and in the portrait. Leave the
		// entire depth of the playing area in focus during a match.
		FPostProcessSettings& Settings = Lens->PostProcessSettings;
		Settings.bOverride_DepthOfFieldFocalDistance = bDemo || bFinish;
		Settings.bOverride_DepthOfFieldFstop = bDemo || bFinish;
		Settings.DepthOfFieldFstop = bFinish ? 2.1f : 1.4f;
		Settings.DepthOfFieldFocalDistance = float(Toward.Size()) * (bDemo ? .895f : .96f);
		// Contact feedback belongs to the blade, the phone and a small squeeze of the lens. The camera
		// never shakes, so the return trajectory stays as easy to read.
		Cameras[P]->SetActorLocationAndRotation(From, Toward.Rotation());
		if (View.JustCut()) Lens->NotifyCameraCut();
	}
#if !UE_BUILD_SHIPPING
	InspectCourt();
#endif
}

bool ARallyCourt::Project(int32 Player, const FVector& Metres, FVector2D& Place) const
{
	const ACameraActor* Camera = Player >= 0 && Player < 2 ? Cameras[Player] : nullptr;
	const APlayerController* Viewer = Player == 1 && bTwoPlayers ? SecondView.Get() : GetWorld()->GetFirstPlayerController();
	if (!Camera || !Viewer) return false;
	int32 Width = 0, Height = 0;
	Viewer->GetViewportSize(Width, Height);
	if (Width <= 0 || Height <= 0) return false;
	const double Aspect = (bTwoPlayers && !bSharedFinish ? .5 : 1.) * Width / Height;
	const FVector Seen = Camera->GetActorTransform().InverseTransformPosition(GetActorTransform().TransformPosition(Metres * 100.));
	if (Seen.X < 10.) return false;
	const double Wide = FMath::Tan(FMath::DegreesToRadians(.5 * Camera->GetCameraComponent()->FieldOfView)) * Seen.X;
	Place = FVector2D(.5 + .5 * Seen.Y / Wide, .5 - .5 * Seen.Z * Aspect / Wide);
	return true;
}

int32 ARallyCourt::GetScore(int32 Player) const { return Match && (Player == 0 || Player == 1) ? Match->Score[Player] : 0; }
FString ARallyCourt::GetPairingCode() const { return Phones && Phones->IsRunning() ? Phones->GetCode() : FString(); }
bool ARallyCourt::IsPhoneConnected(int32 Player) const { return Phones && Phones->IsConnected(Player); }

bool ARallyCourt::IsGameOver() const { return Match && Match->Phase == EPhase::GameOver; }

FText ARallyCourt::GetPrompt(int32 Player) const
{
	if (!Match || IsMenuOpen() || bDemo) return {};
	if (Practising() && Player == 0 && (Match->Phase == EPhase::Serve || Match->Phase == EPhase::Toss))
		return bKeyboard ? NSLOCTEXT("Rally", "LoadKeys", "S to step back   /   I to loop")
			: NSLOCTEXT("Rally", "Load", "Draw low, then brush up");
	if (Match->Server == Player && Match->WaitingForToss())
	{
		return bKeyboard ? NSLOCTEXT("Rally", "TossKeys", "Space to toss")
			: NSLOCTEXT("Rally", "Toss", "Tap to toss");
	}
	if (Match->Server == Player && Match->Phase == EPhase::Toss)
	{
		if (Match->Ball.Velocity.Z < 0.)
			return bKeyboard ? NSLOCTEXT("Rally", "HitServeKeys", "Press Up") : NSLOCTEXT("Rally", "HitServe", "Swing now");
		return bKeyboard ? NSLOCTEXT("Rally", "ServeKeys", "Up on the drop")
			: NSLOCTEXT("Rally", "Serve", "Swing on the drop");
	}
	return {};
}
