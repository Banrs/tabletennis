#pragma once

#include "Blueprint/UserWidget.h"
#include "RallyHud.generated.h"

class ARallyCourt;

namespace Rally::UI { struct FCourtCanvas; }

/** One shared scoreboard and a player-relative service prompt in each local viewport. */
UCLASS()
class TABLETENNIS_API URallyHud : public UUserWidget
{
	GENERATED_BODY()

public:
	static constexpr int32 Everyone = -1;
	void Watch(ARallyCourt* InCourt, int32 InPlayer);

protected:
	virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& Bounds, const FSlateRect& Clip,
		FSlateWindowElementList& List, int32 Layer, const FWidgetStyle& Style, bool bEnabled) const override;

private:
	/** Whether the camera sees this player step. In StepPage.cpp. */
	void StepMark(Rally::UI::FCourtCanvas& Canvas) const;
	void Scoreboard(Rally::UI::FCourtCanvas& Canvas) const;
	void PlayerPrompt(Rally::UI::FCourtCanvas& Canvas) const;
	void Marks(Rally::UI::FCourtCanvas& Canvas) const;
	void Banner(Rally::UI::FCourtCanvas& Canvas) const;

	UPROPERTY(Transient)
	TWeakObjectPtr<ARallyCourt> Court;
	int32 Player = Everyone;
};
