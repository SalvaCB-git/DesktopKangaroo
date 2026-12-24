@echo off
rem Usage: build.bat            compiles into bin\
rem        build.bat package    also makes the ZIP and the installer in dist\ (needs Inno Setup 6)
rem Needs MinGW-w64 from MSYS2, in the PATH or in C:\msys64.
setlocal
cd /d "%~dp0"
where g++ >nul 2>nul || set "PATH=C:\msys64\mingw64\bin;%PATH%"
for /f "tokens=3" %%V in ('findstr /c:"#define VERSION " src\version.h') do set "VER=%%~V"
set APP=bin\DesktopKangaroo
if not exist bin mkdir bin
set FLAGS=-std=c++17 -Os -flto -flto-partition=one -s -static -municode -mwindows -Wall -Wextra -Wno-unknown-pragmas -fno-exceptions -fno-rtti ^
 -ffunction-sections -fdata-sections -fno-threadsafe-statics ^
 -Wl,--gc-sections -Wl,--dynamicbase -Wl,--high-entropy-va -Wl,--nxcompat ^
 -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -DNTDDI_VERSION=0x0A000008

for %%R in (main drawer settings) do windres -I src src\%%R.rc bin\%%R.o || exit /b 1
g++ %FLAGS% src\main.cpp bin\main.o -o %APP%.exe -lole32 -luuid -ladvapi32 || exit /b 1
g++ %FLAGS% src\drawer.cpp src\downloads.cpp src\pictures.cpp src\player.cpp src\playing.cpp bin\drawer.o -o %APP%.Drawer.exe ^
 -lole32 -luuid -ladvapi32 -lshell32 -lshlwapi -lgdi32 -lcomctl32 -ldwmapi -luxtheme -lruntimeobject -lshcore || exit /b 1
g++ %FLAGS% src\settings.cpp bin\settings.o -o %APP%.Settings.exe -ladvapi32 -lcomctl32 -lgdi32 -ldwmapi -luxtheme || exit /b 1
del /q bin\*.o
for %%F in (%APP%*) do echo %%~nxF  %%~zF bytes
if not "%~1"=="package" exit /b 0

if exist dist rmdir /s /q dist
mkdir dist
for %%F in (LICENSE README.md README.es.md) do copy /y %%F bin >nul || exit /b 1
rem Windows' own tar: the one from Git or MSYS2 ignores the .zip and writes a tar file.
"%SystemRoot%\System32\tar.exe" -a -c -f dist\DesktopKangaroo-%VER%-portable.zip -C bin DesktopKangaroo.exe DesktopKangaroo.Drawer.exe ^
 DesktopKangaroo.Settings.exe LICENSE README.md README.es.md || exit /b 1
for %%D in ("%ProgramFiles(x86)%" "%LOCALAPPDATA%\Programs") do if exist "%%~D\Inno Setup 6\ISCC.exe" set "ISCC=%%~D\Inno Setup 6\ISCC.exe"
if not defined ISCC echo Inno Setup 6 was not found: the installer was not built.& exit /b 1
"%ISCC%" /Q /DVersion=%VER% installer\setup.iss || exit /b 1
dir /b dist
