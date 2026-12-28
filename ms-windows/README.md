# ptx on Windows 11 (x64)

Status: **implementation in progress** on branch `feature/windows-11-x64`.
The CMake Windows build, vcpkg manifest/bootstrap, `PtxPty` abstraction,
ConPTY + Windows PowerShell backend, Windows entry point, config/font/clipboard
portability, native DirectWrite text rendering, the Windows serial backend
(`--serial` / `--serial-info`), and Windows test subset are implemented. A
Release build with the portable MSVC 14.44 + Windows SDK 10.0.26100 toolchain
succeeds and all 11 Windows tests pass, including `test_conpty`,
`test_serial_win32` and `test_text`. Verification of the Visual Studio
generator preset with a normally installed Build Tools instance is still
pending (the official installer requires administrator elevation).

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
| Dependencies | SDL3 fetched and built **inside this repo** via vcpkg manifest mode (`ms-windows/vcpkg.json`), integrated through `CMAKE_TOOLCHAIN_FILE`; vcpkg is bootstrapped into `ms-windows/.deps/` at a pinned commit/baseline. No system SDL3 install. Text rendering uses native DirectWrite (`dwrite.dll`/`dwrite.lib`); SDL3_ttf is an optional fallback via the `sdl3-ttf` vcpkg feature. |
| Dependency linkage | vcpkg triplet `x64-windows-static-md`: static SDL3 (plus SDL3_ttf/FreeType only when the optional `sdl3-ttf` feature is enabled), dynamic CRT (`/MD`, `/MDd`). |
| libvterm | Stays vendored and unchanged; CMake builds it as a separate shared library (`vterm.dll` + `vterm.lib`); `WINDOWS_EXPORT_ALL_SYMBOLS` supplies the Windows exports without editing vendored code. |
| Session layer | A small platform-neutral `PtxPty` abstraction; POSIX uses `forkpty`, Windows uses ConPTY. |
| Process entry | `/SUBSYSTEM:WINDOWS` with our own `wWinMain` that attaches to a parent console for CLI output. |
| Config location | `--config` > `%PTX_CONFIG%` > `%APPDATA%\ptx\config`; `%ProgramData%\ptx\config` is read first as the system-wide base. |
| Font | Cascadia Mono if present, otherwise Consolas, then Courier New. |
| Serial | **Implemented** in `ms-windows/src/serial_win32.c` over Win32 COM ports (`CreateFileW` + DCB/COMMTIMEOUTS). `--serial COMx` and `--serial-info COMx` work; the `PtxPty` session layer wraps serial handles alongside ConPTY. |

## Scope

In scope for the first Windows milestone:

- Native x64 `ptx.exe` built from the same shared `src/` tree as Linux/macOS.
- SDL3 rendering with native DirectWrite text (SDL3_ttf optional fallback),
  input, clipboard, scrollback, selection, menu, and `?2026` synchronized
  output.
- A working Windows PowerShell session hosted in ConPTY, with resize, Unicode
  text, Ctrl+C, paste, and clean teardown.
- Serial-port sessions over Win32 COM ports (`--serial COMx`, `--serial-info
  COMx`), sharing the reader thread and libvterm screen with ConPTY.
- A headless test subset that runs on Windows, plus ConPTY and serial tests.
- Reproducible in-repo dependency bootstrap and a CMake CLI build through Visual
  Studio Build Tools; the generated `.sln`/`.vcxproj` can be opened in full
  Visual Studio if installed.

Out of scope for the first milestone:

- Windows 11 ARM64 and x86; Windows 10.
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

## Directory layout

```
CMakeLists.txt              # root: single build definition, with if(WIN32) branches
CMakePresets.json           # windows-x64 configure/build/test presets

ms-windows/
  README.md                 # this index
  architecture.md
  conpty.md
  build-system.md
  porting-plan.md

  vcpkg.json                # SDL3 manifest (+ optional sdl3-ttf feature), pinned baseline

  src/                      # Windows-only code (may include <windows.h>)
    entry.c                 # wWinMain, console attach, UTF-8 argv -> ptx_main
    pty_conpty.c            # PtxPty implementation over ConPTY and serial handles
    win32_pty.h             # ptx_pty_from_serial() for the Windows session layer
    text_dwrite.c           # native DirectWrite text backend (default)
    win32_compat.c/.h       # UTF-8 <-> UTF-16, env, paths, error text
    serial_win32.c          # Win32 serial backend (DCB, COMMTIMEOUTS, --serial)

  scripts/
    bootstrap-deps.ps1      # clone pinned vcpkg and bootstrap vcpkg.exe
    build.ps1               # CMake configure + build via Visual Studio generator
    build-portable.ps1      # non-admin portable MSVC/SDK + Ninja fallback
    test.ps1                # run ctest for the Windows test subset
    run-qemu-arm.ps1        # download QEMU + Alpine ARMv7 kernel and boot COM4

  .deps/                    # generated, gitignored (vcpkg checkout)
  vcpkg_installed/          # generated, gitignored (manifest install)
  build*/                   # generated, gitignored CMake build trees
```

Shared application code stays in `../src/` (including the new platform-neutral
`ptx_pty.h`, `ptx_platform.h`, POSIX backends, and `tests/test_conpty.c`); the
root `CMakeLists.txt` compiles it together with `ms-windows/src/` on Windows.
`../libvterm/` is never modified. Generated `.sln`/`.vcxproj` files live under
`ms-windows/build/` and are not committed.

## Review points

1. **Build Tools baseline.** The default preset targets Visual Studio 2022
   Build Tools (`Visual Studio 17 2022`, toolset `v143`); Visual Studio 2026
   Build Tools (`Visual Studio 18 2026`, toolset `v145`) is supported via a
   matching preset and requires CMake 4.2+. Confirm which release is primary.
2. **Non-admin toolchain.** The official Build Tools installer requires
   administrator elevation (UAC). The portable MSVC/SDK + Ninja path in
   `build-portable.ps1` is implemented as the non-admin fallback; see
   [build-system.md](build-system.md#non-admin--portable-toolchain-fallback).
3. **Shell override.** Default is Windows PowerShell with no fallback; the
   `PTX_SHELL` override is implemented for tests and `pwsh.exe` users.
4. **Shell exit.** For parity with POSIX, closing the shell leaves the ptx
   window open showing the final screen; auto-closing the window is a separate
   product decision.
5. **Serial.** Implemented with a Win32 `DCB` backend (`serial_win32.c`) and
   `tests/test_serial_win32.c`. QEMU ARMv7 serial testing is scripted in
   `ms-windows/scripts/run-qemu-arm.ps1` (QEMU on COM4, ptx on COM3).
