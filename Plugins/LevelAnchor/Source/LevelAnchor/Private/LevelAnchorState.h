#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "LevelAnchorState.generated.h"

UCLASS(Transient)
class ULevelAnchorState : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FVector Position = FVector::ZeroVector;

	virtual void PostEditUndo() override;
};
