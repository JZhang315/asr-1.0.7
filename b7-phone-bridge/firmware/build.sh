#!/bin/bash
# Builds the firmware for the Jieli AC6956C on Linux. First time: run ./setup.sh
#   ./build.sh         normal program       -> release/b7.fw, b7.ufw
#   ./build.sh debug   with log on USB D+   -> debug/b7.fw, b7.ufw   (see log.sh)
# Other folders for the tools: SDK=... TC=.../pi32v2/bin POST=... ./build.sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
[ -n "${SDK:-}" ] || [ ! -f "$here/dev-env/env.sh" ] || . "$here/dev-env/env.sh"
[ -n "${SDK:-}" ] && [ -n "${TC:-}" ] && [ -n "${POST:-}" ] || { echo "The tools are not installed yet: run $here/setup.sh"; exit 1; }
mode=${1:-release}
case $mode in release) objs=objs; def="";; debug) objs=objs_debug; def="-DB7_DEBUG";; *) echo "use: build.sh [debug]"; exit 1;; esac
ulimit -n 16384 2>/dev/null || true

if ! grep -q 'b7/b7_app.c' "$SDK/Makefile"; then patch -d "$SDK" -p1 -s < "$here/sdk/b7.patch"; fi
mkdir -p "$SDK/b7" "$here/$mode"
cp -u "$here"/src/*.[ch] "$SDK/b7/"
rm -f "$SDK/cpu/br23/tools/sdk.elf"          # always link again: normal and debug use the same file name
echo "compiling ($mode) ..."
make -C "$SDK" -j"${JOBS:-8}" TOOL_DIR="$TC" RUN_POST_SCRIPT=true BUILD_DIR=$objs EXT_CFLAGS="$def" > "$SDK/b7/build.log" 2>&1 ||
    { grep -E "error|undefined" "$SDK/b7/build.log" | sed -E "s#^(\./)?b7/#$here/src/#" | head -20; echo "build failed, full text: $SDK/b7/build.log"; exit 1; }

w=$(mktemp -d)
trap 'cd /; find "$w" -type f -delete; rmdir "$w"' EXIT
t="$SDK/cpu/br23/tools"
for s in text data data_code overlay_aec; do "$TC/objcopy" -O binary -j ".$s" "$t/sdk.elf" "$w/$s.bin"; done
cd "$w"
"$POST/remove_tailing_zeros" -i overlay_aec.bin -o aec.bin -mark ff > /dev/null
cat text.bin data.bin data_code.bin aec.bin > app.bin
cp "$t"/{uboot.boot,br23loader.bin,cfg_tool.bin,script.ver} .
sed 's/^RESET=PB01_00_0/RESET=PB01_08_0/' "$t/download/standard/isd_config.ini" > isd_config.ini     # button held 8 s = reset
grep -q '^RESET=PB01_08_0' isd_config.ini || { echo "isd_config.ini: reset line not found"; exit 1; }
cp "$t/ota_nor.bin" ota.bin
# with a chip connected over USB in download mode this also writes the chip; without a chip it only makes the files
${SUDO:-} "$POST/isd_download" -tonorflash -dev br23 -boot 0x12000 -div8 -wait "${WAIT:-1}" -uboot uboot.boot -app app.bin -res cfg_tool.bin > pack.log 2>&1 || true
iconv -c -t utf-8 pack.log | grep -E "offline|online|[Ee]rror" || true
[ -s jl_isd.fw ] || { echo "packing failed"; iconv -c -t utf-8 pack.log; exit 1; }
size(){ iconv -c -t utf-8 pack.log | sed -n "s/.*$1 : \(0x[0-9a-fA-F]*\).*/\1/p"; }
need=$(size FLASH_NEED_SIZE); prog=$(size FLASH_BIN_SIZE); store=$(size VM_REAL_SIZE)      # the tool gives all free space to the storage
echo "program: $((prog / 1024)) KB, storage for saved data: $((store / 1024)) KB, chip: 512 KB"
[ $((need)) -le $((0x80000)) ] && [ $((store)) -ge $((0x8000)) ] || { echo "too big for the 512 KB chip (AC6956C4)"; exit 1; }
"$POST/fw_add" -noenc -fw jl_isd.fw -add ota.bin -type 100 -out b7.fw > /dev/null
"$POST/fw_add" -noenc -fw b7.fw -add script.ver -out b7.fw > /dev/null
"$POST/ufw_maker" -fw_to_ufw b7.fw > /dev/null
cp b7.fw b7.ufw "$here/$mode/"
ls -l "$here/$mode"
