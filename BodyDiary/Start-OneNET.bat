@echo off
cd /d "%~dp0"
py -3 onenet_server.py
if errorlevel 1 pause
