@echo off
rem Builds SkinBaker outside the solution (no PCH conflict even when VS is open).
rem Output: bin\SkinBaker.exe + assimp DLL
setlocal enabledelayedexpansion
cd /d "%~dp0"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSPATH="
for /f "usebackq tokens=*" %%i in (`"!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH (
    echo [SkinBaker] Visual Studio C++ tools not found.
    exit /b 1
)
call "!VSPATH!\VC\Auxiliary\Build\vcvars64.bat" >nul

if not exist bin mkdir bin
cl /nologo /std:c++17 /EHsc /O2 /MD /utf-8 /W3 /I"..\..\Engine\public" SkinBaker.cpp /Fo"bin\\" /Fe"bin\SkinBaker.exe" /link /LIBPATH:"..\..\Engine\ThirdPartyLib" assimp-vc140-mt.lib
if errorlevel 1 exit /b 1
copy /y "..\..\Engine\ThirdPartyLib\assimp-vc140-mt.dll" bin\ >nul
echo [SkinBaker] build OK: %~dp0bin\SkinBaker.exe
exit /b 0
