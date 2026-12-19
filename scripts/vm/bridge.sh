#!/usr/bin/env bash
# Bridge the guest's COM2 PTY to two host-looking ends:
#
#   build/vm/ttyA.pty  --socat PTP--  build/vm/com2.pty (guest /dev/ttyS1)
#   build/vm/ttyB.pty
#
# ttyA and ttyB are the two ends of one virtual "cable" that also feeds the
# guest. Open ttyA with ptx and write into ttyB from another client (or the
# other way round) to test a serial consumer through the guest UART.
#
# The bridge must stay alive; Ctrl-C tears it down and removes the links.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
VM_DIR="${VM_DIR:-$ROOT/build/vm}"
A="$VM_DIR/ttyA.pty"
B="$VM_DIR/ttyB.pty"

command -v socat >/dev/null 2>&1 || { echo "socat is required" >&2; exit 1; }
[[ -L "$VM_DIR/com2.pty" ]] || {
    echo "no $VM_DIR/com2.pty: start the VM with scripts/vm/run.sh first" >&2
    exit 1
}

rm -f "$A" "$B"
cleanup() { rm -f "$A" "$B"; }
trap cleanup EXIT

# PTP (pseudo-terminal pair) writes symlinks next to each other so both ends
# can be addressed by name; symlink them where the scripts document.
socat -d -d "pty,raw,echo=0,link=$A" "pty,raw,echo=0,link=$B"
