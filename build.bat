@echo off
setlocal enabledelayedexpansion
cd /d "%~dp0"
if not exist bin mkdir bin
if not exist obj mkdir obj

set DEFINES=/DWIN32_LEAN_AND_MEAN /DNOMINMAX /DUNICODE /D_UNICODE
set COMMON=/nologo /std:c++20 /W4 /WX /GR- /EHsc /MP /Isrc %DEFINES% /Fo:obj\
set FLAGS=%COMMON% /Zi /Od /FS /Fd:obj\
rem Release: whole-program optimization, so calls between files can be inlined.
if "%1"=="release" set FLAGS=%COMMON% /O2 /GL /DNDEBUG
set LINK_FLAGS=
if "%1"=="release" set LINK_FLAGS=/LTCG
set LIBS=user32.lib gdi32.lib ole32.lib d3d11.lib dxgi.lib d3dcompiler.lib xaudio2.lib

rem Engine code is compiled once and linked into the game and the tools.
set ENGINE_SOURCES=
set ENGINE_OBJECTS=
for /r src %%f in (*.cpp) do (
    if /i not "%%~nxf"=="main.cpp" (
        set ENGINE_SOURCES=!ENGINE_SOURCES! "%%f"
        set ENGINE_OBJECTS=!ENGINE_OBJECTS! obj\%%~nf.obj
    )
)
cl %FLAGS% /c %ENGINE_SOURCES%
if errorlevel 1 exit /b 1

cl %FLAGS% src\main.cpp %ENGINE_OBJECTS% /Fe:bin\pizzabox.exe /link %LINK_FLAGS% %LIBS%
if errorlevel 1 exit /b 1
cl %FLAGS% tools\benchmark.cpp %ENGINE_OBJECTS% /Fe:bin\benchmark.exe /link %LINK_FLAGS% %LIBS%
if errorlevel 1 exit /b 1
cl %FLAGS% tools\engine_tests.cpp %ENGINE_OBJECTS% /Fe:bin\engine_tests.exe /link %LINK_FLAGS% %LIBS%
if errorlevel 1 exit /b 1
cl %FLAGS% tools\pack_resources.cpp obj\log.obj obj\file.obj /Fe:bin\pack_resources.exe /link %LINK_FLAGS%
if errorlevel 1 exit /b 1
cl %FLAGS% tools\generate_audio_assets.cpp obj\log.obj obj\file.obj /Fe:bin\generate_audio_assets.exe /link %LINK_FLAGS%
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
set SHADERS=resources/shaders/shimmer.hlsl
bin\pack_resources.exe data.pak %TEXTURES% %AUDIO% %SHADERS%
if errorlevel 1 exit /b 1
