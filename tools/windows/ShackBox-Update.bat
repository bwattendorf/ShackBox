@echo off
rem ShackBox update tool for Windows: tools\ic705_update.py, to update the
rem programs on the card over the USB cable or Wi-Fi, take screenshots and
rem use the radio's console. Run it from a command prompt with the tool's
rem options, for example:
rem     ShackBox-Update.bat IC-705\APP.BIN --restart
rem     ShackBox-Update.bat --card IC-705 --restart
rem     ShackBox-Update.bat --shot screen.png
rem     ShackBox-Update.bat --host 192.168.1.50 --password YOURPASS IC-705\APP.BIN --restart
rem Double-clicked with no options, it shows how to use it.
rem It needs Python 3.8 or newer from https://www.python.org/downloads/ and
rem pyserial. It runs only tools\ic705_update.py from this folder: no admin
rem rights, no downloads, nothing else is started.
setlocal
set "HERE=%~dp0"
set "TOOL=%HERE%tools\ic705_update.py"
title ShackBox update

set "PY="
py -3 -c "import sys; sys.exit(0 if sys.version_info >= (3, 8) else 1)" >nul 2>nul && set "PY=py -3"
if not defined PY python -c "import sys; sys.exit(0 if sys.version_info >= (3, 8) else 1)" >nul 2>nul && set "PY=python"
if not defined PY goto nopython

if not exist "%TOOL%" (
  echo tools\ic705_update.py is not next to this file: run it from the
  echo unzipped ShackBox release folder, with every file of the zip beside it.
  set "RC=2"
  goto end
)

%PY% -c "import serial" >nul 2>nul
if errorlevel 1 goto noserial

if "%~1"=="" goto usage

%PY% "%TOOL%" %*
set "RC=%ERRORLEVEL%"
goto end

:usage
echo ShackBox update: run it from a command prompt in this folder, with what to do:
echo.
echo   ShackBox-Update.bat IC-705\APP.BIN --restart          a new APP.BIN over the USB cable
echo   ShackBox-Update.bat --card IC-705 --restart           every ShackBox file of this release
echo   ShackBox-Update.bat --shot screen.png                 what the radio's screen shows
echo   ShackBox-Update.bat --get LOG.TXT                     the radio's log, saved here
echo   ShackBox-Update.bat --host 192.168.1.50 --password YOURPASS IC-705\APP.BIN --restart
echo                                                         the same over Wi-Fi
echo.
echo Start this first, then switch the radio on with the USB cable in.
echo Over Wi-Fi, sending files needs CONSOLE_PASSWORD set in WIFI.TXT on the
echo card (the radio refuses them without one); the USB cable needs none.
echo After an update, power down fully (USB and DC unplugged) and tap POWER.
echo.
echo All of its options:
echo.
%PY% "%TOOL%" --help
set "RC=0"
goto end

:noserial
echo The update tool needs pyserial, a Python package, and it is not installed.
echo Install it once from a command prompt:
echo.
echo   %PY% -m pip install --user pyserial
echo.
echo then run ShackBox-Update.bat again. Nothing was changed.
set "RC=1"
goto end

:nopython
echo The ShackBox update tool needs Python 3.8 or newer, and none was found.
echo.
echo   1. Download Python 3 for Windows from https://www.python.org/downloads/
echo   2. In its installer, tick "Add python.exe to PATH", then Install Now.
echo   3. Close this window and run ShackBox-Update.bat again.
echo.
echo Nothing was changed on this computer or on the radio.
set "RC=1"

:end
echo.
pause
exit /b %RC%
