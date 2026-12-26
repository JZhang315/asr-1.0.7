#!/bin/bash
# route placement.json with many seeds and check every clean result. Usage: many.sh [seeds] [seconds]
cd "$(dirname "$0")"; X=$(mktemp -d); mkdir $X/0; cp -r ../kicad $X/0/k; (export B7_OUT=$X/0/k B7_TMP=$X/0 SEEDS=${1:-24}; python3 gen_pcb.py; python3 route.py ${2:-45} | tail -1); echo "clean: $(cat $X/0/clean.txt)"; ./pass.sh $X; echo "DIR $X"
