#!/bin/sh
# symbolize.sh <CrashWOC-Switch.elf> <crash.log>
grep -o 'nuworld+0x[0-9a-f]*' "$2" | sed 's/nuworld+//' | while read -r at; do
  printf '%s  ' "$at"
  "${DEVKITPRO:-/opt/devkitpro}/devkitA64/bin/aarch64-none-elf-addr2line" -Cfpe "$1" "$at"
done
