#pragma once

#include "CoreMinimal.h"

class FLevelEditorViewportClient;

namespace LevelAnchor
{
	bool PickAt(FLevelEditorViewportClient& Client, FIntPoint Pixel);
}
