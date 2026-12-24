@echo off
rem SPDX-FileCopyrightText: The NyquistOS Project
rem SPDX-License-Identifier: Apache-2.0
rem Prepares a Windows PC, then runs lib\install.py. See INSTALL.md.
setlocal
cd /d "%~dp0"
title NyquistOS installer

net session >nul 2>&1
if errorlevel 1 (
	echo Please close this window, right-click install.bat, and choose
	echo "Run as administrator".
	goto stop
)
if not exist "lib\install.py" (
	echo Please extract the whole ZIP file first: right-click it and choose
	echo "Extract All...". Then start install.bat in the new folder.
	goto stop
)
py -3 -c "import sys; sys.exit(sys.version_info < (3, 10))" >nul 2>&1
if errorlevel 1 (
	echo Python is missing or too old. Install it from
	echo https://www.python.org/downloads/ and start this again.
	goto stop
)
if not exist "%SystemRoot%\System32\drivers\UsbDk.sys" (
	echo The USB driver UsbDk is missing. Install UsbDk_1.0.22_x64.msi from
	echo https://github.com/daynix/UsbDk/releases/latest
	echo then restart the computer and start this again.
	goto stop
)

set "PYTHON=.venv\Scripts\python.exe"
set "MODULES=import usb.core, serial, colorama, Cryptodome.Cipher.AES"
"%PYTHON%" -c "%MODULES%" >nul 2>&1
if not errorlevel 1 goto run
echo Preparing, this takes a minute...
py -3 -m venv --clear .venv
if errorlevel 1 goto failed
"%PYTHON%" -m pip install --quiet --disable-pip-version-check -r lib\requirements.txt
if errorlevel 1 goto failed

:run
"%PYTHON%" lib\install.py %*
goto stop

:failed
echo The preparation failed. Check the internet connection and start this again.

:stop
echo.
pause
