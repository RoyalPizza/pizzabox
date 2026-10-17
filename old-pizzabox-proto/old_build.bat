@echo off

echo Setting up MSVC...
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
if %errorlevel% neq 0 (
    echo vcvars64.bat failed
    pause
    exit /b 1
)

rem Create output directories if missing
if not exist "obj" mkdir obj
if not exist "bin" mkdir bin

echo Compiling...
cl /nologo /c /EHsc /Zi /W4 src\main.cpp     /Foobj\main.obj
cl /nologo /c /EHsc /Zi /W4 src\renderer.cpp /Foobj\renderer.obj

if %errorlevel% neq 0 (
    echo Compile failed
    pause
    exit /b 1
)

echo Linking...
link /nologo ^
    obj\main.obj obj\renderer.obj ^
    /OUT:bin\main.exe ^
    d3d11.lib dxgi.lib d3dcompiler.lib user32.lib gdi32.lib ^
    /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup /DEBUG

if %errorlevel% neq 0 (
    echo Link failed
    pause
    exit /b 1
)

echo Copying shaders...
copy src\default.vs bin\default.vs >nul 2>&1
copy src\default.ps bin\default.ps >nul 2>&1

echo Done.
pause