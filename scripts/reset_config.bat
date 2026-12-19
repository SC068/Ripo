@echo off
setlocal
chcp 65001 >nul
cd /d "%~dp0"
".venv\Scripts\python.exe" "scripts\reset_test_config.py"
set "RIPO_RESET_EXIT=%ERRORLEVEL%"
pause
exit /b %RIPO_RESET_EXIT%
