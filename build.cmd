@echo off
setlocal
cd /d "%~dp0"
".venv\Scripts\python.exe" scripts\package_windows.py %*
exit /b %errorlevel%
