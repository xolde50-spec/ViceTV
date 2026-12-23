@echo off
title ViceTV, xolde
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
echo   The zip is not extracted.
echo   Right-click the zip, choose "Extract All", then run Installer.bat again.
echo.
pause
