#!/bin/sh
# The release zip: package.sh <build folder> <output folder>. NSP=1 adds the unfinished .nsp packer.
set -e
here=$(cd "$(dirname "$0")/../.." && pwd)
build=$1 out=$2 stage=$(mktemp -d)
data="$stage/SD card/switch/crashwoc-nuworld"
mkdir -p "$data/import" "$out"
cp "$build/CrashWOC-Switch.nro" "$data/"
echo "Put your disc image (.iso, or .bin with its .cue) here." > "$data/import/PUT DISC IMAGE HERE.txt"
if [ "$NSP" = 1 ]; then
  mkdir -p "$stage/NSP" "$build/packer"
  [ -f "$build/packer/sig_key.h" ] || python3 "$here/switch/packer/make_key.py" "$build/packer/sig_key.h"
  x86_64-w64-mingw32-gcc -O2 -s -static -I"$build/packer" "$here/switch/packer/pack.c" -o "$stage/NSP/Make NSP.exe"
  mkdir "$stage/NSP/title"
  for f in main main.npdm control.nacp icon.jpg; do cp "$build/title/$f" "$stage/NSP/title/"; done
fi
cp "$here/switch/README.md" "$stage/README.md"
cp "$here/LICENSE" "$stage/LICENSE.txt"
out=$(cd "$out" && pwd)
rm -f "$out/CrashWOC-Switch.zip"
(cd "$stage" && zip -q -r "$out/CrashWOC-Switch.zip" .)
rm -r "$stage"
