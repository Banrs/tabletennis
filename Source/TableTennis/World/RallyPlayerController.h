#pragma once

#include "GameFramework/PlayerController.h"
#include "World/PaddleInput.h"
#include "RallyPlayerController.generated.h"

class UInputMappingContext;

/** Only the first local player owns keyboard testing and shared pause controls. */
UCLASS()
class TABLETENNIS_API ARallyPlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	virtual void SetupInputComponent() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	Rally::FPracticeKeys ConsumeKeys();

private:
	enum class EControl : uint8 { Toss, Pause, Drive, Push, Loop, Chop, Smash, Flick, Lob, Block };
	void Press(EControl Control);
	void ClearMapping();

	UPROPERTY(Transient)
	TObjectPtr<UInputMappingContext> Mapping;
	Rally::FPracticeKeys Pending;
};
