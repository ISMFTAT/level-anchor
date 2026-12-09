# Level Anchor

Open **Window → Level Anchor** to edit the anchor's world coordinates or color. The anchor starts at the world origin. These shortcuts work in the level viewport.

| Shortcut | Action |
| --- | --- |
| Ctrl + left-click | Place the anchor at the point under the cursor |
| Ctrl + Alt + left-click | Move the selected models to the anchor, keeping their relative positions |
| Ctrl + Alt + right-click | Move the anchor to the center of the selection |

## Installation

Download [LevelAnchor-1.4.2-Source.zip](https://github.com/ISMFTAT/level-anchor/releases/download/v1.4.2/LevelAnchor-1.4.2-Source.zip). For a C++ project, copy `Plugins/LevelAnchor` into the project's `Plugins` directory, then build its Win64 Development Editor target.

For a Blueprint-only project, run the following in PowerShell from the extracted ZIP or the repository root. Set `$engine` to your Unreal Engine installation and copy the packaged `LevelAnchor` folder into the project's `Plugins` directory.

```powershell
$engine = 'D:\Epic Games\UE_5.5'
$descriptor = (Resolve-Path 'Plugins/LevelAnchor/LevelAnchor.uplugin').Path
$package = Join-Path $PWD 'Builds/LevelAnchor'
& "$engine/Engine/Build/BatchFiles/RunUAT.bat" BuildPlugin "-Plugin=$descriptor" "-Package=$package" -TargetPlatforms=Win64
```

## Compatibility

Version 1.4.2 was tested in Unreal Editor on Windows x64 with D3D11. The reports list this plugin's tests from the compatibility run.

| Unreal Engine | Editor tests passed |
| --- | --- |
| [5.3.2](validation/5.3.2.json) | 5/5 |
| [5.5.4](validation/5.5.4.json) | 5/5 |
| [5.8.4](validation/5.8.4.json) | 5/5 |

Other engine versions and platforms are unverified.
