#!/usr/bin/env bash
# Assembles the PS5 title folder from a build: ps5/title/make_title.sh <build dir> [<output dir>]
# <output dir>/<title id>/ is a directory title for ShadowMountPlus (/data/homebrew/<title id>).
set -euo pipefail
: "${PS5_VULKAN:?set PS5_VULKAN to the PS5_Vulkan checkout}"
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
src=$(cd -- "$here/../.." && pwd)
build=$(cd -- "$1" && pwd)
out=${2:-$build/dist}
title_id=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["titleId"])' "$here/param.json")
app=$out/$title_id
rm -rf -- "$app"
mkdir -p "$app/sce_sys" "$app/sce_module" "$app/licenses/Mesa"
cp "$build/NuWorld" "$app/eboot.bin"
cp "$here/param.json" "$here/icon0.png" "$here/pic0.dds" "$here/pic1.dds" "$app/sce_sys/"
cp "$PS5_VULKAN/runtime/libc.prx" "$app/sce_module/libc.prx"
cp "$here/README.txt" "$here/CREDITS.txt" "$app/"
L=$app/licenses
cp "$src/LICENSE" "$L/GPL-3.0.txt"
cp "$PS5_VULKAN/LICENSE" "$L/PS5_Vulkan.txt"
mesa=${PS5_MESA:-$PS5_VULKAN/../PS5_Mesa}
cp "$mesa/docs/license.rst" "$L/Mesa/license.rst"
cp -r "$mesa/licenses/." "$L/Mesa/"
deps=${NW_PS5_DEPS:-$PS5_VULKAN/..}
cp "$deps/SDL3/LICENSE.txt" "$L/SDL3.txt"
cp "$deps/glslang/LICENSE.txt" "$L/glslang.txt"
cp "$deps/volk/LICENSE.md" "$L/volk.txt"
cp "$deps/vma/LICENSE.txt" "$L/VulkanMemoryAllocator.txt"
imgui=$(find "$build" "$src/build" -maxdepth 4 -type d -name imgui-src 2>/dev/null | head -1)
[[ -n $imgui ]] && cp "$imgui/LICENSE.txt" "$L/imgui.txt"
cp "$src/assets/fonts/OFL.txt" "$L/AtkinsonHyperlegible-OFL.txt" 2>/dev/null || true
"$PS5_VULKAN/build/host/ps5-native-tool" self --inspect --file "$app/eboot.bin" > /dev/null
printf 'title: %s (eboot.bin %s bytes)\n' "$app" "$(stat -c %s "$app/eboot.bin")"
