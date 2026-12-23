@echo off
rem ShackBox EEPROM backup for Windows: tools\eeprom_backup.py reads the
rem IC-705's two settings and calibration EEPROMs through ShackBox's
rem read-only console and saves them twice-checked. Run it from a command
rem prompt, for example:
rem     ShackBox-EEPROM-Backup.bat --serial COM5
rem     ShackBox-EEPROM-Backup.bat --tcp 192.168.1.50 --password YOURPASS
rem Double-clicked with no options, it shows how to use it.
rem The backup is private to your radio: keep it safe, never share it.
rem It needs Python 3.8 or newer from https://www.python.org/downloads/
rem (and pyserial for --serial). It runs only tools\eeprom_backup.py from this
rem folder: no admin rights, no downloads, nothing else is started.
setlocal
set "HERE=%~dp0"
set "TOOL=%HERE%tools\eeprom_backup.py"
title ShackBox EEPROM backup

set "PY="
py -3 -c "import sys; sys.exit(0 if sys.version_info >= (3, 8) else 1)" >nul 2>nul && set "PY=py -3"
if not defined PY python -c "import sys; sys.exit(0 if sys.version_info >= (3, 8) else 1)" >nul 2>nul && set "PY=python"
if not defined PY goto nopython

if not exist "%TOOL%" (
  echo tools\eeprom_backup.py is not next to this file: run it from the
  echo unzipped ShackBox release folder, with every file of the zip beside it.
  set "RC=2"
  goto end
)

if "%~1"=="" goto usage

%PY% "%TOOL%" %*
set "RC=%ERRORLEVEL%"
echo.
echo The backup is private to your radio: keep it safe, and never share it or
echo attach it to a bug report.
goto end

:usage
echo ShackBox EEPROM backup: run it from a command prompt in this folder, with
echo the way to reach the radio (ShackBox running):
echo.
echo   ShackBox-EEPROM-Backup.bat --serial COM5            over the USB cable
echo   ShackBox-EEPROM-Backup.bat --tcp 192.168.1.50       over Wi-Fi
echo   add --password YOURPASS if WIFI.TXT sets CONSOLE_PASSWORD, and
echo   --out FOLDER to choose where it saves (ic705-eeprom-backup here)
echo.
echo It only reads: it reads everything twice and saves only if both reads
echo match. --serial needs pyserial: %PY% -m pip install --user pyserial
echo The backup is private to your radio: keep it safe, never share it.
echo.
echo All of its options:
echo.
%PY% "%TOOL%" --help
set "RC=0"
goto end

:nopython
echo The ShackBox EEPROM backup needs Python 3.8 or newer, and none was found.
echo.
echo   1. Download Python 3 for Windows from https://www.python.org/downloads/
echo   2. In its installer, tick "Add python.exe to PATH", then Install Now.
echo   3. Close this window and run ShackBox-EEPROM-Backup.bat again.
echo.
echo Nothing was changed on this computer or on the radio.
set "RC=1"

:end
echo.
pause
exit /b %RC%
