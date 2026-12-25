#!/bin/bash
# Full rebuild: schematic -> netlist check -> placement -> routing -> pour -> checks -> manufacturing files
set -e; cd "$(dirname "$0")"
python3 gen_sch.py; python3 check_netlist.py; python3 gen_pcb.py; python3 route.py 8; python3 finish.py
W=$(mktemp -d); for n in drc ver exp; do cp -r ../kicad $W/$n; done   # KiCad locks project files, so give each job a copy
B7_OUT=$W/drc B7_TMP=$W python3 drc.py > ../drc-summary.txt & D=$!
B7_OUT=$W/ver python3 verify.py & V=$!; B7_OUT=$W/exp python3 export.py & E=$!
r=0; wait $D || r=1; wait $V || r=1; wait $E || r=1; cat ../drc-summary.txt; exit $r
