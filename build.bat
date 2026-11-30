@echo off
setlocal enabledelayedexpansion

echo ============================================
echo   NativeDock - Portable Windows x64 Builder
echo ============================================
echo.

set "ROOT_DIR=%~dp0"
set "BUILD_DIR=%ROOT_DIR%build"
set "OUT_DIR=%BUILD_DIR%\bin"
set "TOOLCHAIN_DIR=%LOCALAPPDATA%\NativeDock\toolchain"
set "W64_DIR=%TOOLCHAIN_DIR%\w64devkit"
set "GXX=g++"
set "WINDRES=windres"

if not exist "%OUT_DIR%" mkdir "%OUT_DIR%"

REM 1. Check if g++ is already in PATH
where g++ >nul 2>&1
if %ERRORLEVEL% EQU 0 (
    echo [INFO] Found g++ in PATH.
    goto :BUILD
)

REM 2. Check if portable w64devkit was already downloaded
if exist "%W64_DIR%\bin\g++.exe" (
    echo [INFO] Found portable w64devkit in "%W64_DIR%".
    set "PATH=%W64_DIR%\bin;%PATH%"
    goto :BUILD
)

REM 3. Download lightweight portable w64devkit (no Visual Studio needed)
echo [INFO] No C++ compiler found.
echo [INFO] Downloading lightweight portable MinGW-w64 (w64devkit)...
echo [INFO] Target folder: "%TOOLCHAIN_DIR%"
echo.

if not exist "%TOOLCHAIN_DIR%" mkdir "%TOOLCHAIN_DIR%"
set "ZIP_PATH=%TOOLCHAIN_DIR%\w64devkit.zip"

powershell -NoProfile -ExecutionPolicy Bypass -Command ^
    "[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12; " ^
    "$rel = Invoke-RestMethod -Uri 'https://api.github.com/repos/skeeto/w64devkit/releases/latest' -Headers @{'User-Agent'='NativeDock-Builder'}; " ^
    "$asset = $rel.assets | Where-Object { $_.name -match '^w64devkit-x64-.*\.zip$' } | Select-Object -First 1; " ^
    "if (-not $asset) { throw 'Could not find w64devkit-x64 zip asset in latest release.' }; " ^
    "Write-Host ('Downloading ' + $asset.name + '...'); " ^
    "Invoke-WebRequest -Uri $asset.browser_download_url -OutFile '%ZIP_PATH%' -UseBasicParsing"

if %ERRORLEVEL% NEQ 0 (
    echo [ERROR] Failed to download w64devkit. Please check your internet connection.
    pause
    exit /b 1
)

echo [INFO] Extracting w64devkit...
powershell -NoProfile -ExecutionPolicy Bypass -Command ^
    "Expand-Archive -Path '%ZIP_PATH%' -DestinationPath '%TOOLCHAIN_DIR%' -Force"

if %ERRORLEVEL% NEQ 0 (
    echo [ERROR] Failed to extract w64devkit.
    pause
    exit /b 1
)

del /f /q "%ZIP_PATH%" >nul 2>&1

if not exist "%W64_DIR%\bin\g++.exe" (
    echo [ERROR] g++.exe not found after extraction.
    pause
    exit /b 1
)

set "PATH=%W64_DIR%\bin;%PATH%"

:BUILD
echo [1/2] Compiling resources (icon + manifest)...
"%WINDRES%" -I "%ROOT_DIR%resources" "%ROOT_DIR%resources\app.rc" -O coff -o "%BUILD_DIR%\app.res"
if %ERRORLEVEL% NEQ 0 (
    echo [ERROR] Resource compilation failed.
    pause
    exit /b 1
)

echo [2/2] Compiling NativeDock.exe (C++17, x64)...
set "SOURCES="
for /r "%ROOT_DIR%src" %%f in (*.cpp) do set "SOURCES=!SOURCES! "%%f""

set "LOG=%BUILD_DIR%\build.log"

"%GXX%" -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -Wno-missing-field-initializers -mwindows ^
    -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00 -D_WIN32_IE=0x0A00 ^
    -finput-charset=UTF-8 -fexec-charset=UTF-8 ^
    -I"%ROOT_DIR%src" ^
    !SOURCES! ^
    "%BUILD_DIR%\app.res" ^
    -o "%OUT_DIR%\NativeDock.exe" ^
    -static -ld2d1 -ldwrite -ld3d11 -ldxgi -ldwmapi -lwindowscodecs -lshcore ^
    -luser32 -lgdi32 -lshell32 -lshlwapi -lole32 -loleaut32 -luuid -lcomdlg32 -lcomctl32 -ladvapi32 -lversion ^
    > "%LOG%" 2>&1

if %ERRORLEVEL% NEQ 0 (
    echo.
    echo [ERROR] Compilation failed. Compiler output lines containing "error":
    echo ---------------------------------------------------------------
    findstr /i /c:"error" "%LOG%"
    echo ---------------------------------------------------------------
    echo Full compiler output: "%LOG%"
    echo.
    pause
    exit /b 1
)

echo.
echo [SUCCESS] Built: "%OUT_DIR%\NativeDock.exe"
findstr /i /c:"warning" "%LOG%" >nul 2>&1
if %ERRORLEVEL% EQU 0 (
    echo [INFO] The compiler emitted warnings - see "%LOG%".
)
echo.
pause
exit /b 0
