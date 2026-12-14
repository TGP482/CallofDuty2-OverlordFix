# Call of Duty 2: Overlord Fix

## Installation
The latest version of [Call of Duty 2: Overlord Fix](https://github.com/TGP482/CallofDuty2-OverlordFix/releases) can be found in the Releases page.

### Game Setup
- After downloading Call of Duty 2: Overlord Fix, extract the contents to your Call of Duty 2 directory and overwrite all existing files when prompted.
- You can adjust the mod settings through the Settings overlay, which is opened with <kbd>F10</kbd> by default, whilst the game is running. They can also be adjusted inside `COD2OverlordFix.ini` located in the `plugins` folder.

> [!NOTE]
> Linux / Steam Deck will need the following command to launch the game:
```
WINEDLLOVERRIDES="ddraw=n,b" %command%
```

## Features

### Display
- **Display Mode** - Allows you to change between Fullscreen, Borderless and Windowed modes.
- **Max Frame Rate** - Caps the game's frame rate using the built-in engine limiter, either at your monitor's refresh rate automatically or at a value you pick.
- **Resolution** - Defaults to your desktop resolution and refresh rate on first launch, instead of 640x480.

### Graphics
- **MSAA** - Added 8x multisample anti aliasing, beyond the in-game 4x. Changes are applied with the Apply button.
- **Anisotropic Filtering** - Forces the selected anisotropic filtering level on all textures.

### Field of View
- **Field of View** - Adjusts the base gameplay field of view, which the game otherwise locks at 80, range: 1 - 160.

### General
- **Skip Intro** - Skips the startup logo videos.

### Credits
- [ThirteenAG](https://github.com/ThirteenAG) - [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader)
