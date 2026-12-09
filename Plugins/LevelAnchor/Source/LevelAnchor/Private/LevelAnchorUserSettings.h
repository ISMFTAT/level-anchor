#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "LevelAnchorUserSettings.generated.h"

UCLASS(Config=EditorPerProjectUserSettings)
class ULevelAnchorUserSettings : public UObject
{
    GENERATED_BODY()

public:
    static FLinearColor DefaultMarkerColor() { return FLinearColor(1.f, 0.62f, 0.05f); }

    UPROPERTY(Config)
    FLinearColor MarkerColor = DefaultMarkerColor();
};
