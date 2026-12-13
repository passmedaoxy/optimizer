@echo off
rem Builds Optimizer from any command prompt: finds Visual Studio 2022 (with "Desktop
rem development with C++") by itself.
rem   build.cmd           Release: x64\Release\optimizer.exe, the build people download
rem   build.cmd dev       Dev: the same plus the Dev page with testing tools (x64\Dev)
rem   build.cmd clean     Release, rebuilt from scratch
setlocal
cd /d "%~dp0"
set "CONFIG=Release"
set "TARGET=Build"
if /i "%~1"=="dev" set "CONFIG=Dev"
if /i "%~1"=="clean" set "TARGET=Rebuild"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" set "VSWHERE=C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
set "MSBUILD="
if exist "%VSWHERE%" for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -requires Microsoft.Component.MSBuild -find MSBuild\**\Bin\MSBuild.exe`) do set "MSBUILD=%%i"
rem vswhere can come back empty (say, while the Visual Studio Installer updates): look in the usual folders
if not defined MSBUILD for /d %%d in ("%ProgramFiles%\Microsoft Visual Studio\2022\*") do if exist "%%~d\MSBuild\Current\Bin\MSBuild.exe" set "MSBUILD=%%~d\MSBuild\Current\Bin\MSBuild.exe"
if not defined MSBUILD (
    echo Visual Studio 2022 wasn't found. Install it with "Desktop development with C++":
    echo https://visualstudio.microsoft.com/downloads/
    exit /b 1
)

"%MSBUILD%" optimizer.sln -t:%TARGET% -p:Configuration=%CONFIG% -p:Platform=x64 -m -v:minimal -nologo || exit /b 1
echo.
echo Built x64\%CONFIG%\optimizer.exe (run it as administrator)
endlocal
