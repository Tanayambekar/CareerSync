@echo off
cd /d "%~dp0"
title CareerSync C++ Server
echo ========================================================
echo   CAREERSYNC NATIVE C++ BACKEND SERVER
echo ========================================================
echo.

if not exist "careersync.exe" (
    echo [!] careersync.exe not found. Compiling now...
    call "build.bat"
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
