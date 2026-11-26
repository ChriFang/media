@echo off
rem ==========================================================================
rem  Build script: locate the Visual Studio C++ toolchain, then call cl.exe.
rem  Only uses Media Foundation from the Windows SDK (no 3rd-party deps).
rem
rem  NOTE: this file uses goto/labels instead of "if ( ... )" blocks on purpose:
rem        a variable that expands to "C:\Program Files (x86)\..." would close
rem        the block early and make cmd.exe fail with "\\Microsoft was unexpected".
rem ==========================================================================
setlocal

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :no_vswhere

set "VSDIR="
"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath > "%TEMP%\video_record_vsdir.txt" 2>nul
if exist "%TEMP%\video_record_vsdir.txt" set /p VSDIR=<"%TEMP%\video_record_vsdir.txt"
del "%TEMP%\video_record_vsdir.txt" >nul 2>&1
if not defined VSDIR goto :no_toolchain

call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 goto :bad_vcvars

pushd "%~dp0"
if not exist "build" mkdir "build"

cl /nologo /std:c++17 /EHsc /O2 /W4 /utf-8 /DUNICODE /D_UNICODE ^
   /Fo:build\ /Fe:build\video_record.exe ^
   src\mf_helpers.cpp src\frame_convert.cpp src\frame_source.cpp src\h264_writer.cpp src\dshow_probe.cpp src\main.cpp ^
   /link mfplat.lib mfreadwrite.lib mfuuid.lib mf.lib ole32.lib shell32.lib advapi32.lib strmiids.lib oleaut32.lib
set "RESULT=%errorlevel%"
popd

if not "%RESULT%"=="0" goto :build_failed

echo.
echo Build succeeded: %~dp0build\video_record.exe
echo Try: build\video_record.exe --list
endlocal
exit /b 0

:no_vswhere
echo [ERROR] vswhere.exe not found - Visual Studio does not seem to be installed.
echo         Install Visual Studio 2022 with the "Desktop development with C++" workload.
exit /b 1

:no_toolchain
echo [ERROR] No C++ toolchain found. Enable the "Desktop development with C++" workload.
exit /b 1

:bad_vcvars
echo [ERROR] Failed to run vcvars64.bat under:
echo         %VSDIR%
exit /b 1

:build_failed
echo.
echo [ERROR] Build failed, exit code %RESULT%
exit /b %RESULT%
