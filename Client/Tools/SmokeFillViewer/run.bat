@echo off
rem SmokeFillViewer.exe <height map> <out dir>  → <case>.ppm + CSV on stdout
cd /d "%~dp0"
if not exist out mkdir out
bin\SmokeFillViewer.exe ..\..\MainApp\bin\Models\Terrain\Terrain4096.hgt out
