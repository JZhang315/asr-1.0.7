#!/bin/bash
# KiCad board + design.py -> Altium files, then an independent read-back check
set -e; cd "$(dirname "$0")"
python3 gen_schdoc.py; python3 gen_pcbdoc.py; python3 verify_pcbdoc.py "$@" 2>&1 | grep -v Warning
