#!/bin/bash
# Full rebuild: schematic -> netlist check -> placement -> routing -> pour -> checks -> manufacturing files
set -e; cd "$(dirname "$0")"
python3 gen_sch.py; python3 check_netlist.py; python3 gen_pcb.py
# route with several seeds, then keep the first one that passes the real KiCad design-rule check
R=$(mktemp -d); cp -r ../kicad $R/base; B7_OUT=$R/base B7_TMP=$R python3 route.py ${1:-45} || true
[ -s $R/clean.txt ] || { echo 'no clean routing'; exit 1; }
try(){ mkdir $R/s$1; cp -r ../kicad $R/s$1/k; B7_OUT=$R/s$1/k B7_TMP=$R SEED=$1 python3 apply.py && B7_OUT=$R/s$1/k python3 finish.py && B7_OUT=$R/s$1/k B7_TMP=$R/s$1 python3 drc.py; }
for s in $(cat $R/clean.txt); do (try $s > $R/s$s.txt 2>&1 && echo $s >> $R/pass.txt || true) & done; wait
[ -s $R/pass.txt ] || { echo 'no seed passed DRC'; for f in $R/s*.txt; do tail -1 $f; done; grep -hE '^\[(cl|un|it|co|sh|ho|st)' $R/s$(head -c1 $R/clean.txt).txt | cut -c1-260; exit 1; }
S=$(sort -n $R/pass.txt | head -1); echo "seeds passing DRC: $(sort -n $R/pass.txt | tr '\n' ' ')- using $S"; cp $R/s$S/k/*.kicad_pcb ../kicad/; grep stitch $R/s$S.txt
W=$(mktemp -d); for n in drc ver exp; do cp -r ../kicad $W/$n; done   # KiCad locks project files, so give each job a copy
B7_OUT=$W/drc B7_TMP=$W python3 drc.py > ../drc-summary.txt & D=$!
B7_OUT=$W/ver python3 verify.py & V=$!; B7_OUT=$W/exp python3 export.py & E=$!
r=0; wait $D || r=1; wait $V || r=1; wait $E || r=1; cat ../drc-summary.txt; exit $r
