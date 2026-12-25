#pragma once

#include "GameFramework/Actor.h"
#include "Match/Match.h"
#include "World/FlightTrail.h"
#include "World/PaddleInput.h"
#include "World/RallyCamera.h"
#include "World/RallyCrowd.h"
#include "World/RecordedHand.h"
#include "RallyCourt.generated.h"

class ACameraActor;
class APlayerController;
class ARallyPlayer;
class UMaterialInterface;
class UMaterialParameterCollection;
class URallyBallPath;
class URallyEffects;
class URallyHud;
class SRallyMenu;
class UStaticMesh;
class UStaticMeshComponent;
class USkeletalMesh;
enum class ERallyPage : uint8;
namespace Rally { class FBodyPlay; }

/** Runs the match. Place it at the centre of the table's playing surface, X toward the far end. */
UCLASS(Blueprintable)
class TABLETENNIS_API ARallyCourt : public AActor
{
	GENERATED_BODY()

public:
	ARallyCourt();
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void Tick(float Delta) override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Rally")
	TObjectPtr<UStaticMeshComponent> BallMesh;

	/** Grip at the origin, blade up +Z. Both players use the same legal contact surface. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Rally")
	TObjectPtr<UStaticMesh> MatchPaddle;

	/** Optional skin weights for the court's hand animation. The same mesh
	 * drives the opaque player and the translucent first-person copy. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Rally|Appearance")
	TMap<FName, TObjectPtr<USkeletalMesh>> PlayerSkins;

	/** Court lighting and fabric treatment, keyed by the player mesh's slot names.
	 * Unlisted slots keep their character's own materials. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Rally|Appearance")
	TMap<FName, TObjectPtr<UMaterialInterface>> PlayerSurfaces;

	/** Shared front-layer shader for a player's own camera. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Rally|Appearance")
	TObjectPtr<UMaterialInterface> ClearSurface;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Rally")
	TObjectPtr<URallyEffects> Effects;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Rally")
	TSubclassOf<ARallyPlayer> NearPlayerClass;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Rally")
	TSubclassOf<ARallyPlayer> FarPlayerClass;

	/** The mood of the guests, read by their material. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Rally|Appearance")
	TObjectPtr<UMaterialParameterCollection> Crowd;

	/** A game goes to this many points, two clear. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Rally", meta = (ClampMin = 1))
	int32 PointsToWin = 7;

	/** Where the camera sits and looks with the play in the middle, in metres from the centre of the table. X is toward the far end. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rally|Camera")
	FVector CameraEye = Rally::FRallyCamera().HomeEye;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rally|Camera")
	FVector CameraLook = Rally::FRallyCamera().HomeLook;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rally|Camera")
	float CameraFieldOfView = float(Rally::FRallyCamera().HomeFieldOfView);

	UPROPERTY(BlueprintReadOnly, Category = "Rally")
	TArray<TObjectPtr<ARallyPlayer>> Players;

	UFUNCTION(BlueprintPure, Category = "Rally")
	int32 GetScore(int32 Player) const;

	/** True from the last point of a game until the next one starts. */
	UFUNCTION(BlueprintPure, Category = "Rally")
	bool IsGameOver() const;
	UFUNCTION(BlueprintPure, Category = "Rally")
	FString GetPairingCode() const;
	UFUNCTION(BlueprintPure, Category = "Rally")
	bool IsPhoneConnected(int32 Player) const;
	/** A short line telling this player what to do now. */
	UFUNCTION(BlueprintPure, Category = "Rally")
	FText GetPrompt(int32 Player = 0) const;
	bool IsPhoneReady(int32 Player) const;
	bool CanResume() const;
	bool NeedsPhone(int32 Player) const;
	bool IsUsingKeyboard() const { return bKeyboard; }
	bool Practising() const;
	bool IsMenuOpen() const;
	const Rally::FMatch* GetMatch() const { return Match.Get(); }
	/** Where a point on the court, in metres, is in this player's picture. 0 to 1 from the top left. False when it is behind the camera. */
	bool Project(int32 Player, const FVector& Metres, FVector2D& Place) const;
	/** Where a long or wide ball came down, for a moment after it did. */
	bool HasOutMark() const { return OutAge < 1.2; }
	const FVector& GetOutMark() const { return OutPlace; }
	double GetOutAge() const { return OutAge; }
	/** What was special about the point that has just ended. */
	const Rally::FHighlight& GetHighlight() const { return Highlight; }
	/** Hits in the longest rally of this game. */
	UFUNCTION(BlueprintPure, Category = "Rally")
	int32 GetLongestRally() const { return LongestRally; }
	/** The title screen is up, with the computer playing both sides behind it. */
	UFUNCTION(BlueprintPure, Category = "Rally")
	bool IsDemo() const { return bDemo; }

	/** Starts a new game and puts the menu away. */
	void PlayGame(bool bLocal, bool bUseKeys = false, bool bPractice = false);
	void JoinGame(bool bLocal);
	void PauseGame();
	void ResumeGame();
	void ShowTitle();
	void QuitGame();
	/** Mouse and keys go to the menu while it is open, and to the game otherwise. */
	void OpenMenu(ERallyPage Page);
	/** The optional camera that sees the players step. */
	Rally::FBodyPlay* GetSteps() const { return Feet.Get(); }

	/** A second phone has taken the far side. Each player then has half of the screen. */
	UFUNCTION(BlueprintPure, Category = "Rally")
	bool IsTwoPlayers() const { return bTwoPlayers; }

private:
	void StartMatch(bool bPractice = false);
	bool SetTwoPlayers(bool bTwo);
	URallyHud* MakeHud(int32 Player, APlayerController* Owner);
	void PollControls(float Delta);
	void PublishState();
	void AdvanceMatch(float Delta);
	void UpdateWorld(float Delta, bool bJumped);
	void PlaceCamera(float Delta);
	void Tell(const Rally::FMatchEvent& Event);

	UPROPERTY(Transient)
	TObjectPtr<URallyBallPath> BallPath;
	TUniquePtr<Rally::FMatch> Match;
	TUniquePtr<Rally::FPaddleHost> Phones;
	Rally::FPhoneInput Handsets[2];
	Rally::FPlayerInput Inputs[2];
	Rally::FPracticePaddle Practice;
	double FrameSeconds = 1. / 60.;
	UPROPERTY(Transient)
	TObjectPtr<ACameraActor> Cameras[2];
	UPROPERTY(Transient)
	TObjectPtr<URallyHud> Huds[2];
	UPROPERTY(Transient)
	TObjectPtr<URallyHud> Board;
	UPROPERTY(Transient)
	TObjectPtr<APlayerController> SecondView;
	TSharedPtr<SRallyMenu> Menu;
	TSharedPtr<Rally::FBodyPlay> Feet;
	bool bTwoPlayers = false, bDemo = false;
	bool bSharedFinish = false;
	int32 LongestRally = 0;
	Rally::EPhase LastPhase = Rally::EPhase::GameOver;
	int32 Steps[2] = {};
	double Owed = 0.;
	Rally::FBallFrame BallFrame;
	FQuat BallTurn = FQuat::Identity;
	Rally::FRallyCamera Views[2];
	Rally::FCrowd Guests;
	Rally::FHighlight Highlight;
	bool bAutoplay = false;
	bool bKeyboard = false;
	double BallScale = 1.;
	/** The middle of the ball in its own model, which need not be where the model has its origin. */
	FVector BallMiddle = FVector::ZeroVector;
	float BallShown = 1.f;
	FVector OutPlace = FVector::ZeroVector;
	double OutAge = 100.;

#if !UE_BUILD_SHIPPING
	Rally::FRecordedHand Recorded;
	Rally::FPlayerInput Serving;
	bool bReplaying = false;
	void ReviewNavigation(int32 Mode);
	void StartMotionRecording();
	void RecordMotion(const Rally::FPaddleMotionEvent& Event);
	void FlushRecording();
	FString RecordingDir, MotionRows, TimingRows, ControlRows;
	double LastRecordingWrite = 0.;
	void FinishTrace();
	void Trace(float Delta);
	void InspectCourt();
	void Survey(float Delta);
	double SurveyTime = 0., SurveyGap[2] = {}, SurveyWorst[2] = {}, SurveyMiss[2] = {};
	FString Traced;
	FVector2D TraceContact = FVector2D::ZeroVector;
	double TraceTime = 0.;
	int32 TraceFrame = 0;
	int32 SurveyFrames = 0, SurveyLoose[2] = {}, SurveyHits[2] = {};
#endif
};
