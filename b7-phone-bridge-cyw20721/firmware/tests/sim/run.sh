#!/bin/bash
# The Bluetooth part (bt.c, main.c) with simulated watches, on a PC.   V=1 run.sh shows every check
cd "$(dirname "$0")"; O=$(mktemp -d); S=../../src
gcc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-misleading-indentation -Wno-sign-compare -Wno-missing-field-initializers -fsanitize=undefined,address \
  -include sdk_pc.h -I. -I$S -I$S/chip -o $O/sim sim.c $S/chip/bt.c $S/chip/main.c $S/*.c -lm 2>&1 | grep -E "error|warning" | head -20
P="0 1 2 3 3.7 3.19 3.55 3.1234"      # 3.x = disorder with another start value
for p in $P; do timeout 100 $O/sim ${p/./ } > $O/$p.txt 2>&1 & done; wait
for p in $P; do if [ -n "$V" ]; then echo "--- part $p"; cat $O/$p.txt; else grep -E "^FAIL|wrong use|ERROR|runtime|^==" $O/$p.txt | head -20; fi; grep -q "^==" $O/$p.txt || { echo "FAIL part $p: stopped"; tail -5 $O/$p.txt; }; done
! grep -qE "^FAIL|ERROR|runtime error" $O/*.txt && [ "$(cat $O/*.txt | grep -c '^==')" = 8 ]
