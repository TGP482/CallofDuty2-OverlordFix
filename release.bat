copy bin\COD2OverlordFix.asi data\plugins\COD2OverlordFix.asi
if not exist data\ddraw.dll (
    curl -fL -o ddraw-Win32.zip https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases/download/Win32-latest/ddraw-Win32.zip || exit /b 1
    7z e ddraw-Win32.zip ddraw.dll -odata -y || exit /b 1
    del ddraw-Win32.zip
)

7z a "COD2OverlordFix.zip" ".\data\*" .\THIRD_PARTY.md ^
-xr!*\.gitkeep
