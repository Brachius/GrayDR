@echo off
setlocal
"C:\Ruby4Lich5\4.0.5\bin\ruby.exe" "%~dp0room_capture_run.rb" %*
set "roomCaptureExitCode=%ERRORLEVEL%"
endlocal & exit /b %roomCaptureExitCode%
