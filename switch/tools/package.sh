#!/bin/sh
# The release's CrashWOC-Switch-<version>.nro, named as the Vita's .vpk is: package.sh <build folder> <output folder>.
# The tag is CrashWOC-Switch-v<version>. NSP=1 adds a folder with the unfinished .nsp packer.
set -e
here=$(cd "$(dirname "$0")/../.." && pwd)
build=$1 out=$2
version=$(sed -n 's/^NW_SWITCH_VERSION:STRING=//p' "$build/CMakeCache.txt")
mkdir -p "$out"
cp "$build/CrashWOC-Switch.nro" "$out/CrashWOC-Switch-$version.nro"
if [ "$NSP" = 1 ]; then
  mkdir -p "$out/NSP/title" "$build/packer"
  [ -f "$build/packer/sig_key.h" ] || python3 "$here/switch/packer/make_key.py" "$build/packer/sig_key.h"
  x86_64-w64-mingw32-gcc -O2 -s -static -I"$build/packer" "$here/switch/packer/pack.c" -o "$out/NSP/Make NSP.exe"
  for f in main main.npdm control.nacp icon.jpg; do cp "$build/title/$f" "$out/NSP/title/"; done
fi
