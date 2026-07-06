@echo off
REM play.bat - один клик на Windows: собрать движок (нужен g++/MinGW), сгенерировать
REM мир и открыть политическую карту в браузере через локальный сервер (python).
REM Использование:  desktop\play.bat [seed] [years] [map]
setlocal
cd /d "%~dp0\.."
set SEED=%1
if "%SEED%"=="" set SEED=0
set YEARS=%2
if "%YEARS%"=="" set YEARS=8000
set MAP=%3
if "%MAP%"=="" set MAP=map\world_large.world
set PORT=8777

where g++ >nul 2>nul || (echo Nuzhen g++ ^(MinGW-w64, C++17^). & exit /b 1)
where python >nul 2>nul || (echo Nuzhen python. & exit /b 1)

if not exist chronicle.exe (
  echo [1/3] sborka dvizhka...
  g++ -std=c++17 -O2 -Wno-unused-variable -Wno-sign-compare src\chronicle.cpp -Isrc -o chronicle.exe || exit /b 1
)
if not exist viewer\out mkdir viewer\out
echo [2/3] generatsiya mira: map=%MAP% seed=%SEED% years=%YEARS% ...
chronicle.exe "%MAP%" %SEED% --years %YEARS% --map-interval 50 --export-json viewer\out\chronicle.json

echo [3/3] zapusk vyuera: http://localhost:%PORT% ...
start "wf-server" cmd /c "cd viewer && python -m http.server %PORT%"
timeout /t 1 >nul
start "" "http://localhost:%PORT%/worldforge_mod.html?chronicle=out/chronicle.json"
echo V producer vyberite razmer mira 'large' (500x300), zatem vkladka "Strany".
endlocal
