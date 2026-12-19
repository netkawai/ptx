#!/bin/sh
# Investigates the cursor-blink and alt-screen-exit symptoms against libvterm.
#
# Usage: scripts/diagnostics/cursor-alt/run.sh
set -eu
cd "$(dirname "$0")/../../.."

cmake -S . -B build >/dev/null
cmake --build build --target vterm >/dev/null

OUT="build/cursor_probe"
cc -std=c11 -Wall -Wextra \
   -I libvterm/include \
   scripts/diagnostics/cursor-alt/cursor_probe.c \
   -L build/libvterm -lvterm \
   -Wl,-rpath,"$(pwd)/build/libvterm" \
   -o "$OUT"

"$OUT"

OUT="build/opencode_probe"
cc -std=c11 -Wall -Wextra \
   -I libvterm/include \
   scripts/diagnostics/cursor-alt/opencode_probe.c \
   -L build/libvterm -lvterm \
   -Wl,-rpath,"$(pwd)/build/libvterm" \
   -o "$OUT"

STREAM=build/opencode-raw.bin
if [ ! -f "$STREAM" ]; then
    if command -v opencode >/dev/null 2>&1; then
        python3 scripts/diagnostics/cursor-alt/capture.py opencode "$STREAM"
    else
        echo "opencode not found; skipping the opencode replay probe"
    fi
fi
if [ -f "$STREAM" ]; then
    "$OUT" "$STREAM"

    OUT="build/render_probe"
    SRCS="src/render.c src/buffer.c src/cell.c src/terminal.c src/scp.c src/selection.c \
          src/menu.c src/strutil.c src/boxdraw.c src/adjustment.c \
          src/orientable.c src/range.c src/scrollbar.c src/ptx_draw.c src/shim.c"
    cc -std=c11 -Wall -Wextra -I src -I libvterm/include \
       scripts/diagnostics/cursor-alt/render_probe.c $SRCS \
       -L build/libvterm -lvterm -Wl,-rpath,"$(pwd)/build/libvterm" \
       $(pkg-config --cflags --libs sdl3 sdl3-ttf) -lpthread -lm \
       -o "$OUT"
    "$OUT" "$STREAM"

    OUT="build/dectcem_probe"
    cc -std=c11 -Wall -Wextra -I libvterm/include \
       scripts/diagnostics/cursor-alt/dectcem_probe.c \
       -L build/libvterm -lvterm -Wl,-rpath,"$(pwd)/build/libvterm" \
       -o "$OUT"
    "$OUT" "$STREAM"

    OUT="build/renderpath_probe"
    SRCS="src/render.c src/buffer.c src/cell.c src/terminal.c src/scp.c src/selection.c \
          src/menu.c src/strutil.c src/boxdraw.c src/adjustment.c \
          src/orientable.c src/range.c src/scrollbar.c src/ptx_draw.c src/shim.c"
    cc -std=c11 -Wall -Wextra -I src -I libvterm/include \
       scripts/diagnostics/cursor-alt/renderpath_probe.c $SRCS \
       -L build/libvterm -lvterm -Wl,-rpath,"$(pwd)/build/libvterm" \
       $(pkg-config --cflags --libs sdl3 sdl3-ttf) -lpthread -lm \
       -o "$OUT"
    "$OUT"

    OUT="build/realistic_probe"
    SRCS="src/render.c src/buffer.c src/cell.c src/terminal.c src/scp.c src/selection.c \
          src/menu.c src/strutil.c src/boxdraw.c src/adjustment.c \
          src/orientable.c src/range.c src/scrollbar.c src/ptx_draw.c src/shim.c"
    cc -std=c11 -Wall -Wextra -I src -I libvterm/include \
       scripts/diagnostics/cursor-alt/realistic_probe.c $SRCS \
       -L build/libvterm -lvterm -Wl,-rpath,"$(pwd)/build/libvterm" \
       $(pkg-config --cflags --libs sdl3 sdl3-ttf) -lpthread -lm \
       -o "$OUT"
    "$OUT"
fi

OUT="build/bisect_probe"
cc -std=c11 -Wall -Wextra -I libvterm/include \
   scripts/diagnostics/cursor-alt/bisect_probe.c \
   -L build/libvterm -lvterm -Wl,-rpath,"$(pwd)/build/libvterm" \
   -o "$OUT"
"$OUT"

OUT="build/scp_probe"
cc -std=c11 -Wall -Wextra -I libvterm/include \
   scripts/diagnostics/cursor-alt/scp_probe.c \
   -L build/libvterm -lvterm -Wl,-rpath,"$(pwd)/build/libvterm" \
   -o "$OUT"
"$OUT"

# Live-loop reproductions: the real reader thread + main loop, sampling the
# cursor cell over time. These show what a user actually sees.
LIVE_SRCS="src/render.c src/buffer.c src/cell.c src/terminal.c src/scp.c src/serial.c \
           src/selection.c src/menu.c src/strutil.c src/boxdraw.c \
           src/adjustment.c src/orientable.c src/range.c src/scrollbar.c \
           src/ptx_draw.c src/shim.c"
cc -std=c11 -Wall -Wextra -I src -I libvterm/include \
   scripts/diagnostics/cursor-alt/shellloop_probe.c $LIVE_SRCS \
   -L build/libvterm -lvterm -Wl,-rpath,"$(pwd)/build/libvterm" \
   $(pkg-config --cflags --libs sdl3 sdl3-ttf) -lpthread -lm \
   -o build/shellloop_probe
build/shellloop_probe

if [ -f "$STREAM" ]; then
    cc -std=c11 -Wall -Wextra -I src -I libvterm/include \
       scripts/diagnostics/cursor-alt/liveloop_probe.c $LIVE_SRCS \
       -L build/libvterm -lvterm -Wl,-rpath,"$(pwd)/build/libvterm" \
       $(pkg-config --cflags --libs sdl3 sdl3-ttf) -lpthread -lm \
       -o build/liveloop_probe
    build/liveloop_probe
fi
