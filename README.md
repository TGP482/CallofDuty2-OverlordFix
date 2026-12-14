# Call of Duty 2: Overlord Fix

<img width="3266" height="946" alt="image (47)" src="https://github.com/user-attachments/assets/e2e912a4-287c-492e-9bee-2abf579b9707" />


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
- **Internal Resolution** - Added the option to change the internal resolution to a custom value, to allow for supersampling and downscaling.
- **Scaling Filter** - Sets the internal resolution scaling filter.
- **Max Frame Rate** - Caps the game's frame rate, either at your monitor's refresh rate automatically or at a value you pick.
- **FPS Counter** - Shows a frame rate counter in the top left corner.
- **Resolution** - Defaults to your desktop resolution and refresh rate on first launch, instead of 640x480.
- **Ultrawide** - Ultrawide support added.
- **Console HUD** - Uses the Xbox 360 HUD layout: everything placed further in from the screen edges, a bigger compass.

### Graphics
- **MSAA** - Added 8x multisample anti aliasing, beyond the in-game 4x. Changes are applied with the Apply button.
- **Subpixel Morphological Antialiasing (SMAA)** - Enables SMAA to smooth jagged edges across the whole frame with a softer image. SMAA also smooths alpha-tested edges such as fences and foliage, and can be combined with MSAA.
- **Anisotropic Filtering** - Forces the selected anisotropic filtering level on all textures.
- **Console Gamma** - Uses the Xbox 360 gamma curve, either the Call of Duty (2003) one from Pavlov Fix or the darker Call of Duty 2 one, with the brightness slider working in every display mode.
- **Ambient Occlusion** - Added screen space ambient occlusion support, soft contact shadows where surfaces meet.
- **Draw Distance** - Increases how far characters, props, foliage and static objects keep their full detail and stay drawn, from the default up to 2x, 4x or 8x.

### Field of View
- **Field of View** - Adjusts the base gameplay field of view.
- **Viewmodel Field of View** - Adjusts the first-person viewmodel field of view without affecting the gameplay one.

### Audio
- **EAX** - Restores the Creative Labs EAX sound providers in the sound options through DSOAL.

### Input
- **Raw Mouse Input** - Aiming reads the mouse directly.

### Controller
- **Controller Support** - Added full SDL3 controller support with the Xbox 360 button layout, analog movement, menu navigation and button prompts in hints when a controller is in use.
- **Stick Layout** - Default or southpaw.
- **Look Sensitivity** - Gamepad look speed from 0.1 to 20.0, separate from the mouse sensitivity.
- **Invert Axis** - Inverts gamepad look on either axis independently.
- **Vibration Strength** - Rumble strength when firing, melee or taking damage, from 0% to 200%.
- **Aim Assist** - Console aim assist. Aim slowdown over a target and a snap when aiming down the sights.

### General
- **Skip Intro** - Skips the startup logo videos.
- **Pause On Focus Loss** - Pauses the game and its sound while the window is in the background or minimized.
- **Alt+F4** - Added the ability to close the game via Alt+F4.

### Credits
- [ThirteenAG](https://github.com/ThirteenAG) - [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader)
