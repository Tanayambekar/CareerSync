@echo off
cd /d "%~dp0"
echo ===================================================
echo Compiling CareerSync with C++ Web Backend (C++14)...
echo ===================================================

if exist "C:\TDM-GCC-64\bin\g++.exe" (
    set "GPP=C:\TDM-GCC-64\bin\g++.exe"
) else (
    set "GPP=g++"
)

"%GPP%" -std=c++14 -O2 -Wall -Wno-unknown-pragmas -Iinclude src\*.cpp -lws2_32 -lwinhttp -o careersync.exe

if %ERRORLEVEL% EQU 0 (
    echo.
    echo [OK] Built careersync.exe
) else (
    echo.
    echo [ERROR] Compilation failed!
)
if /I not "%~1"=="--nopause" pause
