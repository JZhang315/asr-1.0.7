#!/bin/bash
# placement loop: write board -> remove overlaps -> write board again -> show what the design-rule check says (before routing)
set -e; cd "$(dirname "$0")"; python3 gen_pcb.py | tail -2; timeout 50 python3 legalize.py; python3 gen_pcb.py | tail -2
B7_TMP=$(mktemp -d) python3 drc.py 2>&1 | grep -vE 'unconnected|via_dangling|silk' | cut -c1-235 | head -${1:-20}
