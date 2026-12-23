@echo off
rem ShackBox setup for Windows: makes the SD card from your own Icom package.
rem Double-click it in the unzipped release folder, or run it from a command
rem prompt with shackbox-setup's options, for example:
rem     ShackBox-Setup.bat --package 705E140.dat --card E:\
rem It needs Python 3.8 or newer from https://www.python.org/downloads/ .
rem It runs only shackbox-setup.py from this folder: no admin rights, no
rem downloads, nothing else is started.
setlocal
set "HERE=%~dp0"
set "TOOL=%HERE%shackbox-setup.py"
title ShackBox setup

set "PY="
py -3 -c "import sys; sys.exit(0 if sys.version_info >= (3, 8) else 1)" >nul 2>nul && set "PY=py -3"
if not defined PY python -c "import sys; sys.exit(0 if sys.version_info >= (3, 8) else 1)" >nul 2>nul && set "PY=python"
if not defined PY goto nopython

if not exist "%TOOL%" (
  echo shackbox-setup.py is not next to this file: run it from the unzipped
  echo ShackBox release folder, with every file of the zip beside it.
  set "RC=2"
  goto end
)

%PY% "%TOOL%" %*
set "RC=%ERRORLEVEL%"
goto end

:nopython
echo ShackBox setup needs Python 3.8 or newer, and none was found.
echo.
echo   1. Download Python 3 for Windows from https://www.python.org/downloads/
echo   2. In its installer, tick "Add python.exe to PATH", then Install Now.
echo   3. Close this window and double-click ShackBox-Setup.bat again.
echo.
echo Nothing was changed on this computer or on any card.
set "RC=1"

:end
echo.
pause
exit /b %RC%
