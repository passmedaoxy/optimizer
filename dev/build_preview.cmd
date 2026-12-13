@echo off
rem Builds dev\ui_preview.exe (the UI running on fake data, no admin needed).
rem Works from any prompt: finds Visual Studio 2022 itself if cl isn't on PATH.
setlocal
cd /d "%~dp0.."
where cl >nul 2>nul && goto build
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
rem some shells don't pass ProgramFiles(x86) on: fall back to the usual place
if not exist "%VSWHERE%" set "VSWHERE=C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -property installationPath`) do set "VSDIR=%%i"
rem vswhere can come back empty (say, while the Visual Studio Installer updates): look in the usual folders
if not defined VSDIR for /d %%d in ("%ProgramFiles%\Microsoft Visual Studio\2022\*" "C:\Program Files\Microsoft Visual Studio\2022\*") do if exist "%%~d\VC\Auxiliary\Build\vcvars64.bat" set "VSDIR=%%~d"
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul
:build
if not exist dev\obj mkdir dev\obj
del /q dev\obj\*.obj dev\obj\*.pch 2>nul
rc /nologo /fo dev\obj\optimizer.res resources\optimizer.rc || goto :eof
set "CF=/nologo /std:c++20 /EHsc /O2 /MD /W3 /DUNICODE /D_UNICODE /Ithird_party /Ithird_party\imgui /c"
rem "build_preview.cmd dev" builds the Dev build's window (its Dev page and badge) instead
if /i "%~1"=="dev" set "CF=%CF% /DOPTIMIZER_DEV"
rem "build_preview.cmd debug": symbols, so a crash prints function names and lines
if /i "%~1"=="debug" set "CF=%CF% /Zi /Fd:dev\obj\" & set "LF=/DEBUG"
rem "build_preview.cmd asan": also AddressSanitizer, which stops at the exact line of a memory bug
if /i "%~1"=="asan" set "CF=%CF% /Zi /fsanitize=address /Fd:dev\obj\" & set "LF=/DEBUG"
rem the window's files share a precompiled header (ui\ui_pch.h), built first
cl %CF% /Yc"ui_pch.h" /Fp:dev\obj\ui.pch /Fo:dev\obj\ ui\ui_pch.cpp || goto :eof
cl %CF% /Yu"ui_pch.h" /Fp:dev\obj\ui.pch /Fo:dev\obj\ ui\window.cpp ui\seasons.cpp ui\widgets.cpp ui\uistate.cpp ^
  ui\frame.cpp ui\overlays.cpp ui\page_*.cpp || goto :eof
cl %CF% /Fo:dev\obj\ dev\ui_preview.cpp third_party\imgui\imgui.cpp third_party\imgui\imgui_draw.cpp third_party\imgui\imgui_tables.cpp ^
  third_party\imgui\imgui_widgets.cpp third_party\imgui\imgui_impl_win32.cpp third_party\imgui\imgui_impl_dx11.cpp || goto :eof
link /nologo %LF% /OUT:dev\ui_preview.exe dev\obj\*.obj dev\obj\optimizer.res /SUBSYSTEM:WINDOWS ^
  user32.lib gdi32.lib shell32.lib dwmapi.lib d3d11.lib dxgi.lib d3dcompiler.lib
if /i "%~1"=="asan" for /f "delims=" %%d in ('where clang_rt.asan_dynamic-x86_64.dll') do copy /y "%%d" dev\ >nul
endlocal
