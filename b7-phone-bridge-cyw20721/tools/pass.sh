#!/bin/bash
# after explore.sh: finish every clean routing and keep those that pass the KiCad rule check. Usage: pass.sh <folder printed by explore.sh>
cd "$(dirname "$0")"; X=$1; rm -f $X/ok.txt
try(){ local i=$1 s=$2 k=$X/$1/r$2; export PLACEMENT=placement$i.json; [ $i = 0 ] && export PLACEMENT=placement.json; mkdir $k; cp -r $X/$i/k $k/k; export B7_OUT=$k/k; (B7_TMP=$X/$i SEED=$s python3 apply.py && python3 finish.py && B7_TMP=$k python3 drc.py) > $k/log.txt 2>&1 && echo "$i $s" >> $X/ok.txt; echo "$i/$s $(grep -o 'still separate.*' $k/log.txt) $(tail -1 $k/log.txt | cut -c1-200)"; }
for d in $X/[0-9]; do i=$(basename $d); for s in $(cat $d/clean.txt); do try $i $s & done; done; wait; echo "passed: $(cat $X/ok.txt 2>/dev/null | tr '\n' ';')"
