@echo off
setlocal
cd /d "%~dp0"
rem Builds the 32-bit exe and the installer (release\TC2_Navigator_Setup_<version>.exe)

for /f "tokens=3" %%a in ('findstr /b /c:"#define TCN_VER_STR" version.h') do set "VER=%%~a"

set "ISCC="
if exist "%LOCALAPPDATA%\Programs\Inno Setup 5\ISCC.exe" set "ISCC=%LOCALAPPDATA%\Programs\Inno Setup 5\ISCC.exe"
if exist "%ProgramFiles%\Inno Setup 5\ISCC.exe" set "ISCC=%ProgramFiles%\Inno Setup 5\ISCC.exe"
if exist "%ProgramFiles(x86)%\Inno Setup 5\ISCC.exe" set "ISCC=%ProgramFiles(x86)%\Inno Setup 5\ISCC.exe"

if not defined ISCC goto noiscc

call "%~dp0build32.bat" nopause
if errorlevel 1 goto failed

"%ISCC%" /Q /DAppVer=%VER% installer\TC2_navigator.iss
if errorlevel 1 goto failed

echo.
echo [OK] release\TC2_Navigator_Setup_%VER%.exe
pause
exit /b 0

:noiscc
color 4F
echo [ERROR] Inno Setup 5.6.1 not found - see README.md - Requirements.
pause
exit /b 1

:failed
color 4F
echo [ERROR] Release build failed!
pause
exit /b 1
