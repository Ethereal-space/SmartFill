@echo off
setlocal
if defined QT_CREATOR_EXE if exist "%QT_CREATOR_EXE%" (
    set "CREATOR=%QT_CREATOR_EXE%"
    goto open
)
for /f "delims=" %%I in ('where qtcreator.exe 2^>nul') do (
    set "CREATOR=%%I"
    goto open
)
if exist "D:\develop\QT\Tools\QtCreator\bin\qtcreator.exe" (
    set "CREATOR=D:\develop\QT\Tools\QtCreator\bin\qtcreator.exe"
    goto open
)
if exist "%SystemDrive%\Qt\Tools\QtCreator\bin\qtcreator.exe" (
    set "CREATOR=%SystemDrive%\Qt\Tools\QtCreator\bin\qtcreator.exe"
    goto open
)
if exist "D:\Qt\Tools\QtCreator\bin\qtcreator.exe" (
    set "CREATOR=D:\Qt\Tools\QtCreator\bin\qtcreator.exe"
    goto open
)
echo Qt Creator was not found. Open SmartFillHMI.pro in Qt Creator manually.
echo You can also set QT_CREATOR_EXE to the full path to qtcreator.exe.
pause
exit /b 1
:open
start "" "%CREATOR%" "%~dp0SmartFillHMI.pro"
exit /b
