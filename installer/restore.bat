@echo off
rem SPDX-FileCopyrightText: The NyquistOS Project
rem SPDX-License-Identifier: Apache-2.0
rem Puts the stock firmware back, from the newest backup. See INSTALL.md.
call "%~dp0install.bat" restore %*
