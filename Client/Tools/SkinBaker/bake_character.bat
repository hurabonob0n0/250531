@echo off
rem Bakes every FBX in MainApp\bin\Models\Character
rem   Character.fbx -> Character.skm + textures (.dds)      (Mixamo: With Skin)
rem   other *.fbx   -> <name>.anm, clip name = file name    (Mixamo: Without Skin, In Place)
rem The game looks for clips named Idle / Walk / Run. Other clips go into the O key cycle.
setlocal
cd /d "%~dp0"
set "BAKER=%~dp0bin\SkinBaker.exe"
set "DIR=%~dp0..\..\MainApp\bin\Models\Character"

if not exist "%BAKER%" call "%~dp0build.bat"
if not exist "%BAKER%" exit /b 1

if not exist "%DIR%\Character.fbx" (
    echo [bake] %DIR%\Character.fbx not found. Put the Mixamo character there with this name.
    exit /b 1
)

"%BAKER%" model "%DIR%\Character.fbx" "%DIR%\Character.skm"
if errorlevel 1 goto fail

for %%f in ("%DIR%\*.fbx") do (
    if /i not "%%~nf"=="Character" (
        "%BAKER%" anim "%%f" "%DIR%\%%~nf.anm" %%~nf
        if errorlevel 1 goto fail
    )
)

echo.
echo [bake] done. The game now reads only .skm / .anm / .dds
exit /b 0

:fail
echo.
echo [bake] FAILED. See the messages above.
exit /b 1
