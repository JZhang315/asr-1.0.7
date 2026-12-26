#!/bin/bash
# longer search for a good placement: search.sh [place seconds] [placements]
cd "$(dirname "$0")"; N=${2:-6}; KEEP=$N python3 place.py ${1:-40} 26 | tail -3; X=$(./explore.sh $N 20 4 2>&1 | tee /dev/stderr | tail -1); ./pass.sh $X; echo "DIR $X"
