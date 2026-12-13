@echo off
echo Compiling CareerSync (C++14)...
C:\TDM-GCC-64\bin\g++.exe -std=c++14 -O2 -Wall -Iinclude src\*.cpp -lws2_32 -o careersync.exe
if %ERRORLEVEL% EQU 0 (
    echo [OK] Built careersync.exe
) else (
    echo [ERROR] Compilation failed!
)
pause
