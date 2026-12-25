#!/bin/bash
# Run ". /path/to/SiFli-SDK/export.sh" first, then ./build.sh
cd "$(dirname "$0")/project" && scons --board=b7_bridge --board_search_path=../boards -j"${JOBS:-8}" "$@"
