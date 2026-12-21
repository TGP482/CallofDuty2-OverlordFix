# Call of Duty 2: Overlord Fix

<img width="3266" height="946" alt="image (47)" src="https://github.com/user-attachments/assets/e2e912a4-287c-492e-9bee-2abf579b9707" />


## Installation
The latest version of [Call of Duty 2: Overlord Fix](https://github.com/TGP482/CallofDuty2-OverlordFix/releases) can be found in the Releases page.

### Game Setup
- After downloading Call of Duty 2: Overlord Fix, extract the contents to your Call of Duty 2 directory and overwrite all existing files when prompted.
- You can adjust the mod settings inside the in-game options menu whilst the game is running, or through the Settings overlay, which is opened with <kbd>F10</kbd> by default.
- The [Back2Fronts](https://www.moddb.com/mods/back2fronts-mod) mod is supported in single player.
<img width="3840" height="2160" alt="202592~1" src="https://github.com/user-attachments/assets/34b6d4bb-573e-49cc-a186-5f75f1b059a6" />


> [!NOTE]
> Linux / Steam Deck will need the following command to launch the game:
```
WINEDLLOVERRIDES="winmm,dsound=n,b" %command%
```

## Features

### Display
- **Display Mode** - Allows you to change between Fullscreen, Borderless and Windowed modes.
- **Internal Resolution** - Added the option to change the internal resolution to a custom value, to allow for supersampling and downscaling.
- **Scaling Filter** - Sets the internal resolution scaling filter.
- **Max Frame Rate** - Caps the game's frame rate, either at your monitor's refresh rate automatically or at a value you pick.
- **FPS Counter** - Shows a frame rate counter in the top left corner.
- **Ultrawide** - Ultrawide support added.
- **HUD Scale** - Switch between the PC HUD and the Xbox 360 one, which has a larger compass and text, further in from the screen edges.
- **Hit Indicator** - Shows the red marker pointing at whoever hit you.

### Graphics
- **MSAA** - Added 8x multisample anti aliasing, beyond the in-game 4x, to the game's own Anti-aliasing option.
- **Subpixel Morphological Antialiasing (SMAA)** - Enables SMAA to smooth jagged edges across the whole frame with a softer image. SMAA also smooths alpha-tested edges such as fences and foliage, and can be combined with MSAA.
- **Anisotropic Filtering** - Added 2x, 4x, 8x and 16x anisotropic filtering to the game's own Texture Filter option.
- **Console Gamma** - Uses the Xbox 360 gamma curve, either the Call of Duty 2 or the darker Call of Duty Classic one.
- **Ambient Occlusion** - Added screen space ambient occlusion support, soft contact shadows where surfaces meet.
- **Draw Distance** - Keeps characters, props and foliage drawn at full detail from further away, by up to 8x.
- **Objective Glow** - Shows the pulsing gold glow on objectives such as weapons, explosives and radios.

### Field of View
- **Field of View** - Adjusts the base gameplay field of view.
- **Viewmodel Field of View** - Adjusts the first-person viewmodel field of view without affecting the gameplay one.

### Audio
- **EAX** - Restores the Creative Labs EAX sound providers in the sound options through DSOAL.

### Input
- **Raw Mouse Input** - Aiming reads the mouse directly.

### Controller
- **Controller Support** - Added full SDL3 controller support.
- **Stick Layout** - Default or southpaw.
- **Button Layout** - Default, Lefty or Finest Hour.
- **Look Sensitivity** - Gamepad look speed from 0.1 to 20.0, separate from the mouse sensitivity.
- **Look Acceleration** - Toggles the left and right aim acceleration.
- **Invert Axis** - Inverts gamepad look on either axis independently.
- **Vibration Strength** - Rumble strength when firing, melee or taking damage, from 0% to 200%.
- **Aim Assist** - Console aim assist, aim slowdown over a target and a snap when aiming down the sights.

### General
- **Skip Intro** - Skips the startup logo videos.
- **Pause On Focus Loss** - Pauses the game and its sound while the window is in the background or minimized.
- **Achievements** - Restores the single player achievements of the Xbox 360 version, kept for each player profile.
- **Alt+F4** - Added the ability to close the game via Alt+F4.
- **Large Address Aware** - Patches the executable to increase the memory limit from 2 GB to 4 GB (may improve stability).

### Fixes
- Fixed the damage direction indicator appearing small at higher resolutions.
- Fixed the menu cursor moving faster at higher resolutions.
- Fixed the stretched menu cursor above 4:3.
- Fixed an issue where objects, rain and smoke could disappear at higher draw distances, by raising the engine's limit of 2046 models per frame to 13000.
- Fixed a crash that could happen when applying graphics settings that restart the renderer.
- Fixed the "UI_AddMenu: Out of memory" error with mods that add menus, such as Back2Fronts, by raising the single player menu limit from 64 to 128, the same as multiplayer.
- Fixed "Hunk_AllocAlign failed" errors on bigger mod levels, such as Back2Fronts', by giving the game the most level memory com_hunkMegs allows (512 MB).

### Credits
- [ThirteenAG](https://github.com/ThirteenAG) - [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader)
