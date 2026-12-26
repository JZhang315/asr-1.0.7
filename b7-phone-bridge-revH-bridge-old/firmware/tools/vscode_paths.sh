#!/bin/bash
# vscode_paths.sh <sdk folder> <compiler folder name>
# Reads the include folders and defines from the SDK Makefile, so that VS Code finds all functions of the SDK.
mk="$1/Makefile"; root='${workspaceFolder}/firmware/dev-env/sdk'
list(){ sed -n "/^$1 := /,/^\$/p" "$mk" | grep -oE -- "$2[^ \\\\]+" | sed "s/^$2//"; }
inc=$(list INCLUDES -I | grep -vx b7 | while read -r d; do [ ! -d "$1/$d" ] || echo "        \"$root/$d\","; done); def=$(list DEFINES -D | sed 's#.*#        "&",#')
cat <<X
{
  "version": 4,
  "configurations": [
    {
      "name": "Chip (AC6956C)",
      "includePath": [
        "\${workspaceFolder}/firmware/src",
$inc
        "$root/include_lib/driver/cpu/br23/asm",
        "\${workspaceFolder}/firmware/dev-env/$2/pi32v2/include"
      ],
      "defines": [
$def
        "B7_EDITOR"
      ],
      "compilerPath": "",
      "cStandard": "gnu11",
      "intelliSenseMode": "linux-clang-x86"
    },
    {
      "name": "PC tests",
      "includePath": ["\${workspaceFolder}/firmware/src", "\${workspaceFolder}/firmware/tests"],
      "compilerPath": "/usr/bin/gcc",
      "cStandard": "gnu11",
      "intelliSenseMode": "linux-gcc-x64"
    }
  ]
}
X
