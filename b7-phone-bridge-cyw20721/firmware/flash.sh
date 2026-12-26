#!/bin/bash
# Writes the program into the board.   ./flash.sh [debug] [port]        port: /dev/ttyUSB0 (default: the first one)
# Cable: 3.3 V USB-serial cable with the FTDI order (TTL-232R-3V3) on J4. Pin 1 of J4 (GND) = black wire. The board needs power: USB-C or battery.
# The chip waits for a new program when the cable holds its line CTS low during a reset. A closed port does not do this:
# so this script opens the port first and keeps it open until the chip is written.
cd "$(dirname "$0")"; T=dev-env/btsdk-tools/Linux64/ChipLoad/ChipLoad; H=release/b7.hex; [ "$1" = debug ] && { H=build/debug/b7_download.hex; shift; }
port=${1:-$(ls /dev/ttyUSB* /dev/ttyACM* 2>/dev/null | head -1)}
[ -x $T ] || { echo "tools missing: run ./setup.sh first"; exit 1; }; [ -f $H ] || { echo "$H missing: build it first"; exit 1; }
[ -n "$port" ] && [ -e "$port" ] || { echo "no serial port found. Use: ./flash.sh /dev/ttyUSB0"; exit 1; }
{ exec 3<>"$port"; } 2>/dev/null || { echo "cannot open $port. Run once: sudo usermod -aG dialout \$USER   then log out and in again"; exit 1; }
stty -F "$port" 115200 raw -echo -crtscts clocal || exit 1        # port open, no flow control: the cable holds CTS of the chip low
echo "Now touch the pads RST and GND together for a moment (tweezers). Then press Enter."
echo "Without tweezers, if our program is in the chip and a battery is connected: unplug USB-C, hold the button, plug in USB-C, hold 1 s more. Then press Enter."; read -r _
$T -BLUETOOLMODE -PORT "$port" -LAUNCHADDRESS 0x00000000 -BAUDRATE 115200 -NOVERIFY -CHECKCRC -MINIDRIVER release/minidriver.hex -BTP release/b7.btp -CONFIG $H -NOHCIRESET && echo "Done. Take the cable off J4, or touch RST and GND again. The saved watches are erased: pair them again." || { echo "Failed. Check: 3.3 V cable (never 5 V), order of the wires, power of the board. Start this script again, touch RST and GND only when it asks."; exit 1; }
