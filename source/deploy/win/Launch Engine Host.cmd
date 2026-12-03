@echo off
setlocal
start "" "%~dp0EngineHost.exe" --profile default --bridge-port 17890 --log "%~dp0EngineHost.log"
endlocal
