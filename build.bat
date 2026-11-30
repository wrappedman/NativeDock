@echo off
setlocal enabledelayedexpansion

echo ============================================
echo   NativeDock - Windows x64 Build Script
echo ============================================
echo.

set "ROOT_DIR=%~dp0"
set "BUILD_DIR=%ROOT_DIR%build"
set "OUT_DIR=%BUILD_DIR%\bin"

where cmake >nul 2>&1
if %ERRORLEVEL% EQU 0 (
    echo [1/2] Configuring with CMake...
    cmake -S "%ROOT_DIR%" -B "%BUILD_DIR%" -A x64
    if %ERRORLEVEL% NEQ 0 (
        echo [ERROR] CMake configuration failed.
        pause
        exit /b 1
    )

    echo [2/2] Building Release x64...
    cmake --build "%BUILD_DIR%" --config Release
    if %ERRORLEVEL% NEQ 0 (
        echo [ERROR] Build failed.
        pause
        exit /b 1
    )

    echo.
    echo [SUCCESS] Built: "%OUT_DIR%\Release\NativeDock.exe"
    pause
    exit /b 0
)

echo [INFO] CMake not found. Trying MSVC cl.exe directly...
where cl >nul 2>&1
if %ERRORLEVEL% NEQ 0 (
    set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
    if exist "!VSWHERE!" (
        for /f "usebackq tokens=*" %%i in (`"!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
            set "VS_PATH=%%i"
        )
        if defined VS_PATH (
            call "!VS_PATH!\VC\Auxiliary\Build\vcvars64.bat"
        )
    )
)

where cl >nul 2>&1
if %ERRORLEVEL% NEQ 0 (
    echo [ERROR] Neither CMake nor MSVC cl.exe was found.
    echo Please install Visual Studio 2022 with "Desktop development with C++" or CMake.
    pause
    exit /b 1
)

if not exist "%OUT_DIR%" mkdir "%OUT_DIR%"

echo [1/1] Compiling NativeDock.exe with MSVC...
cl /nologo /std:c++17 /O2 /W4 /EHsc /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
    /Fo"%BUILD_DIR%\\" /Fe"%OUT_DIR%\NativeDock.exe" ^
    "%ROOT_DIR%src\main.cpp" ^
    "%ROOT_DIR%src\app\ApplicationCore.cpp" ^
    "%ROOT_DIR%src\window\DockWindow.cpp" ^
    "%ROOT_DIR%src\renderer\DockRenderer.cpp" ^
    /link /SUBSYSTEM:WINDOWS d2d1.lib dwrite.lib dwmapi.lib user32.lib ole32.lib

if %ERRORLEVEL% NEQ 0 (
    echo [ERROR] Compilation failed.
    pause
    exit /b 1
)

echo.
echo [SUCCESS] Built: "%OUT_DIR%\NativeDock.exe"
pause
exit /b 0
