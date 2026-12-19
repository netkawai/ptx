# QEMU serial-port test VM

A throwaway virtual machine with two 16550A UARTs (COM1/COM2) wired to host
PTYs, so ptx (or any serial client) can be developed and tested against a
"real" serial port without hardware.

Everything the scripts create lives under `build/vm/` (git-ignored).

## Layout

| Host path | Guest path | Purpose |
| --- | --- | --- |
| `build/vm/com1.pty` | `/dev/ttyS0` (COM1) | VM console (only in `--detach` mode) |
| `build/vm/com2.pty` | `/dev/ttyS1` (COM2) | the port under test |

`com1.pty` / `com2.pty` are **symlinks that QEMU creates** to the
`/dev/pts/N` it allocated (`-chardev pty,path=...`). They disappear when QEMU
exits. In foreground mode the console is on the terminal's stdio instead, and
only `com2.pty` is created.

## Scripts

```sh
scripts/vm/setup.sh            # download ISOs (cached under build/vm/), create disk
scripts/vm/run.sh              # boot the VM interactively (console on this terminal)
scripts/vm/run.sh --detach     # boot headless, console -> build/vm/console.log
scripts/vm/run.sh --stop       # stop a --detach instance
scripts/vm/serial-smoke.py     # log in over com2.pty and echo a marker (assert)
scripts/vm/bridge.sh           # optional socat PTP bridge for com2
```

ISOs are pinned to Alpine **3.25.1** (`ALPINE_VERSION=...` to override) from
`latest-stable`. If `xorriso` is available, `setup.sh` extracts
`/boot/vmlinuz-virt` and `/boot/initramfs-virt` into `build/vm/boot/`, and
`run.sh` boots them with `-kernel`/`-initrd`; the guest is at a login prompt
in a few seconds.

## Verified behaviour of the ISO boot

With the virt kernel and `console=ttyS0`, the Alpine init ends up showing its
login prompt on **`/dev/ttyS1`** (COM2) as well — confirmed by capturing it
through `build/vm/com2.pty`. So the ISO boot alone is enough:

```sh
scripts/vm/run.sh --detach
sleep 15
python3 scripts/vm/serial-smoke.py       # -> OK: host -> guest over build/vm/com2.pty
```

The smoke test opens `build/vm/com2.pty` raw (like a real COM port), logs in
as `root` (no password) and asserts that a command typed on the host is seen
in the guest. `minicom -D build/vm/com2.pty -8` gives the same thing
interactively; quit with `Ctrl-A X`.

An installed disk (`build/vm/alpine.qcow2`, `run.sh --install` once) is only
needed if you want the guest to have the driver for the other UART, or to
persist guest state.

## Bridging / two-host-only ends

`scripts/vm/bridge.sh` cross-links `com2` with a second PTY
(`build/vm/ttyA.pty` / `build/vm/ttyB.pty`) via `socat` if you need to plug
in something other than a simple client.

## Important caveats

- QEMU's PTY backend **stops delivering data while the host slave side is
  closed**, and un-queues stale guest output on reconnect. Open the host side
  before the guest writes, and keep it open.
- In foreground mode, guest console output goes to the terminal. If QEMU is
  backgrounded with its stdio on `/dev/null`, the console bytes are dropped
  silently — that is why `--detach` uses a real PTY for COM1 and copies it to
  `console.log`.

## Why not `-serial mon:stdio`

`mon:stdio` muxes the monitor and one UART onto stdin/stdout. That is enough
for the console, but it cannot expose a second UART to a separate host
program, so the PTY approach is used here.

## Prerequisites

- `qemu-system-x86` (`extra/qemu-system-x86`)
- `socat` (`bridge.sh` only; `extra/socat`)
- `minicom` (`extra/minicom`; `tio` is AUR-only, avoid it), or use ptx itself
- `xorriso` (optional; enables `-kernel` boot), `python3` (for `--detach` and
  the smoke test)
- KVM (`/dev/kvm`)
