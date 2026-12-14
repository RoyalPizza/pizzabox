@echo off
setlocal enabledelayedexpansion
cd /d "%~dp0"
if not exist bin mkdir bin
if not exist obj mkdir obj

set DEFINES=/DWIN32_LEAN_AND_MEAN /DNOMINMAX /DUNICODE /D_UNICODE
set COMMON=/nologo /std:c++20 /W4 /WX /GR- /EHsc /Isrc %DEFINES% /Fo:obj\
set FLAGS=%COMMON% /Zi /Od /Fd:obj\
if "%1"=="release" set FLAGS=%COMMON% /O2 /DNDEBUG

set TOOL_SOURCES=src\core\log.cpp src\core\file.cpp
cl %FLAGS% tools\pack_resources.cpp %TOOL_SOURCES% /Fe:bin\pack_resources.exe
if errorlevel 1 exit /b 1
cl %FLAGS% tools\generate_audio_assets.cpp %TOOL_SOURCES% /Fe:bin\generate_audio_assets.exe
if errorlevel 1 exit /b 1

set SOURCES=
for /r src %%f in (*.cpp) do set SOURCES=!SOURCES! "%%f"
set LIBS=user32.lib gdi32.lib ole32.lib d3d11.lib dxgi.lib d3dcompiler.lib xaudio2.lib
cl %FLAGS% %SOURCES% /Fe:bin\pizzabox.exe /link %LIBS%
if errorlevel 1 exit /b 1

set MUSIC=resources\audio\music_loop.wav
set SFX_A=resources\audio\sfx_a.wav
set SFX_B=resources\audio\sfx_b.wav
bin\generate_audio_assets.exe %MUSIC% %SFX_A% %SFX_B%
if errorlevel 1 exit /b 1

set TEXTURES=resources/textures/block_red.ppm
set TEXTURES=%TEXTURES% resources/textures/block_green.ppm
set TEXTURES=%TEXTURES% resources/textures/block_blue.ppm
set AUDIO=resources/audio/music_loop.wav resources/audio/sfx_a.wav resources/audio/sfx_b.wav
bin\pack_resources.exe data.pak %TEXTURES% %AUDIO%
if errorlevel 1 exit /b 1
