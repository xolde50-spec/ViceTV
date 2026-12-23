@echo off
title ViceTV, cree par xolde
if not exist "%~dp0fichiers\installer.ps1" goto zip
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0fichiers\installer.ps1" %*
echo.
pause
exit /b
:zip
echo.
echo   Le zip n'est pas extrait.
echo   Fais clic droit sur le zip, puis "Extraire tout", et relance Installer.bat.
echo.
pause
