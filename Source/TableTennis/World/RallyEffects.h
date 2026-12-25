#pragma once

#include "Components/ActorComponent.h"
#include "Engine/DataAsset.h"
#include "Match/Match.h"
#include "World/RallyCrowd.h"
#include "RallyEffects.generated.h"

class UAudioComponent;
class UMaterialInterface;
class UNiagaraSystem;
class UQuartzClockHandle;
class USoundAttenuation;
class USoundBase;

/** Everything that flashes or makes a noise. Filled by Scripts/Editor/build_effects.py. */
UCLASS(BlueprintType)
class TABLETENNIS_API URallyEffectSet : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Effects") TObjectPtr<UMaterialInterface> BallPathMaterial;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Effects") TObjectPtr<UNiagaraSystem> Hit;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Effects") TObjectPtr<UNiagaraSystem> Bounce;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Effects") TObjectPtr<UNiagaraSystem> Confetti;
	/** Player colours for paddle impacts and celebrations. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Effects") FLinearColor NearColour = FLinearColor(1.f, 0.13f, 0.28f);
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Effects") FLinearColor FarColour = FLinearColor(0.02f, 0.62f, 0.85f);

	UPROPERTY(EditAnywhere, Category = "Sound") TObjectPtr<USoundAttenuation> Spread;
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> PaddleSoft;
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> PaddleMedium;
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> PaddleHard;
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> PaddleBrush;
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> Table;
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> Net;
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> Floor;
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> Swish;
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> Step;
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> Squeak;
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> PointWon;
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> PointLost;
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> GameWon;
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> SeaLoop;
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> BreezeLoop;
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> UiJoin;
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> UiTap;
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> Gull;
	/** The guests around the court. */
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> CrowdClap;
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> CrowdCheer;
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> CrowdGasp;
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> CrowdLoop;
	/** Two layers of one tune, the same length. */
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> MusicBaseLoop;
	UPROPERTY(EditAnywhere, Category = "Sound") TArray<TObjectPtr<USoundBase>> MusicLeadLoop;
};

/** Plays sounds and particles from authoritative match events on the game thread. */
UCLASS()
class TABLETENNIS_API URallyEffects : public UActorComponent
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Effects")
	TObjectPtr<URallyEffectSet> Set;

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	/** World-space event location and the ball just after impact. */
	void Show(const Rally::FMatchEvent& Event, const FVector& Where, double BallSpeed);
	/** A foot landing. Speed is the body's, in m/s. */
	void Step(const FVector& Where, double Speed);
	/** Background for this moment: the tune thins out when a rally starts and fills up again as it gets long. */
	void Ambience(bool bRally, int32 RallyLength, float Delta, bool bDemo);
	/** Applause, a cheer or a drawn breath from around the court. */
	void Guests(Rally::FCrowd::ESound Kind, float Volume);
	/** A phone joining. */
	void Join();
	/** A phone button that did something: recentring, or starting the next game. */
	void Tap();
	/** With two people in the room, somebody always has something to celebrate. */
	bool bTwoPeople = false;

private:
	void Burst(UNiagaraSystem* System, const FVector& Where, const FLinearColor& Colour, float Power);
	void Sound(const TArray<TObjectPtr<USoundBase>>& From, const FVector& Where, float Volume, float Pitch = 1.f);
	void Cue(const TArray<TObjectPtr<USoundBase>>& From, float Volume) const;
	void StartMusic();
	void SetMusicVolume();

	UPROPERTY(Transient)
	TObjectPtr<UAudioComponent> Music[2];
	UPROPERTY(Transient)
	TObjectPtr<UAudioComponent> Around[3];
	UPROPERTY(Transient)
	TObjectPtr<UQuartzClockHandle> Clock;
	/** Share of full volume for everything but music. Lower behind the title screen. */
	float Loudness = 1.f;
	float Melody = 1.f, Rhythm = 1.f, Coast = .60f, Chatter = .6f, NextGull = 9.f;
	TWeakObjectPtr<USoundBase> LastSound;
	FRandomStream Random{ 11 };
	float CueScale = 1.f;
};
