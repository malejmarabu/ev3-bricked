@echo off
rem The command ev3 for Windows
where py >nul 2>nul
if errorlevel 1 (python "%~dp0ev3.pyz" %*) else (py -3 "%~dp0ev3.pyz" %*)
