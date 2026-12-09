# Level Asset Palette

Right-click a saved level in the Content Browser and choose **Open in Level Asset Palette**. Drag props from the floating preview into your working level, or copy and paste a selection. Moving a prop within the preview affects only its temporary instance. On Windows, select **Keep on Top** to keep the palette visible while you work.

## Installation

Download [DualMapEditor-2.3.3-Source.zip](https://github.com/ISMFTAT/level-asset-palette/releases/download/v2.3.3/DualMapEditor-2.3.3-Source.zip). For a C++ project, copy `Plugins/DualMapEditor` into the project's `Plugins` directory, then build its Win64 Development Editor target.

For a Blueprint-only project, run the following in PowerShell from the extracted ZIP or the repository root. Set `$engine` to your Unreal Engine installation and copy the packaged `DualMapEditor` folder into the project's `Plugins` directory.

```powershell
$engine = 'D:\Epic Games\UE_5.5'
$descriptor = (Resolve-Path 'Plugins/DualMapEditor/DualMapEditor.uplugin').Path
$package = Join-Path $PWD 'Builds/DualMapEditor'
& "$engine/Engine/Build/BatchFiles/RunUAT.bat" BuildPlugin "-Plugin=$descriptor" "-Package=$package" -TargetPlatforms=Win64
```

## Compatibility

Version 2.3.3 was tested in Unreal Editor on Windows x64 with D3D11. The reports list this plugin's tests from the compatibility run.

| Unreal Engine | Editor tests passed |
| --- | --- |
| [5.3.2](validation/5.3.2.json) | 4/4 |
| [5.5.4](validation/5.5.4.json) | 4/4 |
| [5.8.4](validation/5.8.4.json) | 4/4 |

Other engine versions and platforms are unverified.
