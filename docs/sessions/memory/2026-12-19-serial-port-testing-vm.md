---
title: "Serial/COM testing: QEMU guest UART bridged to a host PTY"
date: 2026-12-19T00:00:00
category: testing
related: [tech-other]
sources: [N]
original_query: "add COM/UART support to ptx; set up a QEMU VM with a virtual COM/uart connected to a host virtual com port; what is the simplest/quickest way"
---

# Serial/COM testing: QEMU guest UART bridged to a host PTY

## Decision

Serial-port support in ptx will be developed and tested against a **QEMU
guest 16550A UART exposed to the host as a PTY**, not against hardware.
For this session the scope was **setup + documentation only** — no ptx code
changes yet.

- Guest: x86 `q35` machine with `-device isa-serial` -> `/dev/ttyS0` (COM1,
  console) and `/dev/ttyS1` (COM2, the port under test).
- Host: `-chardev pty,id=com2,path=<build/vm/com2.pty>` gives a stable
  symlink to the allocated `/dev/pts/N` (QEMU >= 9.1 `pty,path=` option).
  A host program opens that path with plain `open()` + termios — identical to
  a real COM port, so ptx needs no special backend.
- Guest OS: Alpine ISO boot (virt kernel for the console, installed disk for
  `/dev/ttyS1` because the ISO's virt kernel lacks the 8250 driver).
- Installed packages (all official repos, no AUR): `qemu-system-x86` 11.1.4,
  `socat`, `minicom` 2.11.1 (test client), `xorriso` (kernel extraction).
  `tio` was considered but is AUR-only, so it was dropped.

## Rationale

- No hardware; KVM is available on this host (`/dev/kvm`), so the VM is fast.
- PTY is a real tty, so it exercises termios paths (`tcsetattr`, `tcflush`,
  `VMIN`/`VTIME`) that a TCP or file chardev would not.
- The research (QEMU `docs/system/invocation.rst`, `chardev/char-pty.c`,
  Stack Overflow / Proxmox threads) confirmed PTY is the canonical,
  shortest path; `socat` is only needed to create additional host ends
  (`scripts/vm/bridge.sh`), not for a single client.
- `-serial mon:stdio` is simpler but can only expose one UART to stdio, so it
  is not usable for a separately-openable COM2.

## Verified on this host (2026-12-19)

Installed from official repos only (no AUR): `qemu-system-x86` 11.1.4,
`socat`, `minicom` 2.11.1, `xorriso`. KVM available and writable.

`scripts/vm/setup.sh` downloaded Alpine 3.25.1 virt + standard ISOs and
created `build/vm/alpine.qcow2`; `xorriso` extracted the virt kernel into
`build/vm/boot/`.

`scripts/vm/run.sh --detach` boots `-kernel`/`-initrd` and reaches a login
prompt within ~15 s. `python3 scripts/vm/serial-smoke.py` logs in over
`build/vm/com2.pty` and asserts a host-typed command appears in the guest:
**passes**. `scripts/vm/run.sh --stop` tears QEMU and the PTY links down.

Notable finding: with `console=ttyS0`, the Alpine virt init also shows its
login prompt on **`/dev/ttyS1` (COM2)**, so the ISO boot alone is enough to
drive COM2; the installed disk is not required for a basic test.

## Caveats recorded

- QEMU's PTY backend pauses while the host slave side is closed and flushes
  stale guest output on reconnect. The host client must be open before the
  guest writes, and the guest sees the same semantics as an unplugged cable.
- In foreground mode the COM1 console is QEMU's stdio; if QEMU is backgrounded
  with stdio on `/dev/null`, guest console bytes are dropped silently. That is
  why `--detach` puts COM1 on its own PTY and copies it to `console.log`.
- `latest-stable` filenames are versioned (`alpine-*-3.25.1-x86_64.iso`), so
  the scripts pin `ALPINE_VERSION` instead of a `-latest-` name.

## Files

- `scripts/vm/README.md` — setup, usage, verified behaviour, caveats.
- `scripts/vm/setup.sh` — fetch pinned Alpine 3.25.1 ISOs, create the qcow2,
  extract the virt kernel/initramfs when `xorriso` is present.
- `scripts/vm/run.sh` — boot (`--iso`, `--install`, `--disk`, `--detach`,
  `--stop`) with both UARTs.
- `scripts/vm/serial-smoke.py` — host->guest login + echo assertion on COM2.
- `scripts/vm/bridge.sh` — optional `socat` PTP bridge for COM2.
- Artifacts live under `build/vm/` (already git-ignored).

## Next step (not done)

Implement `--serial PATH` (or an attach/detach option) in ptx behind the UI
abstraction layer, so `src/shim.c` remains the only backend file, and test it
against `build/vm/com2.pty`.
