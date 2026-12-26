#!/bin/bash
# Build and write the chip over USB-C.   ./flash.sh   or   ./flash.sh debug
# New (empty) chip: just plug in. Later: hold the button, plug in USB, keep holding 2 s. Waits up to 300 s for the board.
# The board must be connected to THIS computer. "No permission" or board not found: SUDO=sudo ./flash.sh
echo "Waiting for the board: hold the button, plug in USB, keep holding for 2 s."
WAIT=300 exec "$(dirname "$0")/build.sh" "$@"
