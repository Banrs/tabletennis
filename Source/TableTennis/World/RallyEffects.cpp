#include "World/RallyEffects.h"

#include "Components/AudioComponent.h"
#include "Court.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "Quartz/AudioMixerClockHandle.h"
#include "Quartz/QuartzSubsystem.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"
#include "World/ContactFeedback.h"

namespace
{
	TAutoConsoleVariable<float> CVarSound(TEXT("Rally.Sound"), 1.f, TEXT("Effects volume from 0 to 1."));
	TAutoConsoleVariable<float> CVarMusic(TEXT("Rally.Music"), .7f, TEXT("Music volume from 0 to 1."));

	float SoundLevel()
	{
		return FMath::Clamp(CVarSound.GetValueOnGameThread(), 0.f, 1.f);
	}

	void StopLoop(UAudioComponent* Loop)
	{
		if (!IsValid(Loop)) return;
		Loop->Stop();
		Loop->DestroyComponent();
	}

	void FadeLoop(UAudioComponent* Loop, float Value)
	{
		if (IsValid(Loop) && !FMath::IsNearlyEqual(Loop->VolumeMultiplier, Value, 0.0001f))
		{
			Loop->SetVolumeMultiplier(Value);
		}
	}
}

void URallyEffects::BeginPlay()
{
	Super::BeginPlay();
	if (!Set) return;
	if (!GetWorld()->AllowAudioPlayback() || !GetWorld()->GetAudioDeviceRaw()) return;

	const TArray<TObjectPtr<USoundBase>>* Beds[] = { &Set->SeaLoop, &Set->BreezeLoop, &Set->CrowdLoop };
	for (int32 Idx = 0; Idx < UE_ARRAY_COUNT(Beds); ++Idx)
	{
		if (Beds[Idx]->IsEmpty()) continue;
		Around[Idx] = UGameplayStatics::SpawnSound2D(this, (*Beds[Idx])[0], SoundLevel() * Coast, 1.f, 0.f, nullptr, false, false);
	}
	StartMusic();
}

void URallyEffects::StartMusic()
{
	const TArray<TObjectPtr<USoundBase>>* Parts[] = { &Set->MusicBaseLoop, &Set->MusicLeadLoop };
	for (int32 Idx = 0; Idx < UE_ARRAY_COUNT(Parts); ++Idx)
	{
		if (Parts[Idx]->IsEmpty()) continue;
		Music[Idx] = UGameplayStatics::CreateSound2D(this, (*Parts[Idx])[0], 1.f, 1.f, 0.f, nullptr, false, false);
	}
	if (!Music[0] && !Music[1]) return;
	SetMusicVolume();

	// Both stems run for exactly 16 bars at 100 BPM. Queue them on the same
	// downbeat, then change their levels without seeking either transport.
	UQuartzSubsystem* Quartz = UQuartzSubsystem::Get(GetWorld());
	if (Quartz) Clock = Quartz->CreateNewClock(this, FName(TEXT("SolisMusic"), int32(GetUniqueID())), FQuartzClockSettings());
	UQuartzClockHandle* Handle = Clock.Get();
	UQuartzClockHandle* Out = nullptr;
	const FOnQuartzCommandEventBP Delegate;
	FQuartzQuantizationBoundary Downbeat;
	Downbeat.Quantization = EQuartzCommandQuantization::Bar;
	Downbeat.bFireOnClockStart = true;
	if (Handle) Handle->SetBeatsPerMinute(this, FQuartzQuantizationBoundary(), Delegate, Out, 100.f);
	for (UAudioComponent* Part : Music)
	{
		if (!Part) continue;
		if (Handle) Part->PlayQuantized(this, Handle, Downbeat, Delegate, 0.f, .18f);
		else Part->FadeIn(.18f);
	}
	if (Handle) Handle->StartClock(this, Out);
}

void URallyEffects::EndPlay(const EEndPlayReason::Type Reason)
{
	for (UAudioComponent* Part : Music) StopLoop(Part);
	for (UAudioComponent* Bed : Around) StopLoop(Bed);
	if (Clock && GetWorld())
	{
		UQuartzSubsystem* Quartz = GetWorld()->GetSubsystem<UQuartzSubsystem>();
		UQuartzClockHandle* Handle = Clock.Get();
		if (Quartz && Quartz->DoesClockExist(this, Handle->GetClockName())) Quartz->DeleteClockByHandle(this, Handle);
		Clock = nullptr;
	}
	Super::EndPlay(Reason);
}

void URallyEffects::SetMusicVolume()
{
	const float Gain = FMath::Clamp(CVarMusic.GetValueOnGameThread(), 0.f, 1.f);
	FadeLoop(Music[0], Gain * Rhythm);
	FadeLoop(Music[1], Gain * Melody);
}

void URallyEffects::Ambience(bool bRally, int32 RallyLength, float Delta, bool bDemo)
{
	const float Level = SoundLevel();
	const bool bPaused = GetWorld()->IsPaused();
	CueScale = bDemo ? .26f : 1.f;
	Loudness = Level * CueScale;
	// Foam and brushed rubber overlap in the upper midrange. Bring the
	// shoreline back gradually after a point so the last bounce stays clear.
	const float Surf = bDemo ? .60f : bRally ? .32f : .51f;
	Coast = FMath::FInterpTo(Coast, Surf, Delta, bRally ? 4.8f : 1.45f);
	for (UAudioComponent* Bed : { Around[0], Around[1] }) FadeLoop(Bed, Level * (bPaused ? .31f : Coast));
	// The guests stop talking while the ball is in play.
	Chatter = FMath::FInterpTo(Chatter, bDemo ? .55f : bRally ? .10f : .62f, Delta, bRally ? 3.6f : 1.1f);
	FadeLoop(Around[2], Level * (bPaused ? .2f : Chatter));

	// Hold back the upper part during points. Leave the transients at the table clear.
	const float Accents = .19f + .15f * FMath::SmoothStep(6.f, 18.f, float(RallyLength));
	const float Target = bDemo ? .88f : bRally ? Accents : .54f;
	Melody = FMath::FInterpTo(Melody, Target, Delta, bRally ? 4.2f : 1.8f);
	Rhythm = FMath::FInterpTo(Rhythm, bDemo ? 1.f : bRally ? .61f : .81f, Delta, 2.7f);
	SetMusicVolume();
	if (!Set || bPaused || (NextGull -= Delta) > 0.f) return;
	NextGull = Random.FRandRange(22.f, 49.f);
	const FVector Sky(1250., Random.FRandRange(-1600.f, 1600.f), 720.);
	Sound(Set->Gull, GetOwner()->GetActorLocation() + Sky, .44f);
}

void URallyEffects::Step(const FVector& Where, double Speed)
{
	if (!Set) return;
	const float Load = float(FMath::SmoothStep(.14, 2.8, Speed));
	Sound(Set->Step, Where, .24f + .46f * Load);
	if (Speed > 1.85 && Random.FRand() < .21f) Sound(Set->Squeak, Where, .56f);
}

void URallyEffects::Guests(Rally::FCrowd::ESound Kind, float Volume)
{
	using Rally::FCrowd;
	if (!Set || Kind == FCrowd::ESound::None) return;
	const auto& From = Kind == FCrowd::ESound::Gasp ? Set->CrowdGasp : Kind == FCrowd::ESound::Cheer ? Set->CrowdCheer : Set->CrowdClap;
	if (From.IsEmpty()) return;
	// They sit all round the court, so this has no single place.
	UGameplayStatics::PlaySound2D(this, From[Random.RandHelper(From.Num())], Loudness * Volume, Random.FRandRange(.97f, 1.03f));
}

void URallyEffects::Join()
{
	if (Set) Cue(Set->UiJoin, .85f);
}

void URallyEffects::Tap()
{
	if (Set) Cue(Set->UiTap, .77f);
}

void URallyEffects::Show(const Rally::FMatchEvent& Event, const FVector& Where, double BallSpeed)
{
	using Rally::EMatchEvent;
	if (!Set) return;
	const FLinearColor Accent = Event.Player == 0 ? Set->NearColour : Set->FarColour;
	switch (Event.Kind)
	{
	case EMatchEvent::Contact:
	{
		const auto Hit = Rally::FContactFeedback::From(Event.Strength, Event.Slip);
		const auto& Blade = Hit.Load < .19f ? Set->PaddleSoft :
			Hit.Load < .69f ? Set->PaddleMedium : Set->PaddleHard;
		const float Brush = Set->PaddleBrush.IsEmpty() ? 0.f : Hit.Brush;
		// Give each player a recognisable blade across both camera angles.
		const float Pitch = Event.Player == 0 ? .957f : 1.061f;
		Sound(Blade, Where, (.72f + .22f * Hit.Load) * (1.f - .37f * Brush), Pitch);
		if (Brush > .02f) Sound(Set->PaddleBrush, Where, Brush * (.62f + .19f * Hit.Load));
		break;
	}
	case EMatchEvent::Strike:
	{
		// A smash throws several times the sparks of a rally ball.
		const float Power = float(FMath::SmoothStep(3., 12., BallSpeed) + 1.7 * FMath::SmoothStep(13., 25., BallSpeed));
		const FLinearColor Colour = FMath::Lerp(FLinearColor::White, Accent, .63f);
		if (Power > .15f) Burst(Set->Hit, Where, Colour, Power);
		if (Power > .54f) Sound(Set->Swish, Where, .65f * FMath::Min(Power, 1.4f));
		break;
	}
	case EMatchEvent::TableBounce:
	{
		const float Power = float(FMath::SmoothStep(.25, 4., Event.Strength));
		const FVector Surface = Where - FVector::UpVector * (100. * Rally::Court::BallRadius - .4);
		if (Power > .1f) Burst(Set->Bounce, Surface, FLinearColor::White, Power);
		Sound(Set->Table, Where, .42f + .5f * Power);
		break;
	}
	case EMatchEvent::NetTouch:
		Sound(Set->Net, Where, float(FMath::Clamp(Event.Strength / 5., .41, .87)));
		break;
	case EMatchEvent::Body:
	case EMatchEvent::FloorBounce:
		Sound(Set->Floor, Where, float(FMath::Clamp(Event.Strength / 7., .19, .78)));
		break;
	case EMatchEvent::Whiff:
		Sound(Set->Swish, Where, .59f);
		break;
	case EMatchEvent::Point:
		Cue(Event.Player == 0 || bTwoPeople ? Set->PointWon : Set->PointLost, .72f * CueScale);
		break;
	case EMatchEvent::Game:
	{
		const bool bWon = Event.Player == 0 || bTwoPeople;
		Cue(bWon ? Set->GameWon : Set->PointLost, .86f * CueScale);
		if (bWon)
		{
			for (const double Side : { -1., 1. })
				Burst(Set->Confetti, Where + FVector(0., Side * 90., 42.), Accent, 1.f);
		}
		break;
	}
	default:
		break;
	}
}

void URallyEffects::Burst(UNiagaraSystem* System, const FVector& Where, const FLinearColor& Colour, float Power)
{
	if (!System) return;
	UNiagaraComponent* Made = UNiagaraFunctionLibrary::SpawnSystemAtLocation(this, System, Where,
		FRotator::ZeroRotator, FVector::OneVector, true, false, ENCPoolMethod::AutoRelease);
	if (!Made) return;
	Made->SetVariableLinearColor(TEXT("User.Colour"), Colour);
	if (System == Set->Confetti) Made->SetVariableFloat(TEXT("User.Count"), 102.f);
	else Made->SetVariableFloat(TEXT("User.Power"), Power);
	Made->Activate(true);
}

void URallyEffects::Sound(const TArray<TObjectPtr<USoundBase>>& From, const FVector& Where, float Volume, float Pitch)
{
	if (From.IsEmpty() || Loudness <= 0.f || Volume <= 0.f) return;
	int32 Pick = Random.RandHelper(From.Num());
	if (From.Num() > 1 && From[Pick] == LastSound.Get()) Pick = (Pick + 1) % From.Num();
	LastSound = From[Pick];
	UGameplayStatics::PlaySoundAtLocation(this, From[Pick], Where, Loudness * Volume, Pitch * Random.FRandRange(.985f, 1.015f), 0.f, Set->Spread);
}

void URallyEffects::Cue(const TArray<TObjectPtr<USoundBase>>& From, float Volume) const
{
	if (From.Num() && Volume > 0.f) UGameplayStatics::PlaySound2D(this, From[0], Volume * SoundLevel());
}
