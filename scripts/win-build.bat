@echo off
rem Compila o Belka na maquina Windows. Chamado por scripts/win-remote.sh a partir de C:\belka-build\src.
setlocal EnableDelayedExpansion
chcp 65001 >nul

for %%I in ("%~dp0..\..") do set "ROOT=%%~fI"
set "SRC=%ROOT%\src"
set "BUILD=%ROOT%\build"

set "TEST=0"
echo %*| findstr /i /c:"--test" >nul && set "TEST=1"

set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
set "CMAKE=%LOCALAPPDATA%\Microsoft\WinGet\Links\cmake.exe"
set "CTEST=%LOCALAPPDATA%\Microsoft\WinGet\Links\ctest.exe"
set "NINJA=%LOCALAPPDATA%\Microsoft\WinGet\Links\ninja.exe"
set "QT_PREFIX=C:\Qt\6.8.3\msvc2022_64"
set "TOOLCHAIN=C:\vcpkg\scripts\buildsystems\vcpkg.cmake"

if not exist "%VCVARS%" (
    echo Nao achei vcvars64.bat em "%VCVARS%"
    exit /b 1
)
call "%VCVARS%" >nul
if errorlevel 1 exit /b 1

echo === configurar
"%CMAKE%" -S "%SRC%" -B "%BUILD%" -G Ninja ^
    -DCMAKE_BUILD_TYPE=Debug ^
    -DCMAKE_MAKE_PROGRAM="%NINJA%" ^
    -DCMAKE_TOOLCHAIN_FILE="%TOOLCHAIN%" ^
    -DCMAKE_PREFIX_PATH="%QT_PREFIX%"
if errorlevel 1 exit /b 1

echo === compilar
"%CMAKE%" --build "%BUILD%" -- -k 0
if errorlevel 1 exit /b 1

if "%TEST%"=="1" (
    echo === testes
    cd /d "%BUILD%"
    "%CTEST%" --output-on-failure
    if errorlevel 1 exit /b 1
)

exit /b 0
