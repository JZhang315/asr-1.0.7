#!/bin/bash
# Installs everything that is needed to build the program: Jieli SDK, compiler, packing tools.
# Linux, or Windows with WSL2 (Ubuntu). Needs about 1 GB and internet. You can run it again at any time.
#   ./setup.sh             installs into firmware/dev-env
#   ./setup.sh clean-sdk   puts the SDK back to a fresh copy with our changes
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); env="$here/dev-env"; dl="$env/downloads"
SDK_URL=https://gitlab.zh-jieli.com/soundbox/novisualization/ac695n_soundbox_sdk.git
SDK_COMMIT=7bf7f8b01368563ed9ccfe88a418940b48088a07
BASE=https://jl-update.oss-cn-shenzhen.aliyuncs.com
TC_FILE=jieli-linux-toolchains-20260730.1;       TC_SHA=a1545cddbc451a06bac43eb5cd96d831470c42a97c5c0b1f98879a20fc7647bd
POST_FILE=jieli-linux-post-build-tools-20261215.1; POST_SHA=eef685b78c3513b5241144bd42345002d6d5014a894c8c639584192896c66b5b
say(){ printf '\n== %s\n' "$*"; }

say "1/5 programs on this computer"
miss=""; for p in git curl tar xz make patch gcc iconv sha256sum; do command -v $p >/dev/null || miss="$miss $p"; done
[ -z "$miss" ] || { echo "missing:$miss"; echo "Ubuntu: sudo apt install git curl xz-utils make patch gcc libc6-dev gdb"; exit 1; }
[ "$(uname -m)" = x86_64 ] || { echo "The Jieli compiler runs only on a 64-bit Intel or AMD computer."; exit 1; }
echo ok; mkdir -p "$dl"

get(){ # name, checksum, page with newer versions
    local f="$dl/$1.tar.xz"
    if ! echo "$2  $f" | sha256sum -c --status 2>/dev/null; then
        curl -fL --retry 3 --progress-bar -o "$f.part" "$BASE/$1.tar.xz" || { echo "download failed. Look for this version on $3"; exit 1; }
        mv "$f.part" "$f"
        echo "$2  $f" | sha256sum -c --status || { echo "$f is not the tested file (wrong checksum)"; exit 1; }
    fi
    [ -d "$env/$1" ] || tar xf "$f" -C "$env"
    echo "$1 ok"
}
say "2/5 compiler";      get $TC_FILE $TC_SHA https://pkgman.jieliapp.com/s/linux-toolchain
say "3/5 packing tools"; get $POST_FILE $POST_SHA https://pkgman.jieliapp.com/s/linux-postbuild

say "4/5 Jieli SDK"
# The SDK is kept as one file in dev-env/downloads: copy that folder to another computer and nothing is downloaded again.
sdk="$env/sdk"; arc="$dl/sdk-${SDK_COMMIT:0:8}.tar.xz"
if [ ! -f "$arc" ]; then
    echo "download from the Jieli server: about 70 MB, often slow (up to 30 minutes)"
    tmp="$env/sdk-git"; rm -rf "$tmp"; git init -q --bare "$tmp"; ok=""
    for try in 1 2 3; do
        git -C "$tmp" fetch --progress --depth 1 $SDK_URL $SDK_COMMIT && { ok=1; break; } || echo "try $try failed"
    done
    [ -n "$ok" ] || { echo "The SDK could not be downloaded. Try again later, or copy dev-env/downloads from another computer."; exit 1; }
    git -C "$tmp" archive $SDK_COMMIT | xz -T0 -3 > "$arc.part"; mv "$arc.part" "$arc"; rm -rf "$tmp"
fi
sum=$(sha256sum < "$here/sdk/b7.patch" | cut -c1-64)
if [ "${1:-}" = clean-sdk ] || [ "$(cat "$sdk/.b7_patch" 2>/dev/null)" != "$sum" ]; then     # first time, or our patch has changed
    if [ -d "$sdk" ]; then      # keep the old one: it may contain your own changes
        old="$env/sdk-old-$(date +%Y%m%d-%H%M%S)"; mv "$sdk" "$old"; echo "the old SDK folder is now $old (delete it if you do not need it)"
    fi
    mkdir "$sdk"; tar xf "$arc" -C "$sdk"
    ( cd "$sdk"; git init -q; git config core.autocrlf false; git config core.safecrlf false; git add -A -f . ; git -c user.name=setup -c user.email=setup@localhost commit -q -m "Jieli SDK $SDK_COMMIT" )    # so that "git diff" shows our changes
    patch -d "$sdk" -p1 -s < "$here/sdk/b7.patch"
    echo "$sum" > "$sdk/.b7_patch"
fi
echo "SDK $SDK_COMMIT + b7.patch ok"

say "5/5 settings"
cat > "$env/env.sh" <<X
# made by setup.sh; used by build.sh and flash.sh
SDK="$sdk"
TC="$env/$TC_FILE/pi32v2/bin"
POST="$env/$POST_FILE"
X
"$here/tools/vscode_paths.sh" "$sdk" $TC_FILE > "$here/../.vscode/c_cpp_properties.json"
echo "VS Code paths ok"
printf '\nReady. Next: ./build.sh   (or in VS Code: Ctrl+Shift+B)\n'
