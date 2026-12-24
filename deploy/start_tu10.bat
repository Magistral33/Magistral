@echo off
rem ===================================================================
rem  RRS: testovyy zapusk TU10-001 (modul' tu10-head)
rem  Marshrut "Volgodonskaya - Salsk", stsenariy magistral-tu10.
rem ===================================================================
cd /d "%~dp0"
start "" bin\server-daemon.exe

timeout /t 3 /nobreak >nul

cd /d "%~dp0"
start "" bin\simulator.exe --route=volgodonskaya-salsk --scenario=magistral-tu10

timeout /t 3 /nobreak >nul

cd /d "%~dp0bin"
start "" viewer.exe --host-address 127.0.0.1 --port 1992