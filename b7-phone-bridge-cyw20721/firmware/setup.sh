#!/bin/bash
# Gets the parts of the Infineon Bluetooth SDK that this program needs (about 40 MB) into dev-env/. ModusToolbox is not needed.
# Needs git, perl and the ARM compiler:  sudo apt install git perl gcc-arm-none-eabi libnewlib-arm-none-eabi
set -e; cd "$(dirname "$0")"; mkdir -p dev-env; cd dev-env
for t in git perl arm-none-eabi-gcc; do command -v $t >/dev/null || { echo "missing: $t.  Install: sudo apt install git perl gcc-arm-none-eabi libnewlib-arm-none-eabi"; exit 1; }; done
get(){ if [ "$(git -C $1 rev-parse HEAD 2>/dev/null)" = $2 ]; then echo "$1: ready"; return; fi
  [ -e $1 ] && { echo "$1 is there but has another version. Move the folder dev-env/$1 away and start again."; return 1; }
  git init -q $1 && git -C $1 remote add origin https://github.com/Infineon/$1.git && git -C $1 fetch -q --depth 1 origin $2 && git -C $1 checkout -q FETCH_HEAD && echo "$1: downloaded"; }
get 20721B2 1a28c20f8f6e4f71798b71e4b0a08c9f6a290266 & a=$!; get btsdk-tools 0943e94ccca9ed871b0e9a6ebfbc126ad50a6d11 & b=$!
get btsdk-include 839d8476f333cd7cefbf368bc91cfd281fc9cc86 & c=$!; get TARGET_CYW920721B2EVK-02 13fd710f66bc374d48997b7596948633a9a3fb29 & d=$!
r=0; for p in $a $b $c $d; do wait $p || r=1; done; [ $r = 0 ] && echo "Ready. Next: ./build.sh" ; exit $r
