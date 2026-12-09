#pragma once

#include "CoreMinimal.h"

namespace LevelAnchor
{
	void Startup();
	void Shutdown();
	bool CanEdit();
	bool CanCaptureSelection();
	bool CanMoveSelection();
	FVector GetAnchor();
	void SetAnchor(const FVector& Position);
	void ResetAnchor();
	void MoveModelsToAnchor();
	void MoveAnchorToModelCenter();
}
