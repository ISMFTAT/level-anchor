#pragma once

#include "CoreMinimal.h"

class SWidget;

namespace LevelAnchor
{
    FLinearColor GetMarkerColor();
    void SetMarkerColor(const FLinearColor& NewColor);
    void ResetMarkerColor();
    TSharedRef<SWidget> MakeMarkerColorControl();
}
