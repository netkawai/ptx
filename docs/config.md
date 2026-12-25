# ptx configuration

ptx reads one optional configuration file on startup, written in **git's
config format** (see `git-config(1)`, section *CONFIGURATION FILE*). Because
the parser is generic, the same words behave the same way git's do.

## Where the file lives

First match wins; every source is optional:

| Order | Source |
| --- | --- |
| 1 | `--config PATH` on the command line |
| 2 | `$PTX_CONFIG` (a leading `~/` is expanded) |
| 3 | `$XDG_CONFIG_HOME/ptx/config`, or `~/.config/ptx/config` |
| 4 | `/etc/ptx/config` (always read first, so user settings override it) |

`ptx` logs `Using config: PATH` when it reads a file. A missing file is not an
error; a syntax error is reported with the line number and the app continues
with the remaining values unset.

## Format

```ini
# comments start with '#' or ';'
[ptx]
    scrollback = 20000
    cols = 132
    rows = 40
    paste-newline = crlf

[serial]
    path = /dev/ttyUSB0
    baud = 115200
    data-bits = 8
    parity = none
    stop-bits = 1
    hardware-flow = none
```

Rules mirrored from git:

- Sections are `[name]` or `[name "subsection"]`; `[serial.ttyUSB0]` is
  shorthand for the latter.
- Keys are case-insensitive and treat `-` and `_` as equal, so
  `paste-newline` and `PASTE_Newline` are the same key.
- Values may be quoted; `\n`, `\t`, `\b`, `\"` and `\\` are the supported
  escapes inside quotes.
- A bare key (`hardware-flow`) means boolean true.
- Later entries win over earlier ones inside the same file.
- Unknown keys and sections are ignored, so the file can be shared with other
  tools.

## Recognised keys

### `[ptx]`

| Key | Default | Meaning |
| --- | --- | --- |
| `scrollback` | 5000 | history lines kept (0–1,000,000) |
| `cols` | 80 | initial columns; window is sized to fit them unless the screen is smaller |
| `rows` | 24 | initial rows; window is sized to fit them unless the screen is smaller |
| `paste-newline` | `crlf` | how pasted `\n` is sent: `crlf`/`cr` → `\r`, `lf` → drop `\r`, `as-is`/`raw` → unchanged |

### `[serial]`

Used by `--serial` and `--serial-info`. Zero/absent values fall back to
raw **8N1, 115200 baud, no flow control**.

| Key | Values |
| --- | --- |
| `path` | default device for `--serial` when the flag is not given |
| `baud` | 9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600, 1000000, 2000000 |
| `data-bits` | 5–8 |
| `parity` | `none`, `even`, `odd` |
| `stop-bits` | 1, 2 |
| `hardware-flow` | `hardware`/`rtscts` (CRTSCTS), or `none`/`software`/`false` |

## Command line

```
ptx [--serial DEV] [--config PATH] [--serial-info DEV]
```

- `--serial DEV` — open a UART/USB adapter/PTY instead of running `$SHELL`.
  Overrides `[serial] path`.
- `--config PATH` — use PATH instead of discovery.
- `--serial-info DEV` — open DEV, apply the `[serial]` settings, print what
  the driver actually honoured, and exit. This is how to verify a **real
  UART**, because a Linux PTY silently pins the byte size to 8 and drops
  parity:

  ```sh
  ptx --serial-info /dev/ttyUSB0
  # /dev/ttyUSB0
  #   baud       : 2000000
  #   data bits  : 7
  #   parity     : even
  #   stop bits  : 2
  #   flow       : RTS/CTS
  ```

  On macOS, rates above 230400 use `IOSSIOSPEED` when the driver rejects or
  clamps the numeric termios speed; PTYs accept the speed directly.

## Testing against virtual hardware

`scripts/vm/` provides a QEMU guest whose COM2 is exposed as
`build/vm/com2.pty`; see `scripts/vm/README.md`.

```sh
scripts/vm/run.sh --detach
sleep 15
ptx --serial build/vm/com2.pty
```

For framing/baud verification the unit tests in `tests/test_serial.c` drive the
115200 and 2 Mbps, flow-control and 7E1/8N1 matrix through termios, and
`tests/test_config.c` pins the grammar above.
