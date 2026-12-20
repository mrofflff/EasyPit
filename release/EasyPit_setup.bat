@echo off
setlocal EnableExtensions
rem EasyPit setup. Run it from the Automobilista 2 game folder (next to AMS2AVX.exe), after unzipping the mod there.
rem   EasyPit_setup.bat        set up
rem   EasyPit_setup.bat undo   take the mod out again (nothing is deleted: files go to EasyPit_removed)

cd /d "%~dp0"
title EasyPit setup

if not exist "AMS2AVX.exe" if not exist "AMS2.exe" (
    echo This is not the Automobilista 2 game folder: AMS2AVX.exe is not here.
    echo Unzip the mod into the game folder, next to AMS2AVX.exe, and run this file from there.
    goto :fail
)
tasklist /fi "imagename eq AMS2AVX.exe" 2>nul | "%SystemRoot%\System32\findstr.exe" /i "AMS2AVX.exe" >nul && goto :running
tasklist /fi "imagename eq AMS2.exe" 2>nul | "%SystemRoot%\System32\findstr.exe" /i /b "AMS2.exe" >nul && goto :running

if /i "%~1"=="undo" goto :undo

rem ---------- set up ----------
echo EasyPit setup
echo.

rem 1. dinput8.dll must be ReShade (the copy in this zip). Anything else: stop, nothing changed.
if not exist "dinput8.dll" (
    echo dinput8.dll is missing. Unzip the whole mod into this folder again, then run this file again.
    goto :fail
)
call :product "dinput8.dll"
if /i not "%PRODUCT%"=="ReShade" (
    echo WARNING: dinput8.dll in this folder is not ReShade ^(it says "%PRODUCT%"^).
    echo Another program or mod uses that file. Nothing was changed.
    echo Put that program's dinput8.dll back, or ask for help, before using this mod.
    goto :fail
)
echo OK   dinput8.dll is ReShade.

rem 2. An older ReShade as dxgi.dll would load ReShade twice: switch it off (renamed, not deleted).
if exist "dxgi.dll" (
    call :product "dxgi.dll"
    call :dxgi_off
)

rem 3. ReShade.ini: only made if there is none. An existing one is kept as it is.
if exist "ReShade.ini" (
    echo OK   ReShade.ini is already here, kept as it is.
) else (
    copy /y "ReShade.ini.default" "ReShade.ini" >nul || (echo Could not make ReShade.ini. & goto :fail)
    echo.>"EasyPit_setup_made_ReShade.ini.txt"
    echo OK   ReShade.ini made from ReShade.ini.default.
)

if not exist "EasyPit.addon64" (
    echo EasyPit.addon64 is missing. Unzip the whole mod into this folder again.
    goto :fail
)
echo OK   EasyPit.addon64 is here.
if exist "EasyPitVR.dll" (
    echo OK   EasyPitVR.dll is here ^(only used if you tick the experimental VR box^).
) else (
    echo NOTE EasyPitVR.dll is missing. Only the experimental VR panel needs it, the rest works without it.
)
echo.
echo Done. In the game: Options ^> System ^> Shared Memory = "Project CARS 2".
echo In the game press Home for the ReShade window, tab Add-ons, "EasyPit" for the settings.
goto :end

:dxgi_off
if /i not "%PRODUCT%"=="ReShade" (
    echo OK   dxgi.dll is not ReShade ^("%PRODUCT%"^), left as it is.
    exit /b 0
)
if exist "dxgi.dll.pitmod-off" (
    if exist "dxgi.dll.pitmod-off.old" del /q "dxgi.dll.pitmod-off.old"
    ren "dxgi.dll.pitmod-off" "dxgi.dll.pitmod-off.old"
)
ren "dxgi.dll" "dxgi.dll.pitmod-off" || (echo Could not rename dxgi.dll. & exit /b 1)
echo OK   An older ReShade dxgi.dll was renamed to dxgi.dll.pitmod-off ^(ReShade now loads as dinput8.dll^).
exit /b 0

rem ---------- undo ----------
:undo
echo EasyPit: undo
echo.
if not exist "EasyPit_removed" mkdir "EasyPit_removed"
if exist "EasyPit.addon64" move /y "EasyPit.addon64" "EasyPit_removed\" >nul && echo OK   EasyPit.addon64 moved to EasyPit_removed.
if exist "EasyPitVR.dll" move /y "EasyPitVR.dll" "EasyPit_removed\" >nul && echo OK   EasyPitVR.dll moved to EasyPit_removed.
if exist "dinput8.dll" (
    call :product "dinput8.dll"
    call :undo_dinput8
)
if exist "EasyPit_setup_made_ReShade.ini.txt" (
    if exist "ReShade.ini" move /y "ReShade.ini" "EasyPit_removed\" >nul && echo OK   ReShade.ini ^(made by the setup^) moved to EasyPit_removed.
    del /q "EasyPit_setup_made_ReShade.ini.txt"
)
if exist "dxgi.dll.pitmod-off" (
    if exist "dxgi.dll" (
        echo NOTE dxgi.dll.pitmod-off was not renamed back: there is a dxgi.dll already.
    ) else (
        ren "dxgi.dll.pitmod-off" "dxgi.dll" && echo OK   Your older ReShade dxgi.dll is back.
    )
)
echo.
echo Done. The mod is out of the game. EasyPit_removed can be deleted when you like.
goto :end

:undo_dinput8
if /i "%PRODUCT%"=="ReShade" (
    move /y "dinput8.dll" "EasyPit_removed\" >nul && echo OK   dinput8.dll ^(ReShade^) moved to EasyPit_removed.
) else (
    echo OK   dinput8.dll is not ReShade, left as it is.
)
exit /b 0

rem ---------- helpers ----------
:product
set "PRODUCT="
for /f "usebackq delims=" %%P in (`powershell -NoProfile -Command "(Get-Item -LiteralPath '%~1').VersionInfo.ProductName"`) do set "PRODUCT=%%P"
if not defined PRODUCT set "PRODUCT=unknown"
exit /b 0

:running
echo Automobilista 2 is running. Close the game first, then run this file again.
goto :fail

:fail
echo.
pause
endlocal
exit /b 1

:end
echo.
pause
endlocal
exit /b 0
