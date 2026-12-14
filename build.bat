@echo off
setlocal enabledelayedexpansion
cd /d "%~dp0"
if not exist bin mkdir bin
if not exist obj mkdir obj

set DEFINES=/DWIN32_LEAN_AND_MEAN /DNOMINMAX /DUNICODE /D_UNICODE
rem Third-party headers (include\) are external: their warnings can't fail the build.
set COMMON=/nologo /std:c++20 /W4 /WX /GR- /EHsc /MP /Isrc /Iobj\generated /external:I include /external:W0 %DEFINES% /Fo:obj\
set FLAGS=%COMMON% /Zi /Od /FS /Fd:obj\
rem Release: whole-program optimization, so calls between files can be inlined.
if "%1"=="release" set FLAGS=%COMMON% /O2 /GL /DNDEBUG
set LINK_FLAGS=
if "%1"=="release" set LINK_FLAGS=/LTCG
rem Release games open no console window; the game still starts at main(). Debug keeps the
rem console for the log. The tools always keep it.
set GAME_LINK_FLAGS=
if "%1"=="release" set GAME_LINK_FLAGS=/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup
rem SDL3 (gamepads only) is prebuilt by tools\build_sdl.bat; the rest of its line is what it needs.
set SDL_LIBS=lib\SDL3-static.lib winmm.lib oleaut32.lib version.lib uuid.lib advapi32.lib setupapi.lib shell32.lib dinput8.lib
set LIBS=user32.lib gdi32.lib ole32.lib imm32.lib d3d11.lib dxgi.lib xaudio2.lib %SDL_LIBS%

rem Shaders are compiled here, never by the game; a shader error stops the build. The engine's
rem own shaders become obj\generated\renderer_shaders.hpp, every resources\shaders\*.hlsl a .cso
rem next to it, and the engine tests' shaders go to obj\test-shaders.
if not exist obj\generated mkdir obj\generated
if not exist obj\test-shaders mkdir obj\test-shaders
cl %FLAGS% tools\compile_shaders.cpp src\core\log.cpp src\core\file.cpp /Fe:bin\compile_shaders.exe /link %LINK_FLAGS% d3dcompiler.lib
if errorlevel 1 exit /b 1
bin\compile_shaders.exe engine obj\generated\renderer_shaders.hpp
if errorlevel 1 exit /b 1
for %%f in (resources\shaders\*.hlsl) do (
    bin\compile_shaders.exe pixel "%%f" "resources\shaders\%%~nf.cso"
    if errorlevel 1 exit /b 1
)
for %%f in (tools\test-shaders\*.hlsl) do (
    bin\compile_shaders.exe pixel "%%f" "obj\test-shaders\%%~nf.cso"
    if errorlevel 1 exit /b 1
)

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

rem The game icon. The engine tests link it too, to check the window picks it up.
rc /nologo /fo obj\pizzabox.res resources\pizzabox.rc
if errorlevel 1 exit /b 1

cl %FLAGS% src\main.cpp %ENGINE_OBJECTS% obj\pizzabox.res /Fe:bin\pizzabox.exe /link %LINK_FLAGS% %GAME_LINK_FLAGS% %LIBS%
if errorlevel 1 exit /b 1
cl %FLAGS% tools\benchmark.cpp %ENGINE_OBJECTS% /Fe:bin\benchmark.exe /link %LINK_FLAGS% %LIBS%
if errorlevel 1 exit /b 1
cl %FLAGS% tools\engine_tests.cpp %ENGINE_OBJECTS% obj\pizzabox.res /Fe:bin\engine_tests.exe /link %LINK_FLAGS% %LIBS% psapi.lib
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
set SHADERS=resources/shaders/shimmer.cso resources/shaders/round_mask.cso
bin\pack_resources.exe data.pak %TEXTURES% %AUDIO% %SHADERS%
if errorlevel 1 exit /b 1
