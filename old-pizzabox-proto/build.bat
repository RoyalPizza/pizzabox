@echo off

mkdir obj 2>nul
mkdir bin 2>nul

call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1

cl /nologo /c /EHsc /Zi /W4 /std:c++17 /Fdobj\ src\main.cpp /Foobj\main.obj
if %errorlevel% neq 0 goto :fail

link /nologo ^
    obj\main.obj ^
    /OUT:bin\main.exe ^
    user32.lib d3d11.lib dxgi.lib d3dcompiler.lib ^
    /SUBSYSTEM:WINDOWS /DEBUG /PDB:obj\main.pdb

if %errorlevel% neq 0 goto :fail

copy /Y src\shaders\default_ps.hlsl bin\default_ps.hlsl >nul 2>&1
copy /Y src\shaders\default_vs.hlsl bin\default_vs.hlsl >nul 2>&1

echo Build OK → bin\main.exe
exit /b 0

:fail
echo Build FAILED
exit /b 1