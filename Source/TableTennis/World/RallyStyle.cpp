#include "World/RallyStyle.h"

#include "Brushes/SlateColorBrush.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"

namespace Rally::UI
{
	const FLinearColor Navy = FLinearColor::FromSRGBColor(FColor(7, 25, 43));
	const FLinearColor Gold = FLinearColor::FromSRGBColor(FColor(255, 223, 77));
	const FLinearColor Foam = FLinearColor::FromSRGBColor(FColor(101, 234, 212));
	const FLinearColor Coral = FLinearColor::FromSRGBColor(FColor(255, 102, 98));
	const FLinearColor Paper = FLinearColor::FromSRGBColor(FColor(251, 252, 247));
	const FLinearColor Quiet = FLinearColor::FromSRGBColor(FColor(194, 219, 226));

	FCourtCanvas::FCourtCanvas(const FGeometry& InBounds, FSlateWindowElementList& InList, int32 FirstLayer, float InUnit)
		: Bounds(InBounds), List(InList), Layer(FirstLayer), Unit(FMath::Max(.01f, InUnit)),
		  W(Bounds.GetLocalSize().X / Unit), H(Bounds.GetLocalSize().Y / Unit)
	{
	}

	float FCourtCanvas::MenuScale(const FGeometry& Bounds)
	{
		const FVector2D Size = Bounds.GetLocalSize();
		return float(FMath::Max(.01, FMath::Min(Size.Y / 900., Size.X / 1060.)));
	}

	float FCourtCanvas::PlayScale(const FGeometry& Bounds, bool bSplitView)
	{
		const FVector2D Size = Bounds.GetLocalSize();
		return float(FMath::Min(Size.Y / 900., Size.X / (bSplitView ? 640. : 1120.)));
	}

	void FCourtCanvas::Box(float X, float Y, float Width, float Height, FLinearColor Colour, float Radius, float Skew)
	{
		if (Width <= 0.f || Height <= 0.f || Colour.A <= 0.f) return;
		const FSlateLayoutTransform Layout(Unit, FVector2f(X, Y) * Unit);
		const FSlateRenderTransform Transform(FShear2D(Skew, 0.f));
		const auto Paint = Bounds.ToPaintGeometry(FVector2f(Width, Height), Layout, Transform);
		if (Radius > 0.f)
		{
			const FSlateRoundedBoxBrush Fill(FLinearColor::White, Radius);
			FSlateDrawElement::MakeBox(List, ++Layer, Paint, &Fill, ESlateDrawEffect::None, Colour);
		}
		else
		{
			static const FSlateColorBrush Fill(FLinearColor::White);
			FSlateDrawElement::MakeBox(List, ++Layer, Paint, &Fill, ESlateDrawEffect::None, Colour);
		}
	}

	void FCourtCanvas::Shade(float X, float Y, float Width, float Height, bool bHorizontal, FLinearColor Start, FLinearColor End)
	{
		if (Width <= 0.f || Height <= 0.f) return;
		const auto Paint = Bounds.ToPaintGeometry(FVector2f(Width, Height), FSlateLayoutTransform(Unit, FVector2f(X, Y) * Unit));
		const FSlateGradientStop A(FVector2f::ZeroVector, Start), B(FVector2f(Width, Height), End);
		FSlateDrawElement::MakeGradient(List, ++Layer, Paint, {A, B}, bHorizontal ? Orient_Vertical : Orient_Horizontal);
	}

	void FCourtCanvas::Line(TArray<FVector2f> Points, FLinearColor Colour, float Thickness)
	{
		FSlateDrawElement::MakeLines(List, ++Layer, Bounds.ToPaintGeometry(FVector2f(W, H),
			FSlateLayoutTransform(Unit)), MoveTemp(Points), ESlateDrawEffect::None, Colour, true, Thickness);
	}

	void FCourtCanvas::Label(const FString& Text, float X, float Y, float Size, FLinearColor Colour,
		const FName& Face, float Anchor, int32 Tracking, float MaxWidth)
	{
		if (Text.IsEmpty() || Colour.A <= 0.f) return;
		FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle(Face, Size);
		Font.LetterSpacing = Tracking;
		const auto Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		const FVector2f Extent(Measure->Measure(Text, Font));
		const float Fit = MaxWidth > 0.f && Extent.X > MaxWidth ? MaxWidth / Extent.X : 1.f;
		const FVector2f Origin = FVector2f(X, Y) - FVector2f(Anchor, .5f) * Extent * Fit;
		const auto Paint = Bounds.ToPaintGeometry(Extent, FSlateLayoutTransform(Unit * Fit, Origin * Unit));
		FSlateDrawElement::MakeText(List, ++Layer, Paint, Text, Font, ESlateDrawEffect::None, Colour);
	}

	void FCourtCanvas::Sun(float X, float Y, float Width, FLinearColor Colour)
	{
		const float Radius = Width * .39f;
		const auto Paint = Bounds.ToPaintGeometry(FVector2f(2.f * Radius, Radius),
			FSlateLayoutTransform(Unit, FVector2f(X + .11f * Width, Y) * Unit));
		const FSlateRoundedBoxBrush Top(FLinearColor::White, FVector4(Radius, Radius, 0., 0.));
		FSlateDrawElement::MakeBox(List, ++Layer, Paint, &Top, ESlateDrawEffect::None, Colour);
		Box(X, Y + Width * .45f, Width, Width * .072f, Colour, 0.f, -.52f);
		Box(X + Width * .15f, Y + Width * .59f, Width * .65f, Width * .072f, Colour, 0.f, -.52f);
	}

	void FCourtCanvas::Arrow(float X, float Y, float Direction, FLinearColor Colour)
	{
		Line({{X - Direction * 12.f, Y}, {X + Direction * 11.f, Y}}, Colour, 2.4f);
		Line({{X + Direction * 3.f, Y - 8.f}, {X + Direction * 11.f, Y}, {X + Direction * 3.f, Y + 8.f}}, Colour, 2.4f);
	}

	void FCourtCanvas::Phone(float X, float Y, float Size, FLinearColor Colour)
	{
		const float Half = Size * .277f;
		const float End = Size * .5f;
		const float Cut = Size * .1f;
		Line({{X - Half + Cut, Y - End}, {X + Half - Cut, Y - End}, {X + Half, Y - End + Cut},
			{X + Half, Y + End - Cut}, {X + Half - Cut, Y + End}, {X - Half + Cut, Y + End},
			{X - Half, Y + End - Cut}, {X - Half, Y - End + Cut}, {X - Half + Cut, Y - End}}, Colour, 2.f);
		Box(X - Cut, Y + End - 2.1f * Cut, 2.f * Cut, .8f * Cut, Colour, 1.f);
	}
}
