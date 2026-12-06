@echo off
setlocal
cd /d "%~dp0"
regsvr32 /u /s hazkey.dll
if errorlevel 1 (
    echo Failed to unregister hazkey.dll.
    exit /b 1
)
echo Hazkey IME unregistered.
endlocal
