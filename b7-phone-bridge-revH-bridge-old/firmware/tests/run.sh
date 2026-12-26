#!/bin/bash
cd "$(dirname "$0")" && T=$(mktemp) && gcc -O2 -Wall -Wextra -fsanitize=undefined,address -I../src test_all.c ../src/line_dsp.c ../src/phone_fsm.c ../src/battery.c -lm -o $T && $T; r=$?; rm -f $T; exit $r
