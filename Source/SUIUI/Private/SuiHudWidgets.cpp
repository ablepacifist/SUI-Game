#include "SuiHudWidgets.h"
#include "Brushes/SlateColorBrush.h"

const FProgressBarStyle& SuiHud::BarStyle()
{
	static FSlateColorBrush Background(FLinearColor(0.1f, 0.1f, 0.12f, 0.9f));
	static FSlateColorBrush Fill(FLinearColor::White);
	static const FProgressBarStyle Style = []
	{
		FProgressBarStyle S;
		S.BackgroundImage = Background;
		S.FillImage = Fill;
		S.EnableFillAnimation = false;
		return S;
	}();
	return Style;
}
