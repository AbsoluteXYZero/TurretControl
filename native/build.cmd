@echo off
rem [ZeroLabs] 2026-11-26 - Builds the native Turret Control with the Visual Studio 2022 Build Tools (MSVC, CMake,
rem Ninja). Output: native\build\TurretControl.exe, copied to ..\dist-native\TurretControl.exe.
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "VSCMAKE=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake"
set "PATH=%VSCMAKE%\CMake\bin;%VSCMAKE%\Ninja;%PATH%"
cd /d "%~dp0"
if not exist build\build.ninja (
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl || exit /b 1
)
cmake --build build || exit /b 1
if not exist ..\dist-native mkdir ..\dist-native
copy /y build\TurretControl.exe ..\dist-native\TurretControl.exe >nul || exit /b 1
echo Built: %~dp0..\dist-native\TurretControl.exe
