#pragma once

#include "CoreMinimal.h"

class FCanvas;
class FLevelEditorViewportClient;
class FSceneView;
class UWorld;

namespace LevelAnchor
{
	void RegisterGizmoMode();
	void UnregisterGizmoMode();

	bool GrabGizmo(FLevelEditorViewportClient& Client, FIntPoint Pixel);
	void EndGrab(bool bCancel);
	bool Dragging();
	bool IsPicked();
	void DeselectAnchor();

	void DrawGizmo(FCanvas& Canvas, const FSceneView& View, const FVector& Position, float DisplayScale);
	FVector PreviewPos(const UWorld* World, const FVector& SavedPos);
	void DropWorld(const UWorld* World);
}
