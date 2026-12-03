@echo off
setlocal
"C:\Ruby4Lich5\4.0.5\bin\ruby.exe" "%~dp0travel_live_validation.rb" %*
set "travelLiveExitCode=%ERRORLEVEL%"
endlocal & exit /b %travelLiveExitCode%
