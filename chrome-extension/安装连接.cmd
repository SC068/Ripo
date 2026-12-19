@echo off
setlocal
cd /d "%~dp0.."
".venv\Scripts\python.exe" scripts\install_chrome_extension.py
if errorlevel 1 (
    echo Installation failed.
    pause
    exit /b 1
)
echo Native connection ready. Load the chrome-extension folder at chrome://extensions .
pause
