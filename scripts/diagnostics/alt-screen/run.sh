#!/bin/sh
# Regression check: a full-screen TUI that enters/leaves the alternate screen
# must leave the primary screen intact. Builds the vendored libvterm, compiles
# alt_probe.c against it, and fails if the primary screen is not restored.
#
# Usage: scripts/diagnostics/alt-screen/run.sh
set -eu
cd "$(dirname "$0")/../../.."

cmake -S . -B build >/dev/null
cmake --build build --target vterm >/dev/null

OUT="build/alt_probe"
cc -std=c11 -Wall -Wextra \
   -I libvterm/include \
   scripts/diagnostics/alt-screen/alt_probe.c \
   -L build/libvterm -lvterm \
   -Wl,-rpath,"$(pwd)/build/libvterm" \
   -o "$OUT"

"$OUT"
