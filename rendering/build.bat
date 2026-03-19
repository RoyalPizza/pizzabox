@echo off

setlocal

if not exist "bin" mkdir "bin"
if not exist "obj" mkdir "obj"

echo Compiling...
clang++ -g -Wall -c src\main.cpp -o obj\main.o
if errorlevel 1 goto :fail

echo Linking...
clang++ obj\main.o -o bin\main.exe -luser32 -lgdi32 -lopengl32
if errorlevel 1 goto :fail

echo SUCCESS
goto :end

:fail
echo FAILED

:end
endlocal