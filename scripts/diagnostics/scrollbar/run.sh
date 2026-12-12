#!/bin/sh
# Visual + pixel diagnostics for the vertical scrollbar.
#
#   run.sh            render two frames (live screen, top of history) to BMP/PNG
#   run.sh --check    run the pixel probe and exit non-zero if the slider is
#                     missing or mis-anchored
#
# Frames land next to this script under build/scrollbar-diag/.
set -eu
cd "$(dirname "$0")/../../.."

CC="${CC:-cc}"
FLAGS="-std=c11 -Wall -Wextra -I src"
SRCS="src/scrollbar.c src/range.c src/adjustment.c src/orientable.c src/ptx_draw.c src/shim.c"
LIBS="$(pkg-config --cflags --libs sdl3 sdl3-ttf) -lm"

mkdir -p build/scrollbar-diag

if [ "${1:-}" = "--check" ]; then
    $CC $FLAGS scripts/diagnostics/scrollbar/scrollbar_probe.c $SRCS $LIBS \
        -o build/scrollbar-diag/scrollbar_probe
    exec build/scrollbar-diag/scrollbar_probe
fi

$CC $FLAGS scripts/diagnostics/scrollbar/capture.c $SRCS $LIBS \
    -o build/scrollbar-diag/capture
build/scrollbar-diag/capture build/scrollbar-diag/live.bmp
if command -v magick >/dev/null 2>&1; then
    magick build/scrollbar-diag/live.bmp build/scrollbar-diag/live.png
    echo "wrote build/scrollbar-diag/live.png"
fi
