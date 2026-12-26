@echo off
rem Writes the program into the board from Windows.   flash.bat COM5
rem The cable must hold the line CTS of the chip low during the reset: PowerShell opens the port (RTS on) while you touch the pads.
if "%1"=="" (echo Use: flash.bat COM5   ^(number of the serial port: see the Windows device manager^) & exit /b 1)
cd /d %~dp0
if not exist dev-env\btsdk-tools\Windows\ChipLoad\ChipLoad.exe (echo Tools missing: run setup.sh first ^(in WSL^) and copy the folder dev-env here & exit /b 1)
powershell -NoProfile -Command "$ErrorActionPreference='Stop'; try { $p=New-Object System.IO.Ports.SerialPort '%1',115200; $p.RtsEnable=$true; $p.Open(); Read-Host 'Touch the pads RST and GND together for a moment (tweezers). Then press Enter'; $p.Close() } catch { Write-Host $_; exit 1 }"
if errorlevel 1 (echo Cannot open %1. Is another program using it? & exit /b 1)
dev-env\btsdk-tools\Windows\ChipLoad\ChipLoad.exe -BLUETOOLMODE -PORT %1 -LAUNCHADDRESS 0x00000000 -BAUDRATE 115200 -NOVERIFY -CHECKCRC -MINIDRIVER release\minidriver.hex -BTP release\b7.btp -CONFIG release\b7.hex -NOHCIRESET
if errorlevel 1 (echo Failed. Check the cable ^(3.3 V^), the order of the wires and the power of the board, then try again.) else (echo Done. Take the cable off J4. Pair the watches again.)
