#!/bin/bash
cd "$(dirname "$0")" && T=$(mktemp) && gcc -O2 -Wall -Wextra -fsanitize=undefined,address -I../src test_all.c ../src/line_dsp.c ../src/phone_fsm.c ../src/battery.c ../src/numbers.c -lm -o $T && $T; r=$?; [ $r = 0 ] && gcc -O2 -Wall -Wextra -fsanitize=undefined,address -I../src test_cid.c ../src/cid.c -lm -o $T && { $T 60; r=$?; }; rm -f $T; exit $r
