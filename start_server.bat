@echo off
cd /d "%~dp0"
title CareerSync C++ Server
echo ========================================================
echo   CAREERSYNC NATIVE C++ BACKEND SERVER
echo ========================================================
echo.

set "NEED_BUILD=0"
if not exist "careersync.exe" (
    set "NEED_BUILD=1"
) else (
    if exist "C:\TDM-GCC-64\bin\g++.exe" (
        set "HAS_GPP=1"
    ) else (
        where g++ >nul 2>nul && set "HAS_GPP=1" || set "HAS_GPP=0"
    )
    if "%HAS_GPP%"=="1" (
        powershell -NoProfile -Command "$exe=(Get-Item 'careersync.exe').LastWriteTime; if (Get-ChildItem 'src\*.cpp','include\*.h' | Where-Object { $_.LastWriteTime -gt $exe }) { exit 1 } else { exit 0 }" >nul 2>nul
        if errorlevel 1 set "NEED_BUILD=1"
    )
)

if "%NEED_BUILD%"=="1" (
    echo [*] Compiling CareerSync C++ backend...
    call "build.bat" --nopause
    if errorlevel 1 (
        echo [!] Compilation failed!
        pause
        exit /b 1
    )
)

echo [*] Opening CareerSync Web UI in your default browser...
start "" "http://localhost:8080"

echo.
echo [*] Launching C++ HTTP Server on http://localhost:8080/
echo     Keep this window open while using the web application!
echo.
".\careersync.exe" --server 8080

if %ERRORLEVEL% NEQ 0 (
    echo [!] Error running careersync.exe (Error code %ERRORLEVEL%)
    pause
)
