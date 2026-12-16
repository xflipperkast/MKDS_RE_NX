#!/usr/bin/env bash
set -euo pipefail

repo=$(cd -- "$(dirname -- "$0")/.." && pwd)
build="$repo/build"
mkdir -p "$build"
if [[ ! -s "$build/switch-build-dir" ]]; then
    mktemp -d "${TMPDIR:-/tmp}/MKDS_RE_NX.XXXXXXXX" > "$build/switch-build-dir"
fi
read -r scratch < "$build/switch-build-dir"
mkdir -p "$scratch"
tar -C "$repo" -cf - port tools decomp/src decomp/include decomp/libs decomp/config | tar -xf - -C "$scratch"

export DEVKITPRO=${DEVKITPRO:-/opt/devkitpro}
icon=${MKDS_SWITCH_ICON:-$build/hbmenu-icon/mkds.jpg}
if [[ ! -f "$icon" && -z ${MKDS_SWITCH_ICON:-} ]]; then icon=; fi
cmake -S "$scratch/port" -B "$scratch/out" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Switch.cmake" \
    -DCMAKE_BUILD_TYPE=Release -DMKDS_PROFILE="${MKDS_PROFILE:-OFF}" -DMKDS_SWITCH_ICON="$icon"
cmake --build "$scratch/out" -j 8 > "$build/switch-build.log" 2>&1 || {
    tail -n 55 "$build/switch-build.log"
    exit 1
}
version=$(tr -d '\r\n' < "$repo/port/platform/switch/version.txt")
output=${1:-$build/MKDS_RE_NX-$version.nro}
cp "$scratch/out/MKDS_RE_NX.nro" "$output"
ls -l "$output"
