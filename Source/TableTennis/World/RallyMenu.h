#pragma once

#include "Widgets/SLeafWidget.h"
#include "World/RallyOptions.h"

class ARallyCourt;
namespace Rally::UI { struct FCourtCanvas; }

enum class ERallyPage : uint8 { None, Title, Pair, Pause, Settings, Help, Results, Steps };

/** One focus owner for the shared local viewport. Each mode requires an explicit choice. */
class SRallyMenu final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SRallyMenu) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& Arguments, ARallyCourt* InCourt);
	void Open(ERallyPage Next);
	ERallyPage GetPage() const { return Page; }
	void SetSplitView(bool bSplit);
	void Tap();

	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual bool IsInteractable() const override { return true; }
	virtual FReply OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Key) override;
	virtual FReply OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual FReply OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual void Tick(const FGeometry& Geometry, double Now, float Delta) override;
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Bounds, const FSlateRect& Clip,
		FSlateWindowElementList& List, int32 Layer, const FWidgetStyle& Style, bool bEnabled) const override;

private:
#if PLATFORM_MAC
	void TrackMatch(bool bPlaying);
	TSharedPtr<class FRallyMatchActivity> MatchActivity;
#endif
	enum class EChoice : uint8
	{
		Solo, Local, Practice, Keyboard, Settings, Help, Quit, Back, Resume, Join, Restart, Title, Steps, StartAgain,
		Pace, Rival, RivalStyle, Points, ReturnCue, Graphics, Screen, Music, Sound, UseCamera, People, Camera
	};
	struct FRow
	{
		EChoice Choice;
		float Top;
		float Height;
		bool bMajor;
	};
	void Back();
	void Choose(EChoice Choice, int32 Direction = 1);
	void Pair(bool bLocal, bool bJoining);
	void Step(EChoice Choice, int32 Direction);
	bool IsSetting(EChoice Choice) const;
	FText Label(EChoice Choice) const;
	FText Value(EChoice Choice) const;
	int32 FindRow(const FGeometry& Geometry, const FPointerEvent& Event, int32& Direction) const;
	void DrawChoice(Rally::UI::FCourtCanvas& Canvas, float X, float Y, int32 Index) const;
	void DrawPairing(Rally::UI::FCourtCanvas& Canvas, float X, float Y) const;
	void DrawHelp(Rally::UI::FCourtCanvas& Canvas, float X, float Y) const;
	/** In StepPage.cpp. */
	void DrawSteps(Rally::UI::FCourtCanvas& Canvas, float X, float Y) const;
	FText StepValue(EChoice Choice) const;
	void StepChoice(EChoice Choice, int32 Direction);

	TWeakObjectPtr<ARallyCourt> Court;
	TArray<FRow, TInlineAllocator<11>> Items;
	FRallyOptions Options;
	ERallyPage Page = ERallyPage::None;
	ERallyPage Parent = ERallyPage::Title;
	int32 Cursor = 0, Pressed = INDEX_NONE;
	bool bTwo = false, bJoining = false, bPractice = false;
	float Shown = 0.f, Ready = 0.f;
};
