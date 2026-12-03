@echo off
setlocal
"C:\Ruby4Lich5\4.0.5\bin\ruby.exe" "%~dp0skills_live_validation.rb" %*
set "skillsLiveExitCode=%ERRORLEVEL%"
endlocal & exit /b %skillsLiveExitCode%
