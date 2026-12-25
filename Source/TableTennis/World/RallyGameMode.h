#pragma once

#include "GameFramework/GameModeBase.h"
#include "World/RallyPlayerController.h"
#include "RallyGameMode.generated.h"

/** The level's court runs the match, so no pawn is spawned here. */
UCLASS()
class TABLETENNIS_API ARallyGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	ARallyGameMode()
	{
		DefaultPawnClass = nullptr;
		PlayerControllerClass = ARallyPlayerController::StaticClass();
	}
};
