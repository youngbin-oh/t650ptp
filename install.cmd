@echo off
rem T650Ptp one-click installer: self-elevates and runs install.ps1.
rem Keep this file next to install.ps1 + the dist\ folder.
powershell -NoProfile -ExecutionPolicy Bypass -Command "Start-Process -Verb RunAs powershell -ArgumentList '-NoProfile -ExecutionPolicy Bypass -File \"%~dp0install.ps1\"'"
