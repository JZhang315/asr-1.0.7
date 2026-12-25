#!/bin/bash
# Build and write the chip over USB-C. New (empty) chip: just plug in. Later: hold the button, plug in USB, keep holding 2 s.
# Same settings as build.sh (SDK, TC, POST). Waits up to 300 s for the board. May need root rights for USB.
WAIT=300 exec "$(dirname "$0")/build.sh"
