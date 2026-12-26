#!/bin/bash
# Shows the log of a debug build (./flash.sh debug).   ./log.sh [port]      Stop with Ctrl+C
# Wiring: USB-C breakout board, D+ -> RX of a 3.3 V USB-serial adapter, GND -> GND. The board runs from its battery.
# The adapter must be able to read 1000000 baud (CP2102N, CH343, FT232R).
port=${1:-$(ls /dev/ttyUSB* /dev/ttyACM* 2>/dev/null | head -1)}
[ -n "$port" ] && [ -e "$port" ] || { echo "no serial port found. Use: ./log.sh /dev/ttyUSB0"; exit 1; }
stty -F "$port" 1000000 raw -echo cs8 -cstopb -parenb || exit 1
echo "$port, 1000000 baud"; exec cat "$port"
