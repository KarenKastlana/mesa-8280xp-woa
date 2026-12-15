@echo off
setlocal
set "SCRIPT_DIR=%~dp0"
if "%SCRIPT_DIR:~-1%"=="\" set "SCRIPT_DIR=%SCRIPT_DIR:~0,-1%"

if exist "%SCRIPT_DIR%\turnip_icd.json" (
    set "TURNIP_DIR=%SCRIPT_DIR%"
) else if exist "C:\Program Files\Turnip\vulkan\turnip_icd.json" (
    set "TURNIP_DIR=C:\Program Files\Turnip\vulkan"
) else (
    echo [ERROR] turnip_icd.json not found next to this script or in C:\Program Files\Turnip\vulkan
    exit /b 1
)

if "%~1"=="" (
    echo Usage: %~nx0 ^<application.exe^> [arguments...]
    echo Tip: You can also drag and drop an .exe onto this script.
    exit /b 1
)

set "VK_DRIVER_FILES=%TURNIP_DIR%\turnip_icd.json"
set "VK_ICD_FILENAMES=%VK_DRIVER_FILES%"

%*
exit /b %ERRORLEVEL%
