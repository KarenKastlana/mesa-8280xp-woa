@echo off
setlocal
set "SCRIPT_DIR=%~dp0"
if "%SCRIPT_DIR:~-1%"=="\" set "SCRIPT_DIR=%SCRIPT_DIR:~0,-1%"

if "%~1"=="" (
    echo Usage: %~nx0 ^<application.exe^> [arguments...]
    echo Note: Enables TU_EARLY_PREAMBLE_PS=1 and TU_MUTABLE_UBWC=1 for benchmarks ^(e.g. 3DMark^).
    echo       Do NOT use with Eden emulator ^(use run-with-turnip.cmd instead^).
    exit /b 1
)

set "TU_EARLY_PREAMBLE_PS=1"
set "TU_MUTABLE_UBWC=1"
call "%SCRIPT_DIR%\run-with-turnip.cmd" %*
exit /b %ERRORLEVEL%
