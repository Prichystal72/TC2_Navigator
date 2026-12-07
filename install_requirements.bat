@echo off
setlocal EnableDelayedExpansion
rem Installs everything needed to BUILD TC2 Navigator: MSYS2 + MinGW-w64 GCC (32-bit and 64-bit) in C:\msys64
rem and Inno Setup 5.6.1 for the installer.
rem Log: install_requirements.log next to this script.
rem Note: messages are printed with !ERR! (delayed expansion) - a ")" in %ERR% would break the if-blocks.

set "LOG=%~dp0install_requirements.log"
set "MSYS=C:\msys64"
set "BASH=C:\msys64\usr\bin\bash.exe"
set "INSTALLER=%TEMP%\msys2-x86_64-latest.exe"
set "ERR="

echo ======================================== > "%LOG%"
echo TC2 Navigator - install build requirements >> "%LOG%"
echo ======================================== >> "%LOG%"
echo ========================================
echo  TC2 Navigator - install build requirements
echo ========================================

rem ---- 1. MSYS2
if exist "%BASH%" (
    echo [OK] MSYS2 already installed in %MSYS%
    echo [OK] MSYS2 already installed >> "%LOG%"
) else (
    echo Downloading the MSYS2 installer...
    curl.exe -L --fail -o "%INSTALLER%" https://repo.msys2.org/distrib/msys2-x86_64-latest.exe >> "%LOG%" 2>&1
    if errorlevel 1 (
        set "ERR=Download of the MSYS2 installer failed - see the log."
    ) else (
        echo Installing MSYS2 to %MSYS% - this takes a few minutes...
        "%INSTALLER%" in --confirm-command --accept-messages --root C:/msys64 >> "%LOG%" 2>&1
        if not exist "%BASH%" set "ERR=MSYS2 installation failed - see the log."
    )
    if exist "%INSTALLER%" del "%INSTALLER%"
)

rem ---- 2. Update MSYS2 (run twice: the first run may update only the core and exit)
if not defined ERR (
    echo Updating MSYS2 packages...
    "%BASH%" -lc "pacman -Syuu --noconfirm" >> "%LOG%" 2>&1
    "%BASH%" -lc "pacman -Syuu --noconfirm" >> "%LOG%" 2>&1
    if errorlevel 1 set "ERR=MSYS2 update failed - see the log."
)

rem ---- 3. GCC toolchains (include windres)
if not defined ERR (
    echo Installing MinGW-w64 GCC toolchains - 32-bit and 64-bit...
    "%BASH%" -lc "pacman -S --needed --noconfirm mingw-w64-i686-gcc mingw-w64-x86_64-gcc" >> "%LOG%" 2>&1
    if errorlevel 1 set "ERR=pacman failed to install the GCC toolchains - see the log."
)

rem ---- 4. Inno Setup 5.6.1 (installer; the last version supporting Windows XP), for the current user only
set "ISCC="
if exist "%LOCALAPPDATA%\Programs\Inno Setup 5\ISCC.exe" set "ISCC=%LOCALAPPDATA%\Programs\Inno Setup 5\ISCC.exe"
if exist "%ProgramFiles%\Inno Setup 5\ISCC.exe" set "ISCC=%ProgramFiles%\Inno Setup 5\ISCC.exe"
if exist "%ProgramFiles(x86)%\Inno Setup 5\ISCC.exe" set "ISCC=%ProgramFiles(x86)%\Inno Setup 5\ISCC.exe"
set "INNO=%TEMP%\innosetup-5.6.1-unicode.exe"
if not defined ERR if defined ISCC (
    echo [OK] Inno Setup 5 already installed
    echo [OK] Inno Setup 5 already installed >> "%LOG%"
)
if not defined ERR if not defined ISCC (
    echo Downloading and installing Inno Setup 5.6.1...
    curl.exe -L --fail -o "%INNO%" https://files.jrsoftware.org/is/5/innosetup-5.6.1-unicode.exe >> "%LOG%" 2>&1
    if errorlevel 1 (
        set "ERR=Download of Inno Setup failed - see the log."
    ) else (
        "%INNO%" /CURRENTUSER /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /DIR="%LOCALAPPDATA%\Programs\Inno Setup 5" >> "%LOG%" 2>&1
        if not exist "%LOCALAPPDATA%\Programs\Inno Setup 5\ISCC.exe" set "ERR=Inno Setup installation failed - see the log."
    )
    if exist "%INNO%" del "%INNO%"
)

rem ---- 5. Check
if not defined ERR (
    for %%F in (mingw32\bin\gcc.exe mingw32\bin\windres.exe mingw64\bin\gcc.exe mingw64\bin\windres.exe) do (
        if not exist "%MSYS%\%%F" set "ERR=Missing %MSYS%\%%F"
    )
)

if defined ERR (
    color 4F
    echo.
    echo [ERROR] !ERR!
    echo [ERROR] !ERR! >> "%LOG%"
    powershell -NoProfile -Command "Add-Type -AssemblyName PresentationFramework; [void][System.Windows.MessageBox]::Show($env:ERR, 'TC2 Navigator - error', 'OK', 'Error')"
) else (
    echo.
    echo [OK] All requirements are installed. You can run build32.bat, build64.bat and make_release.bat.
    echo [OK] Done >> "%LOG%"
)

echo.
pause
