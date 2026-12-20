# ptx on Windows 11 (x64)

Status: **initial design — documentation only.** No Windows build files or
Windows-specific code exist yet. This folder is the starting point for the
port.

## Goal

Add a native Windows target for ptx while keeping the existing Linux and macOS
builds and architecture intact. The target is deliberately narrow:

| Area | Decision |
| --- | --- |
| OS / architecture | **Windows 11 x64 only.** No Windows 10, x86, or ARM64; no UWP/MSIX. |
| PTY | Windows Pseudoconsole (**ConPTY**): `CreatePseudoConsole`, `ResizePseudoConsole`, `ClosePseudoConsole`. |
| Default shell | **Windows PowerShell** (`%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe`), started with `-NoLogo`. Never default to `cmd.exe` / `%ComSpec%`. |
| Build system | **MSBuild / Visual Studio** (`.sln` + `.vcxproj`, MSVC, C11). No CMake for ptx on Windows. |
| Dependencies | SDL3 and SDL3_ttf fetched and built **inside this repo** via a vcpkg manifest bootstrapped into `ms-windows/.deps/`, pinned to a vcpkg baseline. No system SDL3 install. |
| Dependency linkage | vcpkg triplet `x64-windows-static-md`: static SDL3 / SDL3_ttf / freetype, dynamic CRT (`/MD`, `/MDd`). |
| libvterm | Stays vendored and unchanged; built as a separate `vterm.dll` by its own MSBuild project. |
| Session layer | A small platform-neutral `PtxPty` abstraction; POSIX uses `forkpty`, Windows uses ConPTY. |
| Process entry | `/SUBSYSTEM:WINDOWS` with our own `wWinMain` that attaches to a parent console for CLI output. |
| Config location | `--config` > `%PTX_CONFIG%` > `%APPDATA%\ptx\config`; `%ProgramData%\ptx\config` is read first as the system-wide base. |
| Font | Cascadia Mono if present, otherwise Consolas, then Courier New. |
| Serial | **Deferred.** `serial.c` is POSIX `termios`; `--serial` / `--serial-info` are not part of the first Windows milestone. |

## Scope

In scope for the first Windows milestone:

- Native x64 `ptx.exe` built from the same shared `src/` tree as Linux/macOS.
- SDL3 + SDL3_ttf rendering, input, clipboard, scrollback, selection, menu, and
  `?2026` synchronized output.
- A working Windows PowerShell session hosted in ConPTY, with resize, Unicode
  text, Ctrl+C, paste, and clean teardown.
- A headless test subset that runs on Windows, plus a ConPTY integration test.
- Reproducible in-repo dependency bootstrap and MSBuild command-line/IDE build.

Out of scope for the first milestone:

- Windows 11 ARM64 and x86; Windows 10.
- Serial/UART support (a later Win32 `DCB` backend can be added behind the same
  session boundary).
- Installers, MSIX packaging, auto-update, settings UI, tabs, or shell profiles.
- PowerShell 7 (`pwsh.exe`) as the default. It is not inbox on Windows 11; an
  explicit override hook is described in [conpty.md](conpty.md).

## Documents

| File | Covers |
| --- | --- |
| [architecture.md](architecture.md) | Platform boundary, `PtxPty`, threads, entry point, paths/config/fonts/clipboard/input, and how the Windows pieces fit the existing toolkit layer. |
| [conpty.md](conpty.md) | ConPTY session lifecycle, pipe and thread ownership, Windows PowerShell resolution and environment, resize, shutdown, and failure handling. |
| [build-system.md](build-system.md) | MSBuild solution layout, MSVC settings, in-repo vcpkg manifest/bootstrap, dependency linkage, build commands, and CI. |
| [porting-plan.md](porting-plan.md) | File-by-file portability audit, phased implementation plan, test matrix, manual acceptance checklist, and open review points. |

## Planned directory layout

Only the Markdown files above exist today. The rest is the proposed shape of
the Windows port; build files, scripts, and Windows-only sources are added in
later phases.

```
ms-windows/
  README.md                 # this index
  architecture.md
  conpty.md
  build-system.md
  porting-plan.md

  Directory.Build.props     # MSBuild settings + vcpkg.props import
  Directory.Build.targets   # vcpkg.targets import + post-build rules
  ptx.sln                   # Debug|x64 and Release|x64 only
  vcpkg.json                # SDL3 + SDL3_ttf manifest, pinned baseline

  ptx/ptx.vcxproj           # ptx.exe (GUI subsystem)
  vterm/vterm.vcxproj       # vterm.dll + vterm.lib
  vterm/vterm.def           # exports for the unchanged vendored libvterm
  tests/*.vcxproj           # console-subsystem test executables

  src/                      # Windows-only code (may include <windows.h>)
    entry.c                 # wWinMain, console attach, UTF-8 argv -> ptx_main
    pty_conpty.c            # PtxPty implementation over ConPTY
    win32_compat.c/.h       # UTF-8 <-> UTF-16, env, paths, error text

  scripts/
    bootstrap-deps.ps1      # clone pinned vcpkg, bootstrap, install manifest
    build.ps1               # locate MSBuild and build the solution
    test.ps1                # run the Windows test subset

  .deps/                    # generated, gitignored (vcpkg checkout)
  vcpkg_installed/          # generated, gitignored
  build/                    # generated, gitignored
```

Shared application code stays in `../src/`; the Windows project compiles it
together with `ms-windows/src/`. `../libvterm/` is never modified.

## Review points

These are the decisions most worth confirming before implementation starts:

1. **vcpkg and CMake.** ptx itself uses MSBuild only and has no Windows
   `CMakeLists.txt`. vcpkg's SDL3/SDL3_ttf ports use CMake internally to build
   those dependency ports. If "no CMake" must also cover dependency ports, the
   alternative is a hand-maintained prebuilt SDK or a custom dependency build;
   see [build-system.md](build-system.md).
2. **`vterm.dll` vs static `vterm.lib`.** The design keeps libvterm as a shared
   library (matching the repo's stated convention) with a checked-in export
   list. A static `vterm.lib` on Windows would remove the `.def` maintenance
   and the DLL copy step.
3. **Shell override.** Default is Windows PowerShell with no fallback. An
   optional `PTX_SHELL` override is proposed for tests and `pwsh.exe` users.
4. **Shell exit.** For parity with POSIX, closing the shell leaves the ptx
   window open showing the final screen; auto-closing the window is a separate
   product decision.
5. **Serial.** Deferred for Windows v1 rather than ported to Win32 `DCB` in the
   first pass.
