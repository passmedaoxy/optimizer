@echo off
rem Builds and runs dev\fw_test.exe: the framework's store and registry changes, checked under
rem HKCU\Software\OptimizerFrameworkTest (no administrator needed; the key is deleted afterwards).
setlocal
cd /d "%~dp0.."
where cl >nul 2>nul && goto build
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" set "VSWHERE=C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR for /d %%d in ("%ProgramFiles%\Microsoft Visual Studio\2022\*" "C:\Program Files\Microsoft Visual Studio\2022\*") do if exist "%%~d\VC\Auxiliary\Build\vcvars64.bat" set "VSDIR=%%~d"
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul
:build
if not exist dev\obj mkdir dev\obj
cl /nologo /std:c++20 /EHsc /O2 /W3 /DUNICODE /D_UNICODE /Ithird_party /Fo:dev\obj\ /Fe:dev\fw_test.exe ^
  dev\fw_test.cpp framework\change.cpp framework\store.cpp advapi32.lib ole32.lib powrprof.lib || exit /b 1
dev\fw_test.exe
endlocal & exit /b %errorlevel%
