#!/bin/bash
# Run once: gets every source and tool the firmware needs into dev-env/. Nothing outside this folder is changed.
# Ubuntu / Debian / WSL2 packages needed first:
#   sudo apt install git cmake ninja-build gcc gcc-arm-none-eabi libnewlib-arm-none-eabi python3 python3-venv unzip curl dfu-util
set -e; cd "$(dirname "$0")"; mkdir -p dev-env; cd dev-env
for t in git cmake ninja gcc arm-none-eabi-gcc python3 unzip curl; do command -v $t >/dev/null || { echo "missing program: $t (see the apt line at the top of setup.sh)"; exit 1; }; done

# exact versions; change them only together with a full test run
BTSTACK=80847419689c627717684551d3dde0e8c47299cf        # BlueKitchen BTstack, December 2026
HAL=d38485c51f33402422a2e439e85ce86a110eb28d            # ST stm32h5xx_hal_driver
DEVICE=884b8dc78e41cbfca008363342b17f4a9e8641f7         # ST cmsis_device_h5
CORE=1f0cb46299afcb71934d25ce1763915d407c2a5b           # ST cmsis_core
SP_URL=https://bluekitchen-gmbh.com/files/ti/service-packs/cc256xc_bt_sp_v1.5.zip
SP_SHA=                                                  # filled in below by the first check
. ../patches/service-pack.sha256

get(){ # folder url commit
    [ "$(git -C $1 rev-parse HEAD 2>/dev/null)" = "$3" ] && return
    rm -rf $1; git init -q $1; git -C $1 fetch -q --depth 1 $2 $3; git -C $1 checkout -q FETCH_HEAD; echo "got $1 $3"
}
get btstack https://github.com/bluekitchen/btstack.git $BTSTACK & a=$!
get hal https://github.com/STMicroelectronics/stm32h5xx_hal_driver.git $HAL & b=$!
get device https://github.com/STMicroelectronics/cmsis_device_h5.git $DEVICE & c=$!
get core https://github.com/STMicroelectronics/cmsis_core.git $CORE & d=$!
wait $a; wait $b; wait $c; wait $d

# our small change to BTstack: every watch has its own call state
git -C btstack checkout -q -- . && git -C btstack apply ../../patches/btstack-hfp-ag-multi.patch

# TI service pack for the CC2564C (firmware patch for the Bluetooth chip), converted to C.
# The Bluetooth LE part is left out: this board does not use it.
if [ ! -s cc2564c/cc2564c_init.c ]; then
    rm -rf cc2564c; mkdir cc2564c
    curl -sSfL -m 120 -o cc2564c/sp.zip "$SP_URL"
    echo "$SP_SHA  cc2564c/sp.zip" | sha256sum -c --quiet
    (cd cc2564c && unzip -q sp.zip -d sp)
    f=$(find cc2564c/sp -name 'initscripts-TIInit_6.12.26.bts' | head -1)
    (cd cc2564c && python3 -I ../btstack/chipset/cc256x/convert_bts_init_scripts.py "../$f" "" cc2564c_init.c >/dev/null)
fi

# Python packages for the Bluetooth simulation test
[ -x venv/bin/python ] || python3 -m venv venv
venv/bin/python -c 'import bumble' 2>/dev/null || venv/bin/pip install -q bumble==0.0.236
echo "dev-env is ready"
