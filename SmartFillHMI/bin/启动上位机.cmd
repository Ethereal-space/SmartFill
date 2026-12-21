@echo off
cd /d "%~dp0"
set "SMARTFILL_DATA_DIR=%~dp0data"
start "" "%~dp0SmartFillHMI.exe" %*
