# Windows build system

The Windows build is **MSBuild / Visual Studio native**. There is no CMake
build for ptx on Windows. SDL3 and SDL3_ttf are fetched and built inside the
repository using a vcpkg manifest bootstrapped into `ms-windows/.deps/`, so a
fresh checkout does not depend on a system SDL install or a user-wide vcpkg
integration.

## Requirements

| Requirement | Notes |
| --- | --- |
| OS / architecture | Windows 11 x64. Only `Debug|x64` and `Release|x64` configurations exist. |
| Compiler | MSVC C compiler, Visual Studio 2022 17.10+ (toolset `v143`) or Visual Studio 2026 (retarget to `v145`). |
| SDK | Windows 11 SDK; use the latest installed SDK (`WindowsTargetPlatformVersion=10.0`), CI pins a specific Windows 11 SDK (for example `10.0.26100.0`). |
| PowerShell | Windows PowerShell 5.1 (inbox) or PowerShell 7 to run `scripts/*.ps1`. |
| Git | To clone the pinned vcpkg checkout during dependency bootstrap. |
| Not required | System CMake, Ninja, system vcpkg, or preinstalled SDL3/SDL3_ttf. |

## Dependency policy

### Manifest

`ms-windows/vcpkg.json` declares the direct dependencies and pins the vcpkg
registry baseline:

```json
{
  "name": "ptx",
  "version-string": "0.1.0",
  "builtin-baseline": "8d16c216d5f23070cd9c384273e9d917e35d1835",
  "dependencies": [
    "sdl3",
    "sdl3-ttf"
  ]
}
```

The baseline shown is the vcpkg master commit at the time of writing
(2026-12-19); pin the actual manifest to the commit chosen when the build
files are added. `sdl3-ttf` pulls in `freetype` transitively. Its optional
`harfbuzz` and `svg` features are not needed for ptx v1 (basic UTF-8 text and
box-drawing geometry); enable them later only if shaping/color emoji require
it.

### Triplet and linkage

Use the vcpkg triplet **`x64-windows-static-md`**:

- `VCPKG_TARGET_ARCHITECTURE x64`
- `VCPKG_CRT_LINKAGE dynamic` — ptx and dependencies use `/MD` (Debug `/MDd`).
- `VCPKG_LIBRARY_LINKAGE static` — SDL3, SDL3_ttf, and FreeType are static
  libraries linked into `ptx.exe`.

This keeps the runtime output to `ptx.exe` plus `vterm.dll` (and Windows system
DLLs), with no `SDL3.dll` / `SDL3_ttf.dll` / `freetype.dll` deployment.
`x64-windows` (dynamic SDL DLLs) and `x64-windows-static` (static CRT) are
deliberately not used.

### In-repo vcpkg bootstrap

`ms-windows/scripts/bootstrap-deps.ps1` makes the dependency toolchain
repo-local and reproducible:

1. Clone `https://github.com/microsoft/vcpkg` into `ms-windows/.deps/vcpkg` if
   absent; check out the pinned commit (the same commit used for
   `builtin-baseline`). Re-running with `-Force` re-creates/updates the
   checkout.
2. Run `bootstrap-vcpkg.bat -disableMetrics` to produce
   `ms-windows/.deps/vcpkg/vcpkg.exe`.
3. Install the manifest into the local tree:
   `vcpkg install --triplet x64-windows-static-md --x-manifest-root=ms-windows --x-install-root=ms-windows/vcpkg_installed/x64-windows-static-md`.
4. Verify the expected headers/libraries exist before returning success.

No `vcpkg integrate install` is needed, so the user's global MSBuild/vcpkg
configuration is not modified. `ms-windows/.deps/` and
`ms-windows/vcpkg_installed/` are generated and gitignored.

> **CMake note.** vcpkg's SDL3 and SDL3_ttf ports use CMake internally as
> their port build tool (and vcpkg bootstraps its own copy of CMake). ptx's
> build system does not use CMake: there is no Windows `CMakeLists.txt`, no
> CMake configure step, and MSBuild drives compilation/linking of ptx, libvterm,
> and the tests. If the requirement is "no CMake even inside dependency
> builds", the alternative is a checked-in/prebuilt SDL3 + SDL3_ttf SDK or a
> custom dependency build, which trades reproducibility and update effort for
> avoiding CMake entirely.

## MSBuild integration

MSBuild imports vcpkg's props/targets by relative path instead of relying on
user-wide integration.

`ms-windows/Directory.Build.props`:

```xml
<Project>
  <PropertyGroup>
    <VcpkgRoot>$(MSBuildThisFileDirectory).deps\vcpkg\</VcpkgRoot>
    <VcpkgEnableManifest>true</VcpkgEnableManifest>
    <VcpkgTriplet>x64-windows-static-md</VcpkgTriplet>
    <VcpkgManifestRoot>$(MSBuildThisFileDirectory)</VcpkgManifestRoot>
    <PtxPlatformToolset Condition="'$(PtxPlatformToolset)' == ''">v143</PtxPlatformToolset>
    <WindowsTargetPlatformVersion Condition="'$(WindowsTargetPlatformVersion)' == ''">10.0</WindowsTargetPlatformVersion>
  </PropertyGroup>
  <Import Project="$(VcpkgRoot)scripts\buildsystems\msbuild\vcpkg.props" />
</Project>
```

`ms-windows/Directory.Build.targets`:

```xml
<Project>
  <Import Project="$(VcpkgRoot)scripts\buildsystems\msbuild\vcpkg.targets" />
</Project>
```

With `VcpkgEnableManifest=true`, MSBuild can restore/install the manifest
dependencies automatically (using the bootstrapped `vcpkg.exe`) and adds the
installed include/lib directories, autolinks the installed static libraries,
and handles app-local deployment if dynamic dependencies are used later.
`bootstrap-deps.ps1` is still the documented first step so the vcpkg checkout
exists before MSBuild evaluates the imports.

## Solution and projects

`ms-windows/ptx.sln` contains only `Debug|x64` and `Release|x64` solution
configurations.

| Project | Type / subsystem | Output | Sources |
| --- | --- | --- | --- |
| `vterm/vterm.vcxproj` | DLL | `vterm.dll`, `vterm.lib` | `..\..\libvterm\src\*.c` (unchanged vendored sources), `vterm.def` |
| `ptx/ptx.vcxproj` | Windows GUI (`/SUBSYSTEM:WINDOWS`) | `ptx.exe` | shared `..\..\src\*.c` (excluding POSIX-only files), `..\src\*.c`, `vterm.lib` |
| `tests/*.vcxproj` | Console (`/SUBSYSTEM:CONSOLE`) | `test_*.exe` | shared sources needed by each test + `..\src\*.c` |

Shared source includes in `ptx.vcxproj` mirror `CMakeLists.txt`:

- `main.c`, `shim.c`, `ptx_draw.c`, `strutil.c`, `cell.c`, `buffer.c`,
  `terminal.c`, `scp.c`, `config.c`, `selection.c`, `menu.c`, `render.c`,
  `input.c`, `layout.c`, `boxdraw.c`, `adjustment.c`, `orientable.c`,
  `range.c`, `scrollbar.c`, plus the new portable compat helpers and the POSIX
  PTY backend only on POSIX.
- `serial.c` is **not** compiled on Windows in v1.
- Windows-only additions from `ms-windows/src/`: `entry.c`, `pty_conpty.c`,
  `win32_compat.c`.

`vterm.vcxproj` keeps libvterm as a separate shared library:

- Compile the same nine `libvterm/src/*.c` files as the CMake target with
  `/std:c11` and include paths `..\..\libvterm\include` (public) and
  `..\..\libvterm\src` (private).
- Upstream sources have no `__declspec(dllexport)` annotations. Add a
  checked-in `vterm.def` exporting the public `vterm_*` / `vterm_screen_*` API
  ptx uses (or generate it from `libvterm/include/vterm.h`), so `vterm.lib`
  and `vterm.dll` are produced without editing vendored code.
- Post-build copy `vterm.dll` next to `ptx.exe` and test executables.

### Compiler and linker settings

| Setting | Value |
| --- | --- |
| Language | C11: `/std:c11` |
| Source encoding | `/utf-8` |
| Runtime | Release `/MD`, Debug `/MDd` (matches `x64-windows-static-md`) |
| Warnings | `/W4` with targeted disables matching `-Wno-unused-parameter` (for example `/wd4100`); do not introduce new warnings |
| Preprocessor | `_WIN32_WINNT=0x0A00`, `WINVER=0x0A00`, `UNICODE`, `_UNICODE`, `NOMINMAX`, `PTX_HAVE_SERIAL=0`; `WIN32_LEAN_AND_MEAN` in Windows-only sources |
| Include dirs | `..\..\src`, `..\..\libvterm\include`; vcpkg supplies `include` for SDL3/SDL3_ttf/FreeType |
| Libraries | `vterm.lib`, vcpkg autolinked static libs, and the Windows system libs SDL3 requires: `kernel32.lib user32.lib gdi32.lib winmm.lib imm32.lib ole32.lib oleaut32.lib version.lib uuid.lib advapi32.lib setupapi.lib shell32.lib hid.lib mincore.lib` (add `dinput8.lib` if SDL's HIDAPI joystick backend needs it, and `shlwapi.lib` only if a link error requires it) |
| Entry point | `ptx.exe`: `wWinMain` in `ms-windows/src/entry.c`; tests: standard `main` |
| Output | `ms-windows/build/$(Platform)/$(Configuration)/` for binaries; `ms-windows/build/obj/...` for intermediates |

`ptx.exe` uses `/SUBSYSTEM:WINDOWS` so launching from Explorer does not create
an extra console window. `entry.c` attaches to the parent console when ptx is
started from `cmd.exe`/PowerShell, so `--help`, `--config` diagnostics, and
`ptx_warning()` still appear there. SDL3's `SDL_main.h` is not used.

## Commands

From a normal PowerShell prompt at the repository root:

```powershell
# 1. One-time (or after the vcpkg baseline changes): fetch vcpkg + SDL3/SDL3_ttf
powershell.exe -ExecutionPolicy Bypass -File ms-windows\scripts\bootstrap-deps.ps1

# 2. Build
powershell.exe -ExecutionPolicy Bypass -File ms-windows\scripts\build.ps1 -Configuration Debug
powershell.exe -ExecutionPolicy Bypass -File ms-windows\scripts\build.ps1 -Configuration Release

# 3. Run the Windows test subset
powershell.exe -ExecutionPolicy Bypass -File ms-windows\scripts\test.ps1
```

`build.ps1` locates MSBuild with `vswhere.exe` (or accepts a `-MSBuildPath`),
then runs the equivalent of:

```powershell
msbuild.exe ms-windows\ptx.sln /m /p:Configuration=Release /p:Platform=x64
```

From a Developer PowerShell for Visual Studio, the direct command works too:

```powershell
msbuild ms-windows\ptx.sln /m /p:Configuration=Debug /p:Platform=x64
```

Output: `ms-windows/build/x64/Release/ptx.exe` and `vterm.dll`.

## CI and maintenance

- Run a single Windows 11 x64 job: bootstrap dependencies (cached on
  `vcpkg.json` + pinned vcpkg commit), build Debug and Release, run the
  headless tests and the ConPTY integration test, and smoke-launch `ptx.exe`.
- No x86, ARM64, or Windows 10 jobs.
- To upgrade SDL3/SDL3_ttf: bump the vcpkg checkout commit and
  `builtin-baseline` together, delete `ms-windows/.deps` and
  `ms-windows/vcpkg_installed`, re-run bootstrap, rebuild, and rerun tests.
- Add `ms-windows/.deps/`, `ms-windows/vcpkg_installed/`, and
  `ms-windows/build/` to `.gitignore` when the build files are added.
- Do not commit generated dependency/build output or downloaded binaries.
- Licences remain separated: SDL3/SDL3_ttf/FreeType are fetched as
  dependencies with their own licences; vendored libvterm keeps its MIT
  `LICENSE` in `libvterm/`; ptx's own sources remain 0BSD.
