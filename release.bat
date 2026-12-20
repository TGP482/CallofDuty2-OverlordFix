rem CI has already built with the release number
if not defined CI call build.bat release || exit /b 1

copy bin\COD2OverlordFix.asi data\plugins\COD2OverlordFix.asi
if not exist data\winmm.dll (
    curl -fL -o winmm-Win32.zip https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases/download/Win32-latest/winmm-Win32.zip || exit /b 1
    7z e winmm-Win32.zip winmm.dll -odata -y || exit /b 1
    del winmm-Win32.zip
)
if not exist data\dsound.dll (
    curl -fL -o DSOAL.7z https://github.com/kcat/dsoal/releases/download/latest-master/DSOAL.7z || exit /b 1
    7z e DSOAL.7z DSOAL\Win32\dsound.dll DSOAL\Win32\dsoal-aldrv.dll -odata -y || exit /b 1
    del DSOAL.7z
)

7z a "COD2OverlordFix.zip" ".\data\*" .\THIRD_PARTY.md ^
-xr!*\.gitkeep
