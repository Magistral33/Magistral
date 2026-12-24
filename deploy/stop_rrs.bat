@echo off
taskkill /F /IM simulator.exe 2>nul
taskkill /F /IM viewer.exe 2>nul
taskkill /F /IM server-daemon.exe 2>nul
taskkill /F /IM admin-panel.exe 2>nul