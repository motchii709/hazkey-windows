@echo off
setlocal
cd /d "%~dp0"
regsvr32 /s hazkey.dll
if errorlevel 1 (
    echo Failed to register hazkey.dll. Run as administrator.
    exit /b 1
)
echo Hazkey IME registered.
echo Enable it in: Settings ^> Time ^& language ^> Language ^> Japanese ^> Keyboard.
endlocal
