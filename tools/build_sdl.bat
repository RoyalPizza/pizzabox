@echo off
rem Builds SDL3's gamepad support once into lib\SDL3-static.lib and copies its headers to
rem include\SDL3. Not part of build.bat: run it by hand when SDL is updated, from a VS developer
rem prompt (it uses Visual Studio's own CMake and Ninja; the game's build never calls CMake).
rem Usage: tools\build_sdl.bat <path to an extracted SDL3 source release, e.g. SDL3-3.4.22>
rem Only the joystick, HIDAPI and sensor parts are built: no audio, video or rendering. The C
rem runtime is static (/MT), the same as build.bat.
setlocal
cd /d "%~dp0.."
if "%~1"=="" (
    echo usage: tools\build_sdl.bat ^<SDL3 source folder^>
    exit /b 1
)
set SDL_SOURCE=%~1
set SDL_BUILD=obj\sdl-build
if exist %SDL_BUILD% rmdir /s /q %SDL_BUILD%

cmake -S "%SDL_SOURCE%" -B %SDL_BUILD% -G Ninja ^
    -DCMAKE_BUILD_TYPE=Release ^
    -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded ^
    -DSDL_SHARED=OFF -DSDL_STATIC=ON ^
    -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF ^
    -DSDL_AUDIO=OFF -DSDL_VIDEO=OFF -DSDL_GPU=OFF -DSDL_RENDER=OFF -DSDL_CAMERA=OFF ^
    -DSDL_HAPTIC=OFF -DSDL_POWER=OFF -DSDL_DIALOG=OFF -DSDL_TRAY=OFF ^
    -DSDL_JOYSTICK=ON -DSDL_HIDAPI=ON -DSDL_SENSOR=ON
if errorlevel 1 exit /b 1
cmake --build %SDL_BUILD%
if errorlevel 1 exit /b 1

if not exist lib mkdir lib
copy /y %SDL_BUILD%\SDL3-static.lib lib\SDL3-static.lib >nul
if errorlevel 1 exit /b 1
if exist include\SDL3 rmdir /s /q include\SDL3
xcopy /e /i /q "%SDL_SOURCE%\include\SDL3" include\SDL3 >nul
if errorlevel 1 exit /b 1
copy /y "%SDL_SOURCE%\LICENSE.txt" include\SDL3\LICENSE.txt >nul
copy /y "%SDL_SOURCE%\REVISION.txt" include\SDL3\REVISION.txt >nul
echo SDL built: lib\SDL3-static.lib, include\SDL3
