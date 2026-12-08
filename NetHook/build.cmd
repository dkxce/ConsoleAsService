@echo off
setlocal

rem Builds NetHook DLL and the injector for both platforms.
rem Usage: build.cmd [Release|Debug]   (default: Release)

set "SLN=%~dp0NetHook.sln"
set "CONFIG=%~1"
if "%CONFIG%"=="" set "CONFIG=Release"

set "MSBUILD="
if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" (
    for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -requires Microsoft.Component.MSBuild -find MSBuild\**\Bin\MSBuild.exe`) do set "MSBUILD=%%i"
)
if not defined MSBUILD set "MSBUILD=%ProgramFiles%\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe"
if not exist "%MSBUILD%" (
    echo MSBuild not found. Install Visual Studio 2022 with the C++ workload.
    exit /b 1
)

for %%p in (x64 Win32) do (
    echo === %%p ^| %CONFIG% ===
    "%MSBUILD%" "%SLN%" /nologo /m /v:m "/t:NetHook;Injector" /p:Configuration=%CONFIG% /p:Platform=%%p
    if errorlevel 1 exit /b 1
)

echo.
echo Built:
echo   %~dp0bin\x64\%CONFIG%\   NetHook64.dll, NetHook64Inject.exe
echo   %~dp0bin\Win32\%CONFIG%\ NetHook32.dll, NetHook32Inject.exe
echo .
cd BuildCSClass
build.cmd
