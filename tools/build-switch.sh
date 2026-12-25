#!/usr/bin/env bash
set -euo pipefail

repo=$(cd -- "$(dirname -- "$0")/.." && pwd)
build="$repo/build"
variant=sd
case ${1:-} in
    --sd|--full|--vanilla|--no-voices|--custom) variant=${1#--}; shift ;;
    --help|-h)
        echo "Usage: bash tools/build-switch.sh [--sd | --full | --vanilla | --no-voices | --custom] [output.nro]"
        echo "Default: optional SD packs. See Custom Stuff/CUSTOMSTUFFREADME.md."
        exit 0 ;;
    -*) echo "Unknown option: $1" >&2; exit 2 ;;
esac
if (( $# > 1 )); then echo "Too many arguments. Try --help." >&2; exit 2; fi
mkdir -p "$build"
if [[ ! -s "$build/switch-build-dir" ]]; then
    mktemp -d "${TMPDIR:-/tmp}/MKDS_RE_NX.XXXXXXXX" > "$build/switch-build-dir"
fi
read -r scratch < "$build/switch-build-dir"
mkdir -p "$scratch"
tar -C "$repo" -cf - port tools decomp/src decomp/include decomp/libs decomp/config | tar -xf - -C "$scratch"
python3 "$repo/tools/build_content.py" "$variant" "$scratch"
export MKDS_SD_PACKS=0
if [[ $variant == sd ]]; then export MKDS_SD_PACKS=1; fi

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
suffix=""
if [[ $variant != sd ]]; then suffix="-$variant"; fi
output=${1:-$build/MKDS_RE_NX-$version$suffix.nro}
cp "$scratch/out/MKDS_RE_NX.nro" "$output"
ls -l "$output"
