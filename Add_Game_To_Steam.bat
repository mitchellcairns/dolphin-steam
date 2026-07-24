@echo off
title Add Game to Steam - Dolphin Launcher
color 0A

if "%~1"=="" (
    echo.
    echo ===================================================
    echo  Dolphin Steam Shortcut Creator
    echo ===================================================
    echo.
    echo  [!] Please drag and drop an ISO, RVZ, or GCM game file
    echo      onto this batch script file to add it to Steam.
    echo.
    pause
    exit /b
)

set "DOLPHIN_EXE=%~dp0Binary\x64\Release\DolphinNoGUI.exe"

if not exist "%DOLPHIN_EXE%" (
    echo.
    echo [ERROR] Could not find DolphinNoGUI.exe at:
    echo "%DOLPHIN_EXE%"
    echo.
    pause
    exit /b
)

echo.
echo Adding game to Steam: "%~nx1"...
echo.

"%DOLPHIN_EXE%" --add-steam-shortcut "%~1"

if %ERRORLEVEL% EQU 0 (
    echo.
    echo ===================================================
    echo  [SUCCESS] Successfully added "%~nx1" to Steam!
    echo ===================================================
    echo.
    echo  Restart Steam if it is currently running to see
    echo  the new game in your Steam Library.
    echo.
) else (
    echo.
    echo [ERROR] Failed to add "%~nx1" to Steam.
    echo.
)

pause
