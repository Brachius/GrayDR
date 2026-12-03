@echo off
setlocal
"C:\Ruby4Lich5\4.0.5\bin\ruby.exe" "%~dp0workflow_live_validation.rb" %*
set "workflowLiveExitCode=%ERRORLEVEL%"
endlocal & exit /b %workflowLiveExitCode%
