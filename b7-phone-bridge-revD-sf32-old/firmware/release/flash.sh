#!/bin/bash
# Usage: ./flash.sh /dev/ttyUSB0      (tool: https://github.com/OpenSiFli/sftool)
# Wire a 3.3 V USB-serial adapter to J3: GND-GND, adapter TX - RXD, adapter RX - TXD. Unplug and replug USB power when it says "connecting".
cd "$(dirname "$0")" && sftool -p "${1:?serial port}" -c SF32LB52 -m nor write_flash "bootloader.bin@0x10008000" "main.bin@0x10020000" "ftab.bin@0x10000000"
