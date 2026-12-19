@echo off
setlocal
cd /d "%~dp0"
if exist ".venv\Scripts\python.exe" goto install
where py >nul 2>nul
if not errorlevel 1 (py -3 -m venv .venv) else (python -m venv .venv)
if errorlevel 1 goto fail
:install
".venv\Scripts\python.exe" -m pip install -r requirements-dev.txt
if errorlevel 1 goto fail
echo Setup complete. Open the VBS launcher or run .venv\Scripts\pythonw.exe main.py
pause
exit /b 0
:fail
echo Setup failed. Install Python 3.10 or later and retry.
pause
exit /b 1
