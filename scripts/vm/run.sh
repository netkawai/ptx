#!/usr/bin/env bash
# Boot the QEMU serial-port test VM.
#
#   scripts/vm/run.sh            boot the virt ISO (console on COM1, no install)
#   scripts/vm/run.sh --install  boot the standard ISO with the disk (setup-alpine)
#   scripts/vm/run.sh --disk     boot the installed disk with COM1 + COM2
#   scripts/vm/run.sh --detach   same as --iso, but run headless in the
#                                background and log the COM1 console to
#                                build/vm/console.log
#   scripts/vm/run.sh --detach --no-console-log
#                                run headless but leave com1.pty to a caller
#                                (e.g. scripts/vm/uart-framing.py)
#   scripts/vm/run.sh --stop     stop a --detach instance
#
# `--install` / `--disk` combine with `--detach` and `--stop`.
#
# Serial ports:
#   build/vm/com1.pty -> guest /dev/ttyS0 (console; only in --detach mode)
#   build/vm/com2.pty -> guest /dev/ttyS1 (the port under test, no getty)
#
# The console lives exclusively on COM1. Alpine's init would otherwise spawn a
# getty on every serial port it can poke (detect_serial_consoles reads
# /proc/tty/driver/serial), which would put a login shell on ttyS1 - the very
# port under test. `noautodetect_serial` keeps ttyS1 free for the UART tests.
#
# CPU/qemu options come from env vars: QEMU_MEM (default 1G), QEMU_SMP (2),
# QEMU_CPU (host), QEMU_EXTRA (extra args).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
VM_DIR="${VM_DIR:-$ROOT/build/vm}"
ALPINE_VERSION="${ALPINE_VERSION:-3.25.1}"
VIRT_ISO="$VM_DIR/alpine-virt-${ALPINE_VERSION}-x86_64.iso"
STD_ISO="$VM_DIR/alpine-standard-${ALPINE_VERSION}-x86_64.iso"
DISK="$VM_DIR/alpine.qcow2"
BOOT="$VM_DIR/boot"

MODE=iso
DETACH=0
STOP=0
DRAIN_CONSOLE=1
for arg in "$@"; do
    case "$arg" in
        --iso) MODE=iso ;;
        --install) MODE=install ;;
        --disk) MODE=disk ;;
        --detach) DETACH=1 ;;
        --no-console-log) DRAIN_CONSOLE=0 ;;
        --stop) STOP=1 ;;
        -h|--help) sed -n '2,29p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "unknown argument: $arg" >&2; exit 2 ;;
    esac
done

stop_vm() {
    local pidfile="$VM_DIR/qemu.pid"
    if [[ -f "$pidfile" ]] && kill -0 "$(cat "$pidfile")" 2>/dev/null; then
        kill "$(cat "$pidfile")"
        echo "stopped qemu pid $(cat "$pidfile")"
    else
        echo "no running VM recorded in $pidfile"
    fi
    rm -f "$pidfile"
}

if [[ "$STOP" -eq 1 ]]; then
    stop_vm
    exit 0
fi

command -v qemu-system-x86_64 >/dev/null 2>&1 || {
    echo "qemu-system-x86_64 not found; install qemu-system-x86" >&2
    exit 1
}
[[ -d "$VM_DIR" ]] || { echo "run scripts/vm/setup.sh first ($VM_DIR missing)" >&2; exit 1; }

# Drop stale symlinks left by an earlier crash (QEMU removes them on exit).
rm -f "$VM_DIR/com1.pty" "$VM_DIR/com2.pty" "$VM_DIR/ttyA.pty" "$VM_DIR/ttyB.pty"

accel="tcg"
[[ -c /dev/kvm && -r /dev/kvm && -w /dev/kvm ]] && accel="kvm"

args=(
    -machine "q35,accel=$accel"
    -cpu "${QEMU_CPU:-host}"
    -m "${QEMU_MEM:-1G}"
    -smp "${QEMU_SMP:-2}"
    -nodefaults
    -display none
    -no-reboot
    -netdev "user,id=net0,hostfwd=tcp:127.0.0.1:2222-:22"
    -device virtio-net-pci,netdev=net0
    # COM1: the console, always on its own UART.
    -chardev "pty,id=com1,path=$VM_DIR/com1.pty"
    -device isa-serial,chardev=com1
    # COM2: the port under test, exposed as a host PTY symlink.
    -chardev "pty,id=com2,path=$VM_DIR/com2.pty"
    -device isa-serial,chardev=com2
)

# QEMU would add an implicit serial device; both UARTs above are explicit.
args+=(-serial none)

# The console always lives on ttyS0, so the tests never share a port with a
# login shell. Only the ISO/disk rootfs run Alpine's init (and its console
# auto-detection), hence the noautodetect_serial flag there.
kernel_append_extra="noautodetect_serial"

case "$MODE" in
    iso)
        [[ -f "$VIRT_ISO" ]] || { echo "missing $VIRT_ISO; run setup.sh" >&2; exit 1; }
        if [[ -f "$BOOT/kernel-vmlinuz-virt" ]]; then
            args+=(
                -kernel "$BOOT/kernel-vmlinuz-virt"
                -initrd "$BOOT/kernel-initramfs-virt"
                -append "console=ttyS0 $kernel_append_extra"
            )
        else
            echo "note: $BOOT/kernel-* missing; booting the ISO loader without" >&2
            echo "      noautodetect_serial (re-run setup.sh with xorriso)" >&2
        fi
        args+=(-drive "file=$VIRT_ISO,format=raw,if=virtio,readonly=on")
        ;;
    install)
        [[ -f "$STD_ISO" ]] || { echo "missing $STD_ISO; run setup.sh --install" >&2; exit 1; }
        [[ -f "$DISK" ]] || { echo "missing $DISK; run setup.sh --install" >&2; exit 1; }
        args+=(
            -drive "file=$DISK,format=qcow2,if=virtio"
            -drive "file=$STD_ISO,format=raw,if=virtio,media=cdrom"
            -boot d
        )
        ;;
    disk)
        [[ -f "$DISK" ]] || { echo "missing $DISK; run setup.sh --install" >&2; exit 1; }
        args+=(
            -drive "file=$DISK,format=qcow2,if=virtio"
            -append "root=/dev/vda3 modules=virtio_net console=ttyS0 $kernel_append_extra"
        )
        ;;
esac

if [[ "$DETACH" -eq 1 ]]; then
    # QEMU's stdio chardev needs a tty, so a plain background job would have no
    # working console. Run QEMU on a fresh PTY and copy the guest console out
    # of it into console.log.
    command -v python3 >/dev/null 2>&1 || { echo "python3 is required for --detach" >&2; exit 1; }
    log="$VM_DIR/console.log"
    pidfile="$VM_DIR/qemu.pid"
    rm -f "$log" "$pidfile"
    python3 - "$log" "$pidfile" "$VM_DIR/com1.pty" "$DRAIN_CONSOLE" qemu-system-x86_64 "${args[@]}" <<'PY' &
import errno, os, pty, select, subprocess, sys, threading, time

log_path, pid_path, console_link, drain, cmd = (
    sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4] == "1", sys.argv[5:])

def drain_console():
    """Copy the guest console (COM1 PTY) into console.log."""
    deadline = time.time() + 5
    while not os.path.exists(console_link):
        if time.time() > deadline:
            return
        time.sleep(0.05)
    fd = os.open(console_link, os.O_RDWR | os.O_NOCTTY)
    with open(log_path, "ab", buffering=0) as log:
        while True:
            try:
                r, _, _ = select.select([fd], [], [], 1.0)
            except InterruptedError:
                continue
            if not r:
                continue
            try:
                data = os.read(fd, 65536)
            except OSError:
                return
            if data:
                log.write(data)
            # A PTY can occasionally report readable with no data; keep going
            # rather than ending the console log early.

if drain:
    threading.Thread(target=drain_console, daemon=True).start()
master, slave = pty.openpty()
proc = subprocess.Popen(cmd, stdin=slave, stdout=slave, stderr=slave, start_new_session=True)
os.close(slave)
with open(pid_path, "w") as f:
    f.write(f"{proc.pid}\n")
with open(log_path, "ab", buffering=0) as log:
    while True:
        try:
            r, _, _ = select.select([master], [], [], 1.0)
        except InterruptedError:
            continue
        if r:
            try:
                data = os.read(master, 65536)
            except OSError as e:
                if e.errno == errno.EIO:  # all slave fds closed: guest exited
                    break
                raise
            if not data:
                break
            log.write(data)
proc.wait()
PY
    disowned=$!
    echo "vm started (qemu pid file: $pidfile)"
    echo "console:    tail -f $log"
    echo "serial:     $VM_DIR/com2.pty"
    echo "stop:       scripts/vm/run.sh --stop"
    exit 0
fi

echo "console (ttyS0): $VM_DIR/com1.pty" >&2
echo "port under test (ttyS1): $VM_DIR/com2.pty" >&2
exec qemu-system-x86_64 "${args[@]}" ${QEMU_EXTRA:-}
