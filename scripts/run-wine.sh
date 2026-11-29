#!/bin/bash
# Launch CCCaster against the original MBAA.exe using isolated writable settings.
set -euo pipefail
caster_root=$(cd "$(dirname "$0")/.." && pwd)
game_root=${MBAACC_DIRECTORY:-"$caster_root/../MBAACC"}
game_root=$(cd "$game_root" && pwd)
exe=$caster_root/cccaster.v3.1.exe
if [[ ! -f "$exe" || ! -f "$caster_root/cccaster/hook.dll" ]]; then
    printf 'Build first: bash %s/scripts/build-j-key.sh\n' "$caster_root" >&2
    exit 1
fi
mkdir -p "$caster_root/wine-runs"
run_dir=$(mktemp -d "$caster_root/wine-runs/run-XXXXXX")
# Fixed-address hack targets the original game, not the reconstructed EXE.
for file in "$game_root"/*.p "$game_root"/*.dat "$game_root"/*.dll "$game_root"/MBAA.exe; do
    [[ ! -f "$file" ]] || ln -s "$file" "$run_dir/$(basename "$file")"
done
for directory in System Movie Information GRP; do
    if [[ -d "$game_root/$directory" ]]; then
        if [[ "$directory" == System ]]; then
            cp -R "$game_root/$directory" "$run_dir/$directory"
        else
            ln -s "$game_root/$directory" "$run_dir/$directory"
        fi
    fi
done
# CCCaster writes config and logs into this folder; keep those per launch.
mkdir -p "$run_dir/cccaster"
for file in "$caster_root"/cccaster/*; do
    [[ ! -f "$file" && ! -d "$file" ]] || cp -R "$file" "$run_dir/cccaster/"
done
for file in relay_list.txt lobby_list.txt; do
    [[ ! -f "$caster_root/$file" ]] || cp "$caster_root/$file" "$run_dir/$file"
done
if [[ ! -e "$run_dir/GRP" && -d "$caster_root/res/GRP" ]]; then
    ln -s "$caster_root/res/GRP" "$run_dir/GRP"
fi
ln -s "$exe" "$run_dir/$(basename "$exe")"
mkdir -p "$run_dir/ReplayVS" "$run_dir/RepDummy"
printf 'CCCaster working directory: %s\n' "$run_dir"
cd "$run_dir"
# Reuse the available Wine runtime/prefix. Both paths may be overridden.
export VC8_WINE=${CCCASTER_WINE:-"$game_root/vc8-toolchain/runtime/Wine Stable.app/Contents/Resources/wine/bin/wine"}
exec bash "$game_root/vc8-toolchain/run-exe.sh" "$exe" "$@"
