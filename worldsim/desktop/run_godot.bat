@echo off
REM run_godot.bat - "srazu zapustit" desktop-prilozhenie Worldforge (Godot) na Windows.
REM Nahodit ili skachivaet Godot 4.3, sobiraet GDExtension (nuzhen g++/MinGW + scons),
REM zapuskaet proekt.   Ispolzovanie:  desktop\run_godot.bat  [--editor]
setlocal enabledelayedexpansion
cd /d "%~dp0\.."
set VER=4.3-stable
set PROJ=godot_port\worldforge
set GODOTDIR=.godot

REM 1) nayti Godot
set GODOTBIN=
if not "%GODOT%"=="" set GODOTBIN=%GODOT%
if "%GODOTBIN%"=="" for %%F in ("%GODOTDIR%\Godot_v*.exe") do set GODOTBIN=%%F
if "%GODOTBIN%"=="" where godot >nul 2>nul && set GODOTBIN=godot

REM 2) skachat, esli net
if "%GODOTBIN%"=="" (
  echo [1/3] Godot ne nayden - skachivayu...
  if not exist "%GODOTDIR%" mkdir "%GODOTDIR%"
  set ASSET=Godot_v%VER%_win64.exe.zip
  powershell -Command "Invoke-WebRequest -Uri 'https://github.com/godotengine/godot/releases/download/%VER%/!ASSET!' -OutFile '%GODOTDIR%\godot.zip'" || (echo Skachivanie ne udalos & exit /b 1)
  powershell -Command "Expand-Archive -Force '%GODOTDIR%\godot.zip' '%GODOTDIR%'"
  del "%GODOTDIR%\godot.zip"
  for %%F in ("%GODOTDIR%\Godot_v*.exe") do set GODOTBIN=%%F
)
if "%GODOTBIN%"=="" (echo Ne udalos poluchit Godot. Zadayte GODOT=put. & exit /b 1)
echo [1/3] Godot: %GODOTBIN%

REM 3) sobrat rasshirenie, esli net .dll
echo [2/3] Rasshirenie:
if not exist "%PROJ%\bin\libworldforge.windows.template_debug.x86_64.dll" (
  where scons >nul 2>nul || (echo Nuzhen SCons: pip install scons & exit /b 1)
  call bash godot_port\fetch_godot_cpp.sh 4.3 2>nul || (echo Zapustite: bash godot_port/fetch_godot_cpp.sh 4.3 & exit /b 1)
  pushd godot_port\gdextension
  scons platform=windows target=template_debug || (popd & exit /b 1)
  popd
)

echo [3/3] Zapusk %PROJ% ...
"%GODOTBIN%" --path "%PROJ%" --import >nul 2>nul
if "%1"=="--editor" ("%GODOTBIN%" --editor --path "%PROJ%") else ("%GODOTBIN%" --path "%PROJ%")
endlocal
