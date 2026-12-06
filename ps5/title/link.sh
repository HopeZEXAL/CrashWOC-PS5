#!/usr/bin/env bash
# The PS5 link of NuWorld, run by CMake in place of the compiler's (ps5/cmake/ps5-title.cmake):
#   link.sh <output> <objects...> -- <libraries and linker flags...>
# NuWorld, SDL 3, NWGL, glslang and RADV in one PIE, converted by PS5_Vulkan's ps5-native-tool into the
# console's ELF and signed as eboot.bin, which is written to <output>. The recipe is FRR-PS5's
# (ps5/title/link_game.sh there), from PS5_Vulkan's tools/radv-link.sh.
set -euo pipefail
: "${PS5_VULKAN:?set PS5_VULKAN to the PS5_Vulkan checkout}"
vk=$PS5_VULKAN
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
sdk_root=$vk/.deps/native/ps5-payload-sdk
archive=${RADV_ARCHIVE:-$vk/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a}
native=$vk/tooling/native
tool=$vk/build/host/ps5-native-tool
readelf=$(command -v llvm-readelf-18 || command -v llvm-readelf)

out=$1
shift
objects=()
while [[ $# -gt 0 && $1 != -- ]]; do
    objects+=("$1")
    shift
done
[[ ${1:-} == -- ]] && shift
inputs=()
raw=false
for a in "$@"; do
    if $raw; then
        inputs+=("$a")
        raw=false
        continue
    fi
    case $a in
        -Xlinker) raw=true ;;
        -Wl,--start-group|-Wl,--end-group) ;; # the whole list is one group below
        -Wl,*) IFS=, read -ra parts <<< "${a#-Wl,}"; inputs+=("${parts[@]}") ;;
        -l*|-pthread) ;; # the console's modules come in below
        *) inputs+=("$a") ;;
    esac
done

work=$(dirname -- "$out")/ps5-link
mkdir -p "$work/obj" "$work/stubs"
cc() { PS5_PAYLOAD_SDK="$sdk_root" sh "$vk/tooling/prospero-clang18" "$@"; }

cc -std=c++20 -O2 -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections -c "$native/app_crt.cpp" \
    -o "$work/obj/app_crt.o"
cc -std=c++20 -O2 -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections -c "$native/app_cpp_runtime.cpp" \
    -o "$work/obj/app_cpp_runtime.o"
stubs=() stub_args=()
for library in libSceAgc libSceAgcDriver; do
    source=vendor/ps5/sdk/stubs/agc_canary_link_stub.c
    [[ $library == libSceAgcDriver ]] && source=vendor/ps5/sdk/stubs/agc_driver_canary_link_stub.c
    cc -std=c11 -O2 -fPIC -c "$vk/$source" -o "$work/obj/${library}_stub.o"
    "$sdk_root/bin/prospero-lld" --shared -soname "$library.prx" -o "$work/stubs/$library.so" \
        "$work/obj/${library}_stub.o"
    stubs+=("$work/stubs/$library.so")
    stub_args+=(--stub "$work/stubs/$library.so")
done

source "$vk/tools/radv-link.sh"
radv_link_recipe "$vk" "$sdk_root" "$archive" || exit 2
link() {
    "$sdk_root/bin/prospero-lld" "${radv_linker_script[@]}" --eh-frame-hdr "${radv_link_flags[@]}" \
        --version-script "$native/app-symbols.map" --exclude-libs=ALL --gc-sections \
        -e _start -o "$work/llvm-pie.elf" "$@" \
        "$work/obj/app_crt.o" "$work/obj/app_cpp_runtime.o" "${objects[@]}" \
        --start-group "${inputs[@]}" --end-group "${stubs[@]}" \
        "$sdk_root/target/lib/libc++experimental.a" \
        "${radv_link_inputs[@]}" --as-needed "$sdk_root"/target/lib/*.so
}
link
mapfile -t weak_zero < <(python3 "$here/weak_zero.py" "$readelf" "$work/llvm-pie.elf" "${stubs[@]}" \
    "$sdk_root"/target/lib/*.so)
printf "%s\n" "${weak_zero[@]}" > "$work/weak_zero.txt"
link "${weak_zero[@]}"
"$tool" link --in "$work/llvm-pie.elf" --out "$work/eboot.elf" --stub-dir "$sdk_root/target/lib" "${stub_args[@]}" \
    --module-sdk 0x02000009 --companion-sdk 0x08050001 --file-name eboot.elf
"$tool" self --sign --in "$work/eboot.elf" --out "$out" --magic 0x1D3D154F
"$tool" self --inspect --file "$out" > /dev/null
printf 'eboot: %s (%s bytes)\n' "$out" "$(stat -c %s "$out")"
