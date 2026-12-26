#!/bin/bash
# try the best N placements: route each one for a short time. Usage: explore.sh [N] [route seconds] [seeds each]
cd "$(dirname "$0")"; N=${1:-4}; X=$(mktemp -d)
one(){ export PLACEMENT=placement$1.json; [ $1 = 0 ] && export PLACEMENT=placement.json; mkdir $X/$1; cp -r ../kicad $X/$1/k; export B7_OUT=$X/$1/k B7_TMP=$X/$1 SEEDS=$3; python3 gen_pcb.py > $X/$1/gen.txt; python3 route.py $2 > $X/$1/route.txt; echo "$1: $(tail -1 $X/$1/route.txt) clean[$(cat $X/$1/clean.txt)] $(grep -o 'no path net.*' $X/$1/route.txt | head -1 | cut -c1-230) | $(head -1 $X/$1/gen.txt)"; }
for i in $(seq 0 $((N-1))); do one $i ${2:-20} ${3:-5} & done; wait; echo $X
