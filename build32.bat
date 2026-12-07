@echo off
setlocal
cd /d "%~dp0"
rem windres needs gcc (preprocessor) in PATH
set "PATH=C:\msys64\mingw32\bin;%PATH%"
echo Building TC2 Navigator (32-bit)...

rem next build number
for /f "tokens=3" %%a in (build_number.h) do set /a BUILD=%%a+1
>build_number.h echo #define TCN_BUILD %BUILD%
echo Build %BUILD%

echo Compiling icon...
windres.exe app_icon.rc -O coff -o app_icon32.res
if errorlevel 1 (
    color 4F
    echo [ERROR] Icon compilation failed!
    if /i not "%1"=="nopause" pause
    exit /b 1
)

gcc.exe -o TC2_navigator32.exe -O2 -static -mwindows TC2_navigator.c app_icon32.res -luser32 -lgdi32 -lshell32 -lcomctl32
if errorlevel 1 (
    color 4F
    echo [ERROR] Build failed!
    if /i not "%1"=="nopause" pause
    exit /b 1
)
echo [OK] Build completed: TC2_navigator32.exe
if /i not "%1"=="nopause" pause
