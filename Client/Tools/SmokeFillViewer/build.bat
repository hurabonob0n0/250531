@echo off
rem Builds SmokeFillViewer outside the solution (no PCH conflict even when VS is open).
rem Uses the same flood fill code as the engine: ..\..\Engine\private\SmokeFloodFill.cpp
setlocal enabledelayedexpansion
cd /d "%~dp0"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSPATH="
for /f "usebackq tokens=*" %%i in (`"!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH (
    echo [SmokeFillViewer] Visual Studio C++ tools not found.
    exit /b 1
)
call "!VSPATH!\VC\Auxiliary\Build\vcvars64.bat" >nul

if not exist bin mkdir bin
cl /nologo /std:c++17 /EHsc /O2 /MD /utf-8 /W3 /I"..\..\Engine\public" SmokeFillViewer.cpp ..\..\Engine\private\SmokeFloodFill.cpp /Fo"bin\\" /Fe"bin\SmokeFillViewer.exe"
if errorlevel 1 exit /b 1
echo [SmokeFillViewer] build OK: %~dp0bin\SmokeFillViewer.exe
exit /b 0
