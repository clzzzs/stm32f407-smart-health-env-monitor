@echo off
cd /d "%~dp0"
set HTTP_PROXY=
set HTTPS_PROXY=
set ALL_PROXY=
py -3 onenet_server.py
if errorlevel 1 pause
