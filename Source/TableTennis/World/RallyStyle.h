#pragma once

#include "CoreMinimal.h"
#include "Layout/Geometry.h"

class FSlateWindowElementList;

namespace Rally::UI
{
	extern const FLinearColor Navy;
	extern const FLinearColor Gold;
	extern const FLinearColor Foam;
	extern const FLinearColor Coral;
	extern const FLinearColor Paper;
	extern const FLinearColor Quiet;

	inline FLinearColor Fade(FLinearColor Tint, float Opacity)
	{
		Tint.A *= Opacity;
		return Tint;
	}

	/** Shared sizing, typography and court marks for the title and local views.
	 * Size once against the allotted rectangle so viewport DPI is never applied twice. */
	struct FCourtCanvas
	{
		FCourtCanvas(const FGeometry& Bounds, FSlateWindowElementList& List, int32 FirstLayer, float Unit);

		static float MenuScale(const FGeometry& Bounds);
		static float PlayScale(const FGeometry& Bounds, bool bSplitView);
		void Box(float X, float Y, float Width, float Height, FLinearColor Colour, float Radius = 0.f, float Skew = 0.f);
		void Shade(float X, float Y, float Width, float Height, bool bHorizontal, FLinearColor Start, FLinearColor End);
		void Line(TArray<FVector2f> Points, FLinearColor Colour, float Thickness);
		/** Y is the vertical midpoint. Anchors 0, .5, 1 are left, centre, right respectively. */
		void Label(const FString& Text, float X, float Y, float Size, FLinearColor Colour, const FName& Face = TEXT("Bold"),
			float Anchor = 0.f, int32 Tracking = 0, float MaxWidth = 0.f);
		void Sun(float X, float Y, float Width, FLinearColor Colour);
		void Arrow(float X, float Y, float Direction, FLinearColor Colour);
		void Phone(float X, float Y, float Size, FLinearColor Colour);

		const FGeometry& Bounds;
		FSlateWindowElementList& List;
		int32 Layer;
		float Unit, W, H;
	};
}
