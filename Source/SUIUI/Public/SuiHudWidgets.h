#pragma once

#include "CoreMinimal.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateTypes.h"

/** Shared look for the Slate panels: colours, fonts and the thin health bar. */
namespace SuiHud
{
	inline FSlateFontInfo Font(int32 Size) { return FCoreStyle::GetDefaultFontStyle("Regular", Size); }
	inline FSlateFontInfo BoldFont(int32 Size) { return FCoreStyle::GetDefaultFontStyle("Bold", Size); }

	const FLinearColor PanelBg(0.03f, 0.055f, 0.1f, 0.86f);
	const FLinearColor Text(0.84f, 0.9f, 0.96f);
	const FLinearColor Dim(0.55f, 0.63f, 0.72f);
	const FLinearColor Accent(0.43f, 0.75f, 1.f);
	const FLinearColor Good(0.43f, 0.9f, 0.47f);
	const FLinearColor Warn(0.94f, 0.78f, 0.31f);
	const FLinearColor Bad(0.94f, 0.35f, 0.31f);
	const FLinearColor Shield(0.35f, 0.75f, 1.f);

	/** Green over half, amber down to a quarter, red below, ships' hull. */
	inline FLinearColor HullColor(float Fraction) { return Fraction > 0.5f ? Good : Fraction > 0.25f ? Warn : Bad; }

	/** A shared progress-bar style: dark track, white fill tinted per bar with FillColorAndOpacity. */
	SUIUI_API const FProgressBarStyle& BarStyle();
}
