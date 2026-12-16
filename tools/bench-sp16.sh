#!/bin/sh
# Anvil's SP-16 callback bench. Run inside sp16-toolchain:gcc11-egl with the QEMU 7.x plug-in header in
# QEMU_PLUGIN_INCLUDE. For each clap and each SP-16 scene (44.1 kHz, 64 frames): the scene's audio hash and the guest
# instructions of every process call (average, max) under qemu-arm as a Cortex-A9.
#   QEMU_PLUGIN_INCLUDE=dir tools/bench-sp16.sh PLUGIN.clap [PLUGIN.clap ...]
#   SCENES="sp16-worst sp16-notes" tools/bench-sp16.sh ...   chooses the scenes
#   tools/bench-sp16.sh --cache ...    instead models two 32 KiB four-way L1 caches (LRU, guest code inside the
#                                      markers only) on the 81st process call, warmed from the first: distinct data
#                                      lines, L1D misses, L1I misses and instructions of that call
#   SP16_SYSROOT=dir tools/bench-sp16.sh ...                 runs against another C library (default /opt/sp16/sysroot)
set -eu
plugin_src=tools/qemu-callback-count.c
if [ "${1:-}" = --cache ]; then
    plugin_src=tools/qemu-callback-cache.c
    shift
fi
[ "$#" -gt 0 ] || { echo "usage: QEMU_PLUGIN_INCLUDE=dir tools/bench-sp16.sh [--cache] PLUGIN.clap [...]" >&2; exit 2; }
# Paths given from anywhere: made absolute before moving to the repository's root.
absolute() { case $1 in /*) printf '%s\n' "$1" ;; *) printf '%s/%s\n' "$PWD" "$1" ;; esac; }
include=$(absolute "${QEMU_PLUGIN_INCLUDE:-build}")
sysroot=$(absolute "${SP16_SYSROOT:-/opt/sp16/sysroot}")
for plugin do
    set -- "$@" "$(absolute "$plugin")"
    shift
done
cd "$(dirname "$0")/.."
mkdir -p build
work=$(mktemp -d build/sp16-bench.XXXXXX)
trap 'rm -rf "$work"' EXIT
cc -O2 -Wall -Wextra -Werror -fPIC -shared -I"$include" "$plugin_src" -o "$work/count.so"
arm-linux-gnueabi-g++ -std=c++17 -O2 -Wno-psabi -march=armv7-a -no-pie -DANVIL_PROFILE_CALLBACKS -DANVIL_SP16_SCENES \
    -Ithird_party/clap/include tests/fingerprint.cpp -static-libgcc -static-libstdc++ -ldl -o "$work/bench"
markers=$(arm-linux-gnueabi-nm "$work/bench" | awk '$3=="bench_begin" {b=$1} $3=="bench_end" {e=$1}
    END {if (!b || !e) exit 1; print "begin=" b ",end=" e}')
scenes=${SCENES:-sp16-worst sp16-typical sp16-opened sp16-notes sp16-knobs sp16-preset-snapperz sp16-preset-metal-hats sp16-preset-glass-bells sp16-preset-growl-morph sp16-preset-acid-steps}
for plugin do
    # Every clap is loaded from the same guest path.
    cp -- "$plugin" "$work/Anvil.clap"
    sum=$(sha256sum "$work/Anvil.clap")
    printf '%s  %s\n' "${sum%% *}" "$plugin"
    for scene in $scenes; do
        (cd "$work" && env -i PATH="$PATH" FINGERPRINT_ONLY="$scene" qemu-arm -cpu cortex-a9 -L "$sysroot" \
            -plugin "./count.so,$markers" ./bench ./Anvil.clap) > "$work/report" 2>&1 || { cat "$work/report" >&2; exit 1; }
        hash=$(awk -v s="$scene" '$1 == s && NF == 2 {print $2}' "$work/report")
        if [ "$plugin_src" = tools/qemu-callback-cache.c ]; then
            count=$(awk 'p {print "lines " $2 ", L1D misses " $3 ", L1I misses " $4 ", instructions " $5 " (process call 81)"} /^block distinct_data_lines/ {p=1}' "$work/report")
        else
            count=$(grep '^Guest instructions per process call' "$work/report" || true)
        fi
        [ -n "$hash" ] && [ -n "$count" ] || { echo "incomplete measurement for $scene" >&2; cat "$work/report" >&2; exit 1; }
        printf '%-26s %s  %s\n' "$scene" "$hash" "${count#Guest instructions per process call: }"
    done
done
