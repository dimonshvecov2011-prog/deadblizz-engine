@echo off
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0perf_two_clients.ps1" %*
exit /b %ERRORLEVEL%
