#!/bin/bash
# Shows the log of the debug program (./build.sh debug, ./flash.sh debug).   ./log.sh [port]     Stop with Ctrl+C
# Wiring: pad LOG (TP2) -> RX of a 3.3 V USB-serial adapter, pad GND (TP3) -> GND.
port=${1:-$(ls /dev/ttyUSB* /dev/ttyACM* 2>/dev/null | head -1)}
[ -n "$port" ] && [ -e "$port" ] || { echo "no serial port found. Use: ./log.sh /dev/ttyUSB0"; exit 1; }
stty -F "$port" 115200 raw -echo cs8 -cstopb -parenb || exit 1
echo "$port, 115200 baud"; exec cat "$port"
