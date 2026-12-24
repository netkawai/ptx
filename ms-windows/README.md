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
| Build system | **CMake from the CLI** using the **Visual Studio generator** (`Visual Studio 17 2022` or `Visual Studio 18 2026`, `-A x64`) with **Visual Studio Build Tools** (MSVC + MSBuild). CMake generates `.sln`/`.vcxproj` files in `ms-windows/build/` for optional opening in full Visual Studio; no hand-maintained project files. |
| IDE | Full Visual Studio is **not required**. Visual Studio Build Tools + CMake CLI is the primary workflow; the full suite can open the generated `ms-windows/build/ptx.sln` later. |
| Dependencies | SDL3 and SDL3_ttf fetched and built **inside this repo** via vcpkg manifest mode (`ms-windows/vcpkg.json`), integrated through `CMAKE_TOOLCHAIN_FILE`; vcpkg is bootstrapped into `ms-windows/.deps/` at a pinned commit/baseline. No system SDL3 install. |
| Dependency linkage | vcpkg triplet `x64-windows-static-md`: static SDL3 / SDL3_ttf / freetype, dynamic CRT (`/MD`, `/MDd`). |
| libvterm | Stays vendored and unchanged; CMake builds it as a separate shared library (`vterm.dll` + `vterm.lib`); `WINDOWS_EXPORT_ALL_SYMBOLS` supplies the Windows exports without editing vendored code. |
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
- Reproducible in-repo dependency bootstrap and a CMake CLI build through Visual
  Studio Build Tools; the generated `.sln`/`.vcxproj` can be opened in full
  Visual Studio if installed.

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
| [build-system.md](build-system.md) | CMake CLI + Visual Studio generator, Build Tools requirements, `CMakeLists.txt` changes, in-repo vcpkg manifest/toolchain bootstrap, presets, generated `.sln`/`.vcxproj`, and CI. |
| [porting-plan.md](porting-plan.md) | File-by-file portability audit, phased implementation plan, test matrix, manual acceptance checklist, and open review points. |

## Planned directory layout

Only the Markdown files above exist today. The rest is the proposed shape of
the Windows port; build files, scripts, and Windows-only sources are added in
later phases.

```
CMakeLists.txt              # root: single build definition, extended with if(WIN32)
CMakePresets.json           # planned windows-x64 configure/build/test presets

ms-windows/
  README.md                 # this index
  architecture.md
  conpty.md
  build-system.md
  porting-plan.md

  vcpkg.json                # SDL3 + SDL3_ttf manifest, pinned baseline

  src/                      # Windows-only code (may include <windows.h>)
    entry.c                 # wWinMain, console attach, UTF-8 argv -> ptx_main
    pty_conpty.c            # PtxPty implementation over ConPTY
    win32_compat.c/.h       # UTF-8 <-> UTF-16, env, paths, error text

  scripts/
    bootstrap-deps.ps1      # clone pinned vcpkg and bootstrap vcpkg.exe
    build.ps1               # CMake configure + build via Visual Studio generator
    test.ps1                # run ctest for the Windows test subset

  .deps/                    # generated, gitignored (vcpkg checkout)
  vcpkg_installed/          # generated, gitignored
  build/                    # generated CMake tree, gitignored:
                            #   ptx.sln, *.vcxproj, bin/<Config>/ptx.exe,
                            #   bin/<Config>/vterm.dll, ...
```

Shared application code stays in `../src/`; the root `CMakeLists.txt` compiles
it together with `ms-windows/src/` on Windows. `../libvterm/` is never modified.
Generated `.sln`/`.vcxproj` files live under `ms-windows/build/` and are not
committed.

## Review points

These are the decisions most worth confirming before implementation starts:

1. **Build Tools baseline.** The default preset targets Visual Studio 2022
   Build Tools (`Visual Studio 17 2022`, toolset `v143`); Visual Studio 2026
   Build Tools (`Visual Studio 18 2026`, toolset `v145`) is supported via a
   matching preset and requires CMake 4.2+. Confirm which release is primary.
2. **Shell override.** Default is Windows PowerShell with no fallback. An
   optional `PTX_SHELL` override is proposed for tests and `pwsh.exe` users.
3. **Shell exit.** For parity with POSIX, closing the shell leaves the ptx
   window open showing the final screen; auto-closing the window is a separate
   product decision.
4. **Serial.** Deferred for Windows v1 rather than ported to Win32 `DCB` in the
   first pass.
