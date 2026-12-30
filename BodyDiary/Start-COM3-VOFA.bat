@echo off
cd /d "%~dp0"
set HTTP_PROXY=
set HTTPS_PROXY=
set ALL_PROXY=
py -3 serial_server.py --port COM3 --vofa 1346
if errorlevel 1 pause
