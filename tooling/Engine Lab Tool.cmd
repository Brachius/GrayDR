@echo off
setlocal
"C:\Ruby4Lich5\4.0.5\bin\ruby.exe" "%~dp0engine_lab_tool.rb" %*
set "engineLabExitCode=%ERRORLEVEL%"
endlocal & exit /b %engineLabExitCode%
