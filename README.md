# Level Anchor

Mark a point in the Unreal Editor viewport and move a selection there as a group. The objects keep their spacing, even if their pivots sit off center.

![Moving a statue and its pedestal to the yellow anchor, then undoing the move](media/demo.gif)

To line up two sets of props, mark the center of the first set. Then select the second set and move it to the anchor.

| Viewport shortcut | Action |
| --- | --- |
| Ctrl + left-click | Set the anchor at the cursor |
| Ctrl + Alt + left-click | Move the selection to the anchor |
| Ctrl + Alt + right-click | Set the anchor at the center of the selection |

Open **Window → Level Anchor** to enter coordinates in centimeters or change the marker color. Each new map starts with the anchor at the world origin.

## Technical Implementation

A collision trace can pass straight through a prop and hit the wall behind it. Level Anchor first checks which component the viewport shows under the cursor. For a static mesh, it tests the cursor ray against the mesh triangles and takes the nearest hit. If that fails, it tries a collision trace.

![Picking points on the vase and statue with collision disabled on both meshes](media/pick.gif)

Both the vase and the statue have collision disabled here. The yellow diamond marks the point on the mesh that received the click.

The plugin combines the actors' bounding boxes in world space, using mesh bounds where available. The offset for the whole group is the anchor position minus the center of that box. If a child inherits the move from a selected parent, the plugin skips that child so it only moves once. One Undo restores the whole group.

## Key Source Files

| File | Where to start |
| --- | --- |
| [LevelAnchorPicking.cpp](Plugins/LevelAnchor/Source/LevelAnchor/Private/LevelAnchorPicking.cpp#L172) | `PickAt` turns a viewport pixel into a world-space ray. |
| [LevelAnchorOperations.cpp](Plugins/LevelAnchor/Source/LevelAnchor/Private/LevelAnchorOperations.cpp#L264) | `MoveModelsToAnchor` computes the offset and checks parent attachments. |
| [LevelAnchorViewportInput.cpp](Plugins/LevelAnchor/Source/LevelAnchor/Private/LevelAnchorViewportInput.cpp#L200) | `StartDrag` hands the gesture back to the viewport when the pointer crosses the drag threshold. |

## Installation

Download [Level Anchor 1.4.2 source](https://github.com/ISMFTAT/level-anchor/releases/download/v1.4.2/LevelAnchor-1.4.2-Source.zip) and extract the ZIP.

For a C++ project, copy `Plugins/LevelAnchor` into your project's `Plugins` folder and build the project's **Development Editor** target for Win64.

For a Blueprint-only project, open PowerShell in the extracted folder and set `$engine` to your Unreal Engine installation.

```powershell
$engine = 'D:\Epic Games\UE_5.5'
$plugin = (Resolve-Path 'Plugins/LevelAnchor/LevelAnchor.uplugin').Path
$package = Join-Path $PWD 'Builds/LevelAnchor'
& "$engine/Engine/Build/BatchFiles/RunUAT.bat" BuildPlugin "-Plugin=$plugin" "-Package=$package" -TargetPlatforms=Win64
```

Copy `Builds/LevelAnchor` into your project's `Plugins` folder and reopen the project.

## Compatibility

The Win64 editor tests for version 1.4.2 cover viewport input, selection geometry, axis dragging, and marker appearance. Each link opens the D3D11 test report for that engine version.

| Unreal Engine | Tests passed |
| --- | --- |
| [5.3.2](validation/5.3.2.json) | 5/5 |
| [5.5.4](validation/5.5.4.json) | 5/5 |
| [5.8.4](validation/5.8.4.json) | 5/5 |
