#!/bin/sh
# Smoke test: launch build/ptx for a few seconds under the current display,
# let its shell produce output, then confirm it exited without crashing.
#
# Usage: scripts/diagnostics/smoke-run.sh [seconds]
#
# Exits non-zero if ptx dies before the timeout (crash or immediate failure).
set -u
cd "$(dirname "$0")/../.."

SECONDS_TO_RUN="${1:-3}"
BIN=build/ptx
LOG="$(mktemp "${TMPDIR:-/tmp}/ptx-smoke.XXXXXX.log")"

[ -x "$BIN" ] || { echo "missing $BIN (run ./build-ptx.sh)" >&2; exit 2; }

"$BIN" >"$LOG" 2>&1 &
pid=$!

sleep "$SECONDS_TO_RUN"

if kill -0 "$pid" 2>/dev/null; then
    kill "$pid" 2>/dev/null
    wait "$pid" 2>/dev/null
    echo "ok: ptx ran for ${SECONDS_TO_RUN}s without crashing"
    rm -f "$LOG"
    exit 0
fi

wait "$pid"
status=$?
echo "FAIL: ptx exited early (status $status)" >&2
sed -n '1,40p' "$LOG" >&2
rm -f "$LOG"
exit 1
