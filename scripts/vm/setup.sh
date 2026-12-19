#!/usr/bin/env bash
# Prepare the QEMU serial-port test VM.
#
#   scripts/vm/setup.sh            download ISOs (if missing) + create disk
#   scripts/vm/setup.sh --install  re-download the standard ISO and recreate the
#                                  disk for a one-off `setup-alpine`
#
# Everything is cached under build/vm/ (git-ignored). Re-running is harmless.
# Override the ISO version with ALPINE_VERSION=3.25.1 (see ALPINE_BASE).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
VM_DIR="${VM_DIR:-$ROOT/build/vm}"
ALPINE_VERSION="${ALPINE_VERSION:-3.25.1}"
ALPINE_BASE="${ALPINE_BASE:-https://dl-cdn.alpinelinux.org/alpine/latest-stable/releases/x86_64}"
VIRT_ISO_NAME="alpine-virt-${ALPINE_VERSION}-x86_64.iso"
STD_ISO_NAME="alpine-standard-${ALPINE_VERSION}-x86_64.iso"
DISK_SIZE="${DISK_SIZE:-2G}"

INSTALL=0
for arg in "$@"; do
    case "$arg" in
        --install) INSTALL=1 ;;
        -h|--help) sed -n '2,9p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "unknown argument: $arg" >&2; exit 2 ;;
    esac
done

command -v qemu-system-x86_64 >/dev/null 2>&1 || {
    echo "qemu-system-x86_64 not found; install qemu-system-x86" >&2
    exit 1
}
command -v curl >/dev/null 2>&1 || { echo "curl is required" >&2; exit 1; }

mkdir -p "$VM_DIR"

fetch() {
    local name="$1" dest="$VM_DIR/$1"
    if [[ -s "$dest" && "$INSTALL" -eq 0 ]]; then
        echo "  $name: present ($(du -h "$dest" | cut -f1))"
        return
    fi
    echo "  $name: downloading from $ALPINE_BASE/$name"
    curl -fL --progress-bar --retry 3 -o "$dest.part" "$ALPINE_BASE/$name"
    mv "$dest.part" "$dest"
}

echo "VM directory: $VM_DIR"
fetch "$VIRT_ISO_NAME"

if [[ "$INSTALL" -eq 1 ]] || [[ ! -f "$VM_DIR/alpine.qcow2" ]]; then
    fetch "$STD_ISO_NAME"
    rm -f "$VM_DIR/alpine.qcow2"
    qemu-img create -q -f qcow2 "$VM_DIR/alpine.qcow2" "$DISK_SIZE"
    echo "  alpine.qcow2: created ($DISK_SIZE)"
else
    echo "  alpine.qcow2: $( [[ -f "$VM_DIR/alpine.qcow2" ]] && echo present || echo 'absent (install mode only)')"
fi

# Optional: extract the virt kernel/initramfs from the ISO's El Torito boot
# image so run.sh can use `-kernel`. Needs xorriso; skip it if unavailable.
BOOT="$VM_DIR/boot"
if ! [[ -f "$BOOT/kernel-vmlinuz-virt" ]] && command -v xorriso >/dev/null 2>&1; then
    tmp="$VM_DIR/.iso-boot"
    rm -rf "$tmp"
    mkdir -p "$tmp"
    if xorriso -osirrox on -indev "$VM_DIR/$VIRT_ISO_NAME" \
        -extract /boot/vmlinuz-virt "$tmp/kernel-vmlinuz-virt" \
        -extract /boot/initramfs-virt "$tmp/kernel-initramfs-virt" >/dev/null 2>&1; then
        mkdir -p "$BOOT"
        mv "$tmp"/* "$BOOT"/
        echo "  boot/: extracted kernel + initramfs from the ISO"
    else
        echo "  boot/: extraction failed (run.sh will boot the ISO's loader instead)"
    fi
    rm -rf "$tmp"
fi

ls -l "$VM_DIR"/*.iso | awk '{print "  "$NF"\t"$5" bytes"}' 2>/dev/null || true
echo
echo "Ready. Next:"
if [[ "$INSTALL" -eq 1 ]]; then
    echo "  scripts/vm/run.sh --install   # boot the installer, then run setup-alpine"
else
    echo "  scripts/vm/run.sh             # boot the virt ISO with COM1/COM2 wired up"
fi
