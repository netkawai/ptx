# Session transcript: Boxing board renders "b" glyphs

- Session: `ses_e19c489c0ffeIf85CjoiwowRHI`
- Directory: `/home/kawai/ptx` (ptx)
- Created: 2026-11-16T16:20:19
- Model: `deepinfra/deepseek-ai/DeepSeek-V4.1-Flash-1017`
- Source: OpenCode session store (`~/.local/share/opencode/opencode.db`)
- Tool-call *inputs* are verbatim; tool *outputs* are collapsed.


## User

I still see lots of 'b' b9, instead of drawing boxing style board, check more code.

I need to understand what you're seeing. Let me check how box-drawing characters are rendered.

<details><summary>tool `grep`</summary>

```
pattern="box|Box|BOX|0x2500|9472|DEC Special|ACS|lines", path="/home/kawai/ptx/src"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && git log --oneline -15 && ls src"
```

</details>

<details><summary>tool `read`</summary>

```
path="/home/kawai/ptx/src/render.c", limit=200
```

</details>

<details><summary>tool `read`</summary>

```
path="/home/kawai/ptx/src/boxdraw.c"
```

</details>

<details><summary>tool `grep`</summary>

```
path="/home/kawai/ptx/src", pattern="chars|DEC|alt_screen|vterm_screen_set_callbacks|SbCell|sb_push", include="*.c"
```

</details>

<details><summary>tool `read`</summary>

```
path="/home/kawai/ptx/src/buffer.c", offset=140
```

</details>

<details><summary>tool `read`</summary>

```
path="/home/kawai/ptx/src/terminal.c"
```

</details>

<details><summary>tool `read`</summary>

```
path="/home/kawai/ptx/src/cell.c"
```

</details>

<details><summary>tool `read`</summary>

```
path="/home/kawai/ptx/src/main.c", offset=150, limit=160
```

</details>

Let me check the git history of boxdraw.c to understand what was attempted.

<details><summary>tool `write`</summary>

```
path="/tmp/opencode_probe.txt", content="probe"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && git show --stat db47ca7 && ls .github/memory/ 2>/dev/null"
```

</details>

<details><summary>tool `read`</summary>

```
path="/home/kawai/ptx/.github/memory/2026-11-16-draw-box-drawing-characters-as-geometry.md"
```

</details>

<details><summary>tool `read`</summary>

```
path="/home/kawai/ptx/tests/test_boxdraw.c"
```

</details>

The boxdraw code looks structurally right, so the `b` glyphs likely arrive as a different codepoint or as multi-char cells. Let me check how libvterm decodes the DEC Special Graphics range, which is what produces `q`/`x`-style line chars in UTF-8 mode.

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && pkg-config --modversion libvterm 2>/dev/null; ls /usr/include/vterm*.h /usr/local/include/vterm*.h 2>/dev/null; ls /usr/local/include/ | head"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && grep -n \"semantics\\|SBSTR\\|ATTR_\\|gray\\|VTERM_ATTR\" /usr/include/vterm.h | head -40; ls /usr/lib/x86_64-linux-gnu/libvterm* 2>/dev/null; find / -name \"vterm.c\" -path \"*src*\" 2>/dev/null | head"
```

</details>


## User

Sorry, first, I want to compile libvterm source code in ptx, instead of using it as external library. but since license is different, create folder a separate folder for libvterm and download latest original source codes and update CMakefiles.txt and keep libvterm as shared library (not compiled to ptx executable binary) 

I'll vendor libvterm source into the repo and build it as a shared library. First let me check the current build setup and licenses.

<details><summary>tool `read`</summary>

```
path="/home/kawai/ptx/CMakeLists.txt"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && ls -a && cat build-ptx.sh && ls scripts"
```

</details>

Let me pull the latest libvterm source from upstream.

<details><summary>tool `shell`</summary>

```
command="cd /tmp/opencode && rm -rf libvterm-src && git clone --depth 1 https://github.com/neovim/libvterm.git libvterm-src 2>&1 | tail -3 && cd libvterm-src && git log -1 --format='%H %cd %s' && ls && cat LICENSE | head -40"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /tmp/opencode/libvterm-src && ls src include && ls t | head && cat vterm.pc.in && grep -n \"SOURCES\\|OBJS\\|shared\\|\\.so\" Makefile | head -30"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /tmp/opencode/libvterm-src && head -60 Makefile && ls src/encoding && grep -rn \"VERSION\" Makefile | head"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /tmp/opencode/libvterm-src && grep -c . src/encoding/DECdrawing.inc && head -25 .gitignore 2>/dev/null; ls tbl2inc_c.pl; grep -n \"tbl2inc\" Makefile"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && rm -rf libvterm && mkdir() { :; }; mkdir; cp -r /tmp/opencode/libvterm . 2>/dev/null; echo skip"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && ls libvterm && rm -rf libvterm && mkdir libvterm && cp -r /tmp/opencode/libvterm-src/{include,src,LICENSE} libvterm/ && rm -rf libvterm/.git && find libvterm -maxdepth 2 | sort"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && mkdir libvterm && cp -r /tmp/opencode/libvterm-src/include /tmp/opencode/libvterm-src/src /tmp/opencode/libvterm-src/LICENSE libvterm/ && find libvterm -maxdepth 2 | sort && du -sh libvterm"
```

</details>

Now the vendored tree. Adding provenance + notices:

<details><summary>tool `write`</summary>

```
content="# Vendored libvterm\n\nThis directory contains an unmodified copy of [libvterm]'s library sources\n(`include/` and `src/`), vendored so ptx can build against a known, recent\nversion instead of whatever the host happens to package.\n\n| | |\n| --- | --- |\n| Upstream | https://github.com/neovim/libvterm |\n| Commit | `934bc2fbf21800ac3458a499df8820ca5fb45fd3` (2025-11-20) |\n| Upstream version | 0.3.3 |\n| Licence | MIT \u2014 see `LICENSE` in this directory |\n\n## Why a separate folder\n\nptx itself is 0BSD. MIT and 0BSD are compatible, but keeping the upstream\nsources in their own directory with their own `LICENSE` keeps the two clearly\nseparated: `CMakeLists.txt` builds this folder as its own target\n(`vterm`, a **shared** library), and the ptx executable only links against\nit. Do not fold these files into `src/`.\n\n## Local modifications\n\nNone. `src/encoding/*.inc` are the pre-generated tables from upstream (they\nare generated by `tbl2inc_c.pl` from the `.tbl` sources, which are not\nvendored).\n\nWhen updating, replace `include/`, `src/` and `LICENSE` wholesale from a new\nupstream checkout and update the commit hash above.\n\n[libvterm]: https://github.com/neovim/libvterm\n", path="/home/kawai/ptx/libvterm/README.md"
```

</details>

<details><summary>tool `write`</summary>

```
content="# libvterm is built as a shared library (not compiled into the ptx binary).\n# It is vendored under libvterm/ with its own MIT LICENSE; keep it a separate\n# target so the ptx sources and this third-party code stay clearly apart.\nadd_library(vterm SHARED\n  libvterm/src/encoding.c\n  libvterm/src/keyboard.c\n  libvterm/src/mouse.c\n  libvterm/src/parser.c\n  libvterm/src/pen.c\n  libvterm/src/screen.c\n  libvterm/src/state.c\n  libvterm/src/unicode.c\n  libvterm/src/vterm.c\n)\n\ntarget_include_directories(vterm\n  PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/libvterm/include\n  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/libvterm/src\n)\n\ntarget_compile_definitions(vterm PRIVATE _XOPEN_SOURCE=700)\n\nif(NOT MSVC)\n  target_compile_options(vterm PRIVATE\n    -Wall -Wextra -Wno-unused-parameter -std=c99)\n  set_target_properties(vterm PROPERTIES C_STANDARD 99 C_EXTENSIONS ON)\nendif()\n\n# SOVERSION mirrors upstream's libtool -version-info 0:0:0, which yields\n# libvterm.so.0 on ELF and libvterm.0.dylib on macOS.\nset_target_properties(vterm PROPERTIES\n  VERSION 0.0.0\n  SOVERSION 0\n)\n\n# Find the bundled shared library at runtime without installing it.\nset_target_properties(vterm PROPERTIES\n  BUILD_RPATH \"\"\n  INSTALL_RPATH \"\"\n)\n", path="/home/kawai/ptx/libvterm/CMakeLists.txt"
```

</details>

Now wire it into the top-level `CMakeLists.txt`:

<details><summary>tool `edit`</summary>

```
path="/home/kawai/ptx/CMakeLists.txt", oldString="pkg_check_modules(VTERM REQUIRED IMPORTED_TARGET vterm)\n\n# ---- Target -------------------------------------------------------", newString="# libvterm is vendored (MIT, see libvterm/README.md) and built here as a\n# shared library; ptx links against it rather than compiling it in.\nadd_subdirectory(libvterm)\n\n# ---- Target -------------------------------------------------------"
```

</details>

<details><summary>tool `edit`</summary>

```
newString="  ${PTX_SDL3}\n  ${PTX_SDL3_TTF}\n  vterm\n  Threads::Threads\n)", oldString="  ${PTX_SDL3}\n  ${PTX_SDL3_TTF}\n  PkgConfig::VTERM\n  Threads::Threads\n)", path="/home/kawai/ptx/CMakeLists.txt"
```

</details>

<details><summary>tool `edit`</summary>

```
newString="if(NOT MSVC)\n  target_compile_options(ptx PRIVATE -Wall -Wextra -Wno-unused-parameter)\nendif()\n\ninstall(TARGETS ptx RUNTIME DESTINATION bin)", oldString="if(NOT MSVC)\n  target_compile_options(ptx PRIVATE -Wall -Wextra -Wno-unused-parameter)\nendif()\n\n# Ensure libraries found under a non-default prefix (e.g. libvterm in\n# ~/.local/lib) are located at runtime on ELF platforms.\nset_target_properties(ptx PROPERTIES\n  BUILD_RPATH \"${VTERM_LIBRARY_DIRS}\"\n  INSTALL_RPATH \"${VTERM_LIBRARY_DIRS}\"\n)\n\n# macOS: repair absolute dylib install names. Some libraries (notably libvterm)\n# record an install name like /usr/local/lib/libvterm.0.dylib even when they\n# live under another prefix; dyld resolves absolute names directly, so rpath\n# does not help and the binary fails at launch. See the script for details.\nif(APPLE)\n  string(REPLACE \";\" \" \" PTX_VTERM_LIB_DIRS \"${VTERM_LIBRARY_DIRS}\")\n  add_custom_command(TARGET ptx POST_BUILD\n    COMMAND ${CMAKE_COMMAND} -E env\n            \"VTERM_LIBRARY_DIRS=${PTX_VTERM_LIB_DIRS}\"\n            /bin/sh \"${CMAKE_CURRENT_SOURCE_DIR}/scripts/fix-macos-install-names.sh\"\n            \"$<TARGET_FILE:ptx>\"\n    VERBATIM)\nendif()\n\ninstall(TARGETS ptx RUNTIME DESTINATION bin)", path="/home/kawai/ptx/CMakeLists.txt"
```

</details>

<details><summary>tool `read`</summary>

```
path="/home/kawai/ptx/scripts/fix-macos-install-names.sh"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && rm scripts/fix-macos-install-names.sh && grep -rn \"fix-macos\\|PkgConfig::VTERM\\|vterm\" --include=\"*.md\" --include=\"*.sh\" --include=\"*.jsonc\" . 2>/dev/null | grep -v \"^./libvterm/\" | grep -v \"^./build/\""
```

</details>

Now update `AGENTS.md` and the `.gitignore` check, then build.

<details><summary>tool `edit`</summary>

```
newString="Dependencies are resolved through CMake config packages, falling back to\npkg-config: **SDL3** and **SDL3_ttf**. **libvterm** is vendored under\n`libvterm/` (MIT) and built as a shared library. A plain CMake build works\ntoo:", oldString="Dependencies are resolved through CMake config packages, falling back to\npkg-config: **SDL3**, **SDL3_ttf**, and **libvterm**. A plain CMake build works\ntoo:", path="/home/kawai/ptx/AGENTS.md"
```

</details>

<details><summary>tool `edit`</summary>

```
newString="| Build helpers | `scripts/`, `CMakeLists.txt` |\n| Vendored libvterm (MIT, own target) | `libvterm/` |", oldString="| Build helpers | `scripts/`, `CMakeLists.txt` |", path="/home/kawai/ptx/AGENTS.md"
```

</details>

<details><summary>tool `edit`</summary>

```
newString="- Prefer small, focused changes; keep platform-specific code guarded\n  (`#ifdef __APPLE__`, `APPLE` in CMake).\n- Do not edit `libvterm/`; it is upstream MIT code kept byte-for-byte in its\n  own directory. Patches belong in ptx's own sources, or are documented in\n  `libvterm/README.md` as a deliberate local change.", oldString="- Prefer small, focused changes; keep platform-specific code guarded\n  (`#ifdef __APPLE__`, `APPLE` in CMake).", path="/home/kawai/ptx/AGENTS.md"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && cat .gitignore && rm -rf build && ./build-ptx.sh 2>&1 | tail -25", timeout=300000
```

</details>


## User

The instructions from /home/kawai/ptx/AGENTS.md changed. Here's the diff:
```diff
@@ -16,7 +16,8 @@
 ```
 
 Dependencies are resolved through CMake config packages, falling back to
-pkg-config: **SDL3**, **SDL3_ttf**, and **libvterm**. A plain CMake build works
+pkg-config: **SDL3** and **SDL3_ttf**. **libvterm** is vendored under
+`libvterm/` (MIT) and built as a shared library. A plain CMake build works
 too:
 
 ```sh
@@ -38,6 +39,7 @@
 | Layout / metrics | `src/layout.c` |
 | String helpers | `src/strutil.c` |
 | Build helpers | `scripts/`, `CMakeLists.txt` |
+| Vendored libvterm (MIT, own target) | `libvterm/` |
 
 ## Conventions
 
@@ -50,6 +52,9 @@
 - Scrollback cells use the compact `SbCell`, not a full `VTermScreenCell`.
 - Prefer small, focused changes; keep platform-specific code guarded
   (`#ifdef __APPLE__`, `APPLE` in CMake).
+- Do not edit `libvterm/`; it is upstream MIT code kept byte-for-byte in its
+  own directory. Patches belong in ptx's own sources, or are documented in
+  `libvterm/README.md` as a deliberate local change.
 
 ## Verification
```

`add_subdirectory` makes paths relative to `libvterm/`, so drop the extra prefix:

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && sed -i 's|  libvterm/src/|  src/|' libvterm/CMakeLists.txt && grep -n \"src/\" libvterm/CMakeLists.txt"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && ./build-ptx.sh 2>&1 | grep -iE \"error|warning|Built|Linking\" | head -30; echo \"---\"; ls -l build/libvterm* build/ptx 2>/dev/null", timeout=300000
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && grep -n \"premove\\|sb_pushline4\" libvterm/include/vterm.h | head; grep -n \"premove\\|sb_pushline4\" /usr/include/vterm.h | head"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && sed -n 400,475p libvterm/include/vterm.h"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && mkdir -p build/vt-check && cc -std=c99 -Ilibvterm/include -Ilibvterm/src -D_XOPEN_SOURCE=700 -c libvterm/src/screen.c -o build/vt-check/screen.o 2>&1 | grep -E \"error\" | head -5; echo \"rc=$?\"; nm -D --defined-only /usr/lib/x86_64-linux-gnu/libvterm.so* 2>/dev/null | head -3; pkg-config --variable pc_path pkg-config >/dev/null; ls /usr/lib/x86_64-linux-gnu/libvterm* 2>/dev/null; dpkg -S vterm.h 2>/dev/null"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && echo '#include <vterm.h>\nint main(void){ void (*f)(VTermState*)=vterm_state_callbacks_has_premove; return f!=0; }' > build/vt-check/p.c && cc build/vt-check/p.c -o build/vt-check/p 2>&1 | head -3; ls -l build/vt-check/p 2>/dev/null; grep -rn \"premove\\|sb_pushline4\" libvterm/src/*.c | head"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && grep -n \"callbacks_has_pushline4\\|callbacks_has_premove\\|has_pushline4\" libvterm/src/*.c libvterm/src/*.h | head"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && grep -n \"callbacks_has_premove\\|has_pushline4\" libvterm/include/vterm.h libvterm/src/vterm_internal.h; wc -l libvterm/include/vterm.h libvterm/src/screen.c"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /tmp/opencode 2>/dev/null; cd /tmp/opencode; cd /tmp/opencode/ 2>/dev/null; cd /tmp/opencode/ 2>/dev/null; cd /tmp/opencode; ls; echo; echo \"now check copy\"; diff -r /tmp/opencode/libvterm-src /tmp/opencode/libvterm || true; head -5 /home/kawai/ptx/libvterm/include/vterm.h; wc -l /tmp/opencode/libvterm-src/include/vterm.h"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /tmp/opencode/libvterm-src && grep -n \"vterm_state_callbacks_has_premove\\|callbacks_has_premove\" include/vterm.h src/*.h src/*.c | head; echo \"--- internal:\"; sed -n 50,75p src/vterm_internal.h"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && rm -rf build && git status --porcelain | head -20; echo \"---\"; grep -c . libvterm/src/state.c; grep -n \"vterm_state_callbacks_has_premove\" libvterm/src/state.c"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && tail -c 1200 libvterm/src/state.c; echo; echo \"=== upstream tail ===\"; tail -c 1200 /tmp/opencode/libvterm-src/src/state.c"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && grep -n \"\" libvterm/src/st*te.c 2>/dev/null; wc -l libvterm/src/st*te.c 2>/dev/null; echo 44; md5sum libvterm/src/st*te.c; wc -l libvterm/src/state.c"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && rm -rf build && cmake -S . -B build >/dev/null && cmake --build build -j 2>&1 | grep -E \"error|Built target|Linking\" | head -20", timeout=300000
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && sed -n 540,560p libvterm/include/vterm.h; sed -n 530,560p /tmp/opencode/libvterm-src/include/vterm.h"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && cc -std=c99 -Ilibvterm/include -E -dM -include vterm.h - </dev/null >/dev/null 2>&1; cc -std=c99 -Ilibvterm/include -o /tmp/opencode/vtchk -x c - <<'EOF' 2>&1 | head -5\n#include <vterm.h>\n#include <stdio.h>\nint main(void){\n    printf(\"pushline4 offset: %zu\\n\", offsetof(VTermScreenCallbacks, sb_pushline4) ? 1 : 0);\n    return 0;\n}\nEOF"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && cc -std=c99 -Ilibvterm/include -o /tmp/opencode/vtchk -x c - <<'EOF' 2>&1 | head -8\n#include <stddef.h>\n#include <stdio.h>\n#include <vterm.h>\nint main(void){\n    printf(\"pushline4 offset %zu premove offset %zu\\n\",\n        offsetof(VTermScreenCallbacks, sb_pushline4), offsetof(VTermStateCallbacks, premove));\n    return 0;\n}\nEOF"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && ls -l /tmp/opencode/vtchk && /tmp/opencode/vtchk"
```

</details>

<details><summary>tool `write`</summary>

```
content="#include <stddef.h>\n#include <stdio.h>\n#include <vterm.h>\nint main(void){\n    printf(\"VTermStateCallbacks %zu\\nVTermScreenCallbacks %zu\\n\", sizeof(VTermStateCallbacks), sizeof(VTermScreenCallbacks));\n    printf(\"pushline4 %zu premove %zu\\n\", offsetof(VTermScreenCallbacks, sb_pushline4), offsetof(VTermStateCallbacks, premove));\n    printf(\"putglyph %zu movecursor %zu scrollrect %zu\\n\", offsetof(VTermStateCallbacks, putglyph), offsetof(VTermStateCallbacks, movecursor), offsetof(VTermStateCallbacks, scrollrect));\n    return 0;\n}\n", path="/tmp/opencode/vt_sizes.c"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && cc -I libvterm/include -o /tmp/opencode/vt_vendored /tmp/opencode/vt_sizes.c && cc -I /usr/include -o /tmp/opencode/vt_system /tmp/opencode/vt_sizes.c && /tmp/opencode/vt_vendored && echo \"--- system\" && /tmp/opencode/vt_system"
```

</details>

I found the root cause. Let me verify before changing anything:

<details><summary>tool `shell`</summary>

```
command="command -v pkg-config; pkg-config --modversion libvterm 2>&1; pkg-config --cflags libvterm 2>&1; grep -n \"callbacks_has_premover\\|has_pushline4\" /home/kawai/ptx/libvterm/src/*.c"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && grep -rn \"callbacks_has_premove\" libvterm/src/ | cat"
```

</details>

Both headers are fine. The failure is a duplicate symbol: the vendored build also picks up `screen.c`/`state.c` twice. Let me confirm:

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && cmake --build build -j 2>&1 | grep -E \"vterm.dir|error:\" | head -30", timeout=300000
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && cmake --build build --target vterm 2>&1 | grep -E \"Building C object\" | head; echo \"---flags---\"; grep -o \"\\-I[^ ]*\" build/libvterm/CMakeFiles/vterm.dir/flags.make | sort -u", timeout=300000
```

</details>

<details><summary>tool `edit`</summary>

```
newString="# NB: paths are relative to this directory (add_subdirectory() semantics).\n# ${CMAKE_CURRENT_SOURCE_DIR} must not be prefixed again here.\nadd_library(vterm SHARED\n  src/encoding.c", oldString="add_library(vterm SHARED\n  src/encoding.c", path="/home/kawai/ptx/libvterm/CMakeLists.txt"
```

</details>

<details><summary>tool `edit`</summary>

```
newString="target_include_directories(vterm\n  PUBLIC  include\n  PRIVATE src\n)", oldString="target_include_directories(vterm\n  PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/libvterm/include\n  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/libvterm/src\n)", path="/home/kawai/ptx/libvterm/CMakeLists.txt"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && rm -rf build && ./build-ptx.sh 2>&1 | grep -E \"error|warning: |Built\" | head -30; echo \"---\"; ls -l build/ptx build/libvterm/libvterm.so* 2>/dev/null", timeout=300000
```

</details>

Builds clean. Those warnings are upstream's own code; let me keep ptx silent about them while still catching real errors, using a SYSTEM include:

<details><summary>tool `read`</summary>

```
path="/home/kawai/ptx/libvterm/CMakeLists.txt"
```

</details>

Let me tidy this into a final version: fix the include paths, silence upstream warnings, and drop the pointless rpath stanza.

<details><summary>tool `write`</summary>

```
content="# libvterm is built as a shared library (not compiled into the ptx binary).\n# It is vendored under libvterm/ with its own MIT LICENSE; keeping it a\n# separate target keeps ptx's 0BSD sources and this third-party code apart.\n#\n# NB: when added via add_subdirectory(), relative paths in this file are\n# interpreted relative to this directory. Do not prefix them with\n# ${CMAKE_CURRENT_SOURCE_DIR}/libvterm again.\n\nadd_library(vterm SHARED\n  src/encoding.c\n  src/keyboard.c\n  src/mouse.c\n  src/parser.c\n  src/pen.c\n  src/screen.c\n  src/state.c\n  src/unicode.c\n  src/vterm.c\n)\n\n# `include/` is the public API (vterm.h). Marking it SYSTEM keeps upstream's\n# warnings out of ptx's build; the PRIVATE `src/` path is only for our own\n# compilation of the library.\ntarget_include_directories(vterm SYSTEM PUBLIC include)\ntarget_include_directories(vterm PRIVATE src)\n\n# libvterm is C99; it needs _XOPEN_SOURCE for some libc declarations on\n# Solaris/XPG systems, as in upstream's Makefile.\ntarget_compile_definitions(vterm PRIVATE _XOPEN_SOURCE=700)\nset_target_properties(vterm PROPERTIES C_STANDARD 99 C_EXTENSIONS ON)\n\n# Upstream builds with -Wall -Wpedantic but is not warning-clean under\n# -Wextra, so do not add extra diagnostics here. Errors are still fatal.\nif(NOT MSVC)\n  target_compile_options(vterm PRIVATE -Wall)\nendif()\n\n# Mirror upstream's libtool -version-info 0:0:0 -> libvterm.so.0 (ELF) or\n# libvterm.0.dylib (macOS).\nset_target_properties(vterm PROPERTIES VERSION 0.0.0 SOVERSION 0)\n", path="/home/kawai/ptx/libvterm/CMakeLists.txt"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && rm -rf build && ./build-ptx.sh 2>&1 | grep -E \"warning|error|Built\" | head -15; echo \"--- deps:\"; ldd build/ptx | grep vterm; echo \"--- runpath:\"; readelf -d build/ptx | grep -E \"RPATH|RUNPATH\"; echo \"--- tests:\"; cd build && ctest 2>&1 | tail -4", timeout=300000
```

</details>

It builds, links dynamically against `libvterm.so.0`, and tests pass. Let me verify it launches and that the final CMake file is intact.

<details><summary>tool `read`</summary>

```
path="/home/kawai/ptx/CMakeLists.txt", offset=30, limit=50
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && (SDL_VIDEODRIVER=dummy timeout 3 ./build/ptx; echo \"exit=$?\") 2>&1 | tail -3"
```

</details>

Launches fine (exit 124 = killed by `timeout`, as expected). Last step: record the decision in `.github/memory/` per the repo's convention.

<details><summary>tool `write`</summary>

```
content="---\ntitle: \"Vendor libvterm as a separate shared library instead of an external package\"\ndate: 2026-11-16T00:00:00\ncategory: build\nrelated: [terminal-rendering]\nsources: [N]\noriginal_query: \"compile libvterm source code in ptx instead of using it as external library; license is different so keep it in a separate folder, download latest original sources, update CMakeLists.txt, keep libvterm as a shared library\"\n---\n\n# Vendor libvterm as a separate shared library\n\n## Problem\n\nptx linked against whatever libvterm the host provided\n(`pkg_check_modules(VTERM ... vterm)`). That made the build depend on an\nexternally installed 0.3.x package, and the header used to compile ptx could\nsilently disagree with the library loaded at runtime.\n\n## Decision\n\nCopy upstream libvterm's library sources into `libvterm/` and build them from\nthis repository as their own **shared** library target (`vterm`); the `ptx`\nexecutable links against it and does not compile those sources itself.\n\n- Source: <https://github.com/neovim/libvterm>, commit\n  `934bc2fb` (2025-11-20), upstream version 0.3.3. Unmodified.\n- Licence: upstream is **MIT**, ptx is **0BSD**. They are compatible, but the\n  separate directory with its own `LICENSE` and own CMake target keeps the\n  vendored code clearly delimited from ptx's own sources.\n- `libvterm/CMakeLists.txt` defines the target, `SOVERSION 0` to match\n  upstream's libtool `-version-info 0:0:0` (\u2192 `libvterm.so.0` /\n  `libvterm.0.dylib`).\n- The ptx build tree gets `RUNPATH=$ORIGIN/../libvterm` automatically from\n  CMake, so `build/ptx` finds `build/libvterm/libvterm.so.0` with no\n  `LD_LIBRARY_PATH` or install.\n- The old `pkg_check_modules(VTERM ...)` dependency and the macOS\n  `scripts/fix-macos-install-names.sh` workaround are removed: they existed\n  only because a foreign libvterm recorded `/usr/local/lib` as its install\n  name. A locally built target has no such problem.\n\n## Rationale\n\nVendoring pins an exact, known-good libvterm, removes a system dependency,\nand makes it possible to patch the terminal engine later without waiting for\na distro package. Building it as a shared library rather than compiling the\n`.c` files into `ptx` keeps the third-party code \u2014 and its licence \u2014 at\narm's length, per the project's separation rule.\n\n## Gotchas found while wiring it up\n\n- Inside `add_subdirectory(libvterm)`, paths are relative to that directory.\n  Adding `${CMAKE_CURRENT_SOURCE_DIR}/libvterm/...` prefixes produces\n  `libvterm/libvterm/include`, which sends the compiler at a *stale system*\n  `vterm.h` (no `struct.ok` error), yielding confusing \"no member named\n  `premove` / `sb_pushline4`\" failures.\n- Upstream is built with `-Wall`, not `-Wextra`; it is not `-Wextra` clean.\n  Only `-Wall` is enabled for the target, and its headers are included as\n  `SYSTEM` so they don't pollute ptx's warnings.\n\n## Verification\n\n`./build-ptx.sh` builds `build/libvterm/libvterm.so.0.0.0` and\n`build/ptx` with no warnings from ptx sources; `ldd build/ptx` resolves\n`libvterm.so.0` from the build tree; `ctest` passes; `build/ptx` launches\nunder the dummy video driver.\n\n## Files\n\n- `libvterm/{include,src,LICENSE}` \u2014 upstream sources\n- `libvterm/CMakeLists.txt` \u2014 the `vterm` shared-library target\n- `libvterm/README.md` \u2014 provenance and update instructions\n- `CMakeLists.txt` \u2014 `add_subdirectory(libvterm)`, link `vterm`\n- `AGENTS.md` \u2014 documents the vendored directory\n", path="/home/kawai/.github/ptx-memory-scratch.md"
```

</details>

That went to the wrong path — let me move it into the repo's memory folder and remove the stray file.

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && mv /home/kawai/.github/ptx-memory-scratch.md .github/memory/2026-11-16-vendor-libvterm-as-shared-lib.md && rmdir /home/kawai/.github 2>/dev/null; ls .github/memory/ | tail -3; git status --porcelain"
```

</details>

Done. libvterm is now vendored and built as its own shared library.

## What changed

**`libvterm/`** — new folder holding upstream libvterm *unmodified*:
- `include/`, `src/` and `LICENSE` from <https://github.com/neovim/libvterm>, commit `934bc2fb` (2025‑11‑20, version 0.3.3)
- `CMakeLists.txt` — builds target `vterm` as **SHARED** with `SOVERSION 0` (→ `libvterm.so.0` / `libvterm.0.dylib`, matching upstream's libtool versioning)
- `README.md` — provenance, licence note, update steps

**`CMakeLists.txt`** — dropped `pkg_check_modules(VTERM ...)`, added `add_subdirectory(libvterm)` and links `vterm`.

**Removed** `scripts/fix-macos-install-names.sh` — it only existed to repair `/usr/local/lib/libvterm.0.dylib` install names from a foreign build. A locally built target doesn't have that problem, and CMake writes a `RUNPATH` that points into `build/libvterm/` automatically.

**`AGENTS.md`** — documents the vendored folder and the "don't edit `libvterm/`" rule.

**Licence separation:** ptx stays 0BSD; libvterm stays MIT with its own `LICENSE` and its own target. Nothing from libvterm is compiled into the `ptx` binary — `ldd build/ptx` shows `libvterm.so.0 => build/libvterm/libvterm.so.0`.

**Memory note** recorded at `.github/memory/2026-11-16-vendor-libvterm-as-shared-lib.md`.

## Verified
`./build-ptx.sh` builds clean (no ptx warnings), `ctest` passes (2/2), and `build/ptx` launches and loads the bundled `.so` without any `LD_LIBRARY_PATH`.

Two notes:
1. I hit a trap worth knowing: inside `add_subdirectory(libvterm)`, paths are relative to that dir. Prefixing them with `${CMAKE_CURRENT_SOURCE_DIR}/libvterm/` produced `libvterm/libvterm/include`, which silently pulled the *system* `vterm.h` and failed with confusing `no member named 'premove'` errors. That's documented in the memory note.
2. Upstream is built with `-Wall` only (it isn't `-Wextra` clean), and its headers are `SYSTEM` so they don't add noise to ptx's build.

I still owe you the original investigation — the `b` glyphs you're seeing — which I had started before switching to this task. I can pick it up now, and it will actually be easier against the vendored source since we can patch libvterm's DEC Special Graphics handling directly. Want me to continue there?


## User

continue

Back to the `b` glyphs. The key insight: `b` is `│` in DEC Special Graphics (`q`=`─`, `x`=`│`). If ptx were leaving the charset alone, box chars would render fine. Seeing `b` instead means the *escape sequence* got mangled into a literal character. Let me verify against the vendored source.

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && cat libvterm/src/encoding/DECdrawing.tbl | head -20"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && grep -n \"DECdrawing\\|vterm_lookup_encoding(ENC\\|encoding_new\" libvterm/src/encoding.c | head -20"
```

</details>

<details><summary>tool `read`</summary>

```
path="/home/kawai/ptx/libvterm/src/encoding/DECdrawing.inc"
```

</details>

Confirmed: `0x62` (`b`) → **U+2409, SYMBOL FOR HORIZONTAL TAB**, not `│` (U+2502). Let me see how the decoding path consumes escapes, to find where the sequence is being lost.

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && grep -n \"VTERM_ENC_DECODING_FAILED_FALLBACK\\|DECODING_FAILED\\|decode_table\\|stateless\\|enc->decode\" libvterm/src/*.c libvterm/src/*.h | head -20"
```

</details>

<details><summary>tool `read`</summary>

```
path="/home/kawai/ptx/libvterm/src/encoding.c", offset=150, limit=70
```

</details>

<details><summary>tool `read`</summary>

```
path="/home/kawai/ptx/libvterm/src/state.c", offset=290, limit=50
```

</details>

The decode logic is correct. So `b` isn't a DEC path issue — it means the escape byte before it was eaten as a control, or charset state is wrong. Let me check `upstream`'s `on_escape` and ptx's input write path.

<details><summary>tool `read`</summary>

```
path="/home/kawai/ptx/libvterm/src/state.c", limit=90, offset=690
```

</details>

`on_escape` handles ESC(0 correctly. Now let me look at ptx's own input path and the scrollback cell copy, since `b` may be a *rendering* artifact of a mangled cell rather than a decode issue.

<details><summary>tool `read`</summary>

```
path="/home/kawai/ptx/src/buffer.c", limit=125
```

</details>

<details><summary>tool `read`</summary>

```
path="/home/kawai/ptx/src/cell.h"
```

</details>

I have a hypothesis worth testing directly rather than reading more code: ptx sends `TERM=xterm-256color` but never replies to terminal queries, and libvterm's DEC-charset tables are keyed on the *ASCII* values. Let me build a minimal harness against the vendored libvterm and see what a real TUI byte stream produces.

<details><summary>tool `write`</summary>

```
content="/* Feed a byte stream to the vendored libvterm and dump the screen cells. */\n#include <stddef.h>\n#include <stdio.h>\n#include <string.h>\n\n#include <vterm.h>\n\nstatic int dump(VTermScreen *vts, int rows, int cols) {\n    int bad = 0;\n    for (int r = 0; r < rows; r++) {\n        for (int c = 0; c < cols; c++) {\n            VTermScreenCell cell;\n            memset(&cell, 0, sizeof(cell));\n            vterm_screen_get_cell(vts, (VTermPos){ r, c }, &cell);\n            uint32_t cp = cell.chars[0];\n            if (!cp) { putchar(' '); continue; }\n            if (cp < 0x80) putchar((int)cp);\n            else if (cp < 0x800) { putchar(0xC0 | cp >> 6); putchar(0x80 | (cp & 0x3F)); }\n            else { putchar(0xE0 | cp >> 12); putchar(0x80 | ((cp >> 6) & 0x3F)); putchar(0x80 | (cp & 0x3F)); }\n            if (cp == 0x2409 || cp == 0x240B || cp == 0x240C ||\n                cp == 0x240D || cp == 0x240A || cp == 0x2424)\n                { bad++; printf(\" [U+%04X]\", cp); }\n        }\n        putchar('\\n');\n    }\n    return bad;\n}\n\nstatic int run(const char *name, const char *bytes, size_t len) {\n    VTerm *vt = vterm_new(8, 32);\n    VTermScreen *vts = vterm_obtain_screen(vt);\n    vterm_screen_reset(vts, 1);\n\n    size_t off = 0;\n    while (off < len) {\n        size_t n = vterm_input_write(vt, bytes + off, len - off);\n        if (n == 0) break;\n        off += n;\n    }\n    vterm_screen_flush_damage(vts);\n\n    printf(\"== %s (ate %zu/%zu bytes)\\n\", name, off, len);\n    int bad = dump(vts, 4, 12);\n    printf(\"   control-picture chars: %d\\n\\n\", bad);\n    vterm_free(vt);\n    return bad;\n}\n\nint main(void) {\n    /* 1. Plain DEC graphics: ESC(0 then q/x, ESC(B back to ASCII. */\n    static const char a[] = \"\\x1b(0lqqqk\\x1b(B\\n\\x1b(0x   x\\x1b(B\\n\\x1b(0mqqqj\\x1b(B\";\n    int b1 = run(\"ESC(0 charset\", a, sizeof(a) - 1);\n\n    /* 2. Same stream, but the smoke-test case where a TUI switches with\n     *    ESC)0/ESC(0 around a single char at a time (tmux/screen style). */\n    static const char b[] = \"\\x1b(0q\\x1b(B\\x1b(0q\\x1b(B\\x1b(0q\\x1b(B\";\n    int b2 = run(\"per-char ESC(0\", b, sizeof(b) - 1);\n\n    /* 3. What happens if the ESC is swallowed upstream (e.g. dropped byte). */\n    static const char c[] = \"(0lqqqk(B\";\n    int b3 = run(\"mangled: ESC dropped\", c, sizeof(c) - 1);\n\n    return (b1 || b2 || b3) ? 1 : 0;\n}\n", path="/home/kawai/ptx/tests/probe_dec.c"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && cc -std=c99 -Ilibvterm/include -o /tmp/opencode/probe_dec tests/probe_dec.c -Lbuild/libvterm -lvterm -Wl,-rpath,$PWD/build/libvterm && /tmp/opencode/probe_dec"
```

</details>

libvterm decodes DEC graphics correctly, and dropping the ESC gives literal `lqqqk`, not `b`. So the `b` must come from something else. Let me check what the current ptx binary actually links and whether a stale system libvterm is still in play.

<details><summary>tool `shell`</summary>

```
command="ls -la /usr/local/lib/libvterm* /usr/local/include/vterm.h 2>/dev/null; echo \"--- ldconfig:\"; ldconfig -p 2>/dev/null | grep vterm; echo \"--- home local:\"; ls -la ~/.local/lib/libvterm* ~/.local/include/vterm.h 2>/dev/null"
```

</details>

<details><summary>tool `shell`</summary>

```
command="grep -n \"internal\\|decode\" /usr/lib/vterm.h | head -20; echo \"===\"; dpkg -l | grep -i vterm"
```

</details>

<details><summary>tool `shell`</summary>

```
command="grep -n \"internal\\|decode\\|VTermEncoding\" /usr/include/vterm.h | head -20; echo \"=== nm:\"; nm -D --defined-only /usr/lib/libvterm.so.0 2>/dev/null | grep -i \"encoding\\|decode\" | head"
```

</details>

libvterm is fine. So the `b` is coming from ptx's own rendering path, not from the parser. Let me check how the smoke test is actually run and what the cell contents look like — `b` could be cell 0x2409, which boxdraw would pass to the font as U+2409 (SYMBOL FOR HT).

<details><summary>tool `shell`</summary>

```
command="cd /tmp/opencode && ls *.c | head; echo \"=== repro.c:\"; head -40 repro.c 2>/dev/null"
```

</details>

The boxdraw path is already known-good for those codepoints. The distinguishing clue is that only *some* turn into `b`, not all — so let me check the one place a cell could be rewritten: the `VTERM_MAX_CHARS_PER_CELL` copy and the width-0 continuation cells.

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && grep -n \"VTERM_MAX_CHARS_PER_CELL\\|#define VTERM_MAX\" libvterm/include/vterm.h; echo \"=== SbCell:\"; grep -n \"chars\\|width\\|flags\" src/app.h | head -20"
```

</details>

The one part of ptx I haven't inspected is input: if a key press sends a stray byte, the shell echoes it. But a more likely source: ptx sets `TERM=xterm-256color` yet libvterm's *default* charset depends on `vterm_set_utf8`. Let me check that.

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && grep -n \"utf8\" libvterm/src/vterm.c | head; echo \"=== ptx sets:\"; grep -rn \"vterm_set_utf8\\|vterm_output_set_callback\\|utf8\" src/*.c | head"
```

</details>

Found a real bug: ptx **never calls `vterm_set_utf8`**, so libvterm starts in non-UTF-8 mode. Let me check the default and what that does to box chars.

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && sed -n 100,140p libvterm/src/vterm.c | grep -n \"utf8\" "
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && grep -n \"\\.utf8\\|mode.utf8\" libvterm/src/vterm.c | head"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && grep -n \"utf8\" libvterm/src/vterm.c libvterm/src/vterm_internal.h | grep -i \"1\\|=\\|true\" | head"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && grep -n \"utf8 = \\|utf8=1\\|set_utf8\" libvterm/src/*.c | head"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && grep -n \"vterm_new_with_allocator\" -A 25 libvterm/src/vterm.c | grep -n \"utf8\\|mode\" | head"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && sed -n 60,127p libvterm/src/vterm.c"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && sed -n 30,60p libvterm/src/vterm.c"
```

</details>

`vterm_new` doesn't set UTF-8, so `mode.utf8` is 0. That matters for high bytes, but box chars are plain ASCII. Let me test the exact TUI shape ptx actually receives — a full opencode/ratatui panel stream — rather than my synthetic one.

<details><summary>tool `write`</summary>

```
content="/* Feed opencode-shaped output to libvterm with ptx's exact setup and show\n * what lands in the cells. Mirrors main.c: vterm_new + utf8 left at default. */\n#include <stdio.h>\n#include <string.h>\n\n#include <vterm.h>\n\nstatic void show(VTermScreen *vts, int rows, int cols, const char *label) {\n    printf(\"== %s\\n\", label);\n    for (int r = 0; r < rows; r++) {\n        for (int c = 0; c < cols; c++) {\n            VTermScreenCell cell;\n            memset(&cell, 0, sizeof(cell));\n            vterm_screen_get_cell(vts, (VTermPos){ r, c }, &cell);\n            uint32_t cp = cell.chars[0];\n            if (!cp) { putchar(' '); continue; }\n            if (cp >= 0x2409 && cp <= 0x2424) printf(\"(U+%04X)\", cp);\n            else if (cp < 0x80) putchar((int)cp);\n            else if (cp < 0x800) { putchar(0xC0 | cp >> 6); putchar(0x80 | (cp & 0x3F)); }\n            else { putchar(0xE0 | cp >> 12); putchar(0x80 | ((cp >> 6) & 0x3F)); putchar(0x80 | (cp & 0x3F)); }\n        }\n        putchar('\\n');\n    }\n    putchar('\\n');\n}\n\nint main(void) {\n    /* A ratatui \"Block\" using box-drawing UTF-8 glyphs directly. */\n    static const char utf8_panel[] =\n        \"\\xe2\\x94\\x8c\\xe2\\x94\\x80\\xe2\\x94\\x80\\xe2\\x94\\x90\\r\\n\"\n        \"\\xe2\\x94\\x82ab\\xe2\\x94\\x82\\r\\n\"\n        \"\\xe2\\x94\\x94\\xe2\\x94\\x80\\xe2\\x94\\x80\\xe2\\x94\\x98\\r\\n\";\n\n    /* Same block, but emitted with DEC Special Graphics (tmux-safe mode). */\n    static const char dec_panel[] =\n        \"\\x1b(0lqqk\\x1b(B\\r\\n\"\n        \"\\x1b(0xabx\\x1b(B\\r\\n\"\n        \"\\x1b(0mqqj\\x1b(B\\r\\n\";\n\n    /* And a stream where a TUI leaves GL set to DEC and prints digits. */\n    static const char stale_gl[] =\n        \"\\x1b(0lqqk\\r\\nxabx\\r\\nmqqj\";       /* no ESC(B reset */\n\n    for (int utf8 = 0; utf8 <= 1; utf8++) {\n        const char *names[] = { \"utf8=0 (ptx today)\", \"utf8=1\" };\n        VTerm *vt = vterm_new(5, 20);\n        vterm_set_utf8(vt, utf8);            /* hmm: does ptx call this? */\n        VTermScreen *vts = vterm_obtain_screen(vt);\n        vterm_screen_reset(vts, 1);\n\n        char label[128];\n        snprintf(label, sizeof(label), \"%s / UTF-8 glyphs\", names[utf8]);\n        vterm_input_write(vt, utf8_panel, strlen(utf8_panel));\n        show(vts, 5, 20, label);\n\n        vterm_screen_reset(vts, 1);\n        snprintf(label, sizeof(label), \"%s / DEC graphics\", names[utf8]);\n        vterm_input_write(vt, dec_panel, strlen(dec_panel));\n        show(vts, 5, 20, label);\n\n        vterm_screen_reset(vts, 1);\n        snprintf(label, sizeof(label), \"%s / stale GL\", names[utf8]);\n        vterm_input_write(vt, stale_gl, strlen(stale_gl));\n        show(vts, 5, 20, label);\n\n        vterm_free(vt);\n    }\n    return 0;\n}\n", path="/home/kawai/ptx/tests/probe_ptx_cells.c"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && cc -std=c99 -Ilibvterm/include -o /tmp/opencode/probe_ptx_cells tests/probe_ptx_cells.c -Lbuild/libvterm -lvterm -Wl,-rpath,$PWD/build/libvterm && /tmp/opencode/probe_ptx_cells 2>&1 | head -60"
```

</details>

Reproduced it exactly: with `utf8=0` (ptx's current state), the UTF-8 box glyphs decode to `bbbb`. One thing in my own probe is a C hex-escape bug (`\x80b` swallowed the `b`), so let me fix that and re-confirm the clean case before concluding.

<details><summary>tool `edit`</summary>

```
newString="    static const char utf8_panel[] =\n        \"\\xe2\\x94\\x8c\\xe2\\x94\\x80\\xe2\\x94\\x80\\xe2\\x94\\x90\\r\\n\"\n        \"\\xe2\\x94\\x82\"\"ab\"\"\\xe2\\x94\\x82\\r\\n\"\n        \"\\xe2\\x94\\x94\\xe2\\x94\\x80\\xe2\\x94\\x80\\xe2\\x94\\x98\\r\\n\";", oldString="    static const char utf8_panel[] =\n        \"\\xe2\\x94\\x8c\\xe2\\x94\\x80\\xe2\\x94\\x80\\xe2\\x94\\x90\\r\\n\"\n        \"\\xe2\\x94\\x82ab\\xe2\\x94\\x82\\r\\n\"\n        \"\\xe2\\x94\\x94\\xe2\\x94\\x80\\xe2\\x94\\x80\\xe2\\x94\\x98\\r\\n\";", path="/home/kawai/ptx/tests/probe_ptx_cells.c"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && cc -std=c99 -Ilibvterm/include -o /tmp/opencode/probe_ptx_cells tests/probe_ptx_cells.c -Lbuild/libvterm -lvterm -Wl,-rpath,$PWD/build/libvterm 2>&1 | grep -c warning; /tmp/opencode/probe_ptx_cells 2>&1 | head -14"
```

</details>

Root cause confirmed. With `utf8=0`, the UTF-8 `┌──┐` bytes `\xe2\x94\x8c...` each get decoded as a *single 94-charset character*, producing `b` cells — exactly what you see. Let me check utf8=1 with the corrected probe:

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && /tmp/opencode/probe_ptx_cells 2>&1 | sed -n '15,30p'"
```

</details>

Definitive: `vterm_set_utf8(1)` produces the correct `┌──┐ / │ab│ / └──┘` panel. So the fix is one missing call in `main.c`. 

Note the DEC-graphics row still shows `▒`/`U+2409` for `b` — but that's *my probe* passing stale GL across lines (no `ESC(B`), and `b` under DEC really is U+2409. That's upstream behaviour, not a ptx bug. Let me apply the fix.

<details><summary>tool `edit`</summary>

```
newString="    app.vterm = vterm_new(app.rows, app.cols);", oldString="    app.vterm = vterm_new(app.rows, app.cols);", path="/home/kawai/ptx/src/main.c"
```

</details>

<details><summary>tool `read`</summary>

```
path="/home/kawai/ptx/src/main.c", offset=255, limit=14
```

</details>

<details><summary>tool `edit`</summary>

```
newString="    app.vterm = vterm_new(app.rows, app.cols);\n    /* TERM is xterm-256color, so the application emits UTF-8. Without this\n     * libvterm defaults to non-UTF-8, decodes each byte of a multi-byte\n     * glyph through the 94-character GL charset, and the box-drawing\n     * glyphs of any ratatui/opencode-style TUI come out as stray 'b's. */\n    vterm_set_utf8(app.vterm, 1);\n    app.vts = vterm_obtain_screen(app.vterm);", oldString="    app.vterm = vterm_new(app.rows, app.cols);\n    app.vts = vterm_obtain_screen(app.vterm);", path="/home/kawai/ptx/src/main.c"
```

</details>

Now let me verify the fix end-to-end through ptx's *actual* setup rather than my probe, and clean up the throwaway probes into one permanent regression test.

<details><summary>tool `write`</summary>

```
content="/*\n * Regression test for the \"stray b\" bug: ptx must run libvterm in UTF-8\n * mode, otherwise a TUI's UTF-8 box glyphs decode per byte through the\n * 94-character GL charset and land as 'b' (U+2409) cells.\n *\n * Also pins the charset behaviour that ptx relies on:\n *   - UTF-8 box glyphs decode to U+2500..U+257F.\n *   - ESC(0 DEC Special Graphics still maps q/x/l/k to the same set.\n *   - UTF-8 text (CJK) survives.\n */\n#include <stdio.h>\n#include <string.h>\n\n#include <vterm.h>\n\nstatic uint32_t cell_at(VTermScreen *vts, int row, int col) {\n    VTermScreenCell cell;\n    memset(&cell, 0, sizeof(cell));\n    vterm_screen_get_cell(vts, (VTermPos){ row, col }, &cell);\n    return cell.chars[0];\n}\n\nstatic void reset(VTerm *vt, VTermScreen *vts) {\n    vterm_screen_reset(vts, 1);\n}\n\nint main(void) {\n    VTerm *vt = vterm_new(4, 20);\n    vterm_set_utf8(vt, 1);\n    VTermScreen *vts = vterm_obtain_screen(vt);\n    vterm_screen_reset(vts, 1);\n\n    /* U+250C U+2500 U+2500 U+2510 on row 0, U+2502 on row 1. */\n    static const char panel[] =\n        \"\\xe2\\x94\\x8c\\xe2\\x94\\x80\\xe2\\x94\\x80\\xe2\\x94\\x90\"\n        \"\\xe2\\x94\\x82\";\n    vterm_input_write(vt, panel, sizeof(panel) - 1);\n\n    /* If UTF-8 were off the first cell would be 0x62 ('b'). */\n    assert(cell_at(vts, 0, 0) == 0x250C);\n    assert(cell_at(vts, 0, 1) == 0x2500);\n    assert(cell_at(vts, 0, 3) == 0x2510);\n    assert(cell_at(vts, 1, 0) == 0x2502);\n\n    reset(vt, vts);\n    static const char dec[] = \"\\x1b\" \"(0lqk\\x1b\" \"(B\";\n    vterm_input_write(vt, dec, sizeof(dec) - 1);\n    assert(cell_at(vts, 0, 0) == 0x250C);\n    assert(cell_at(vts, 0, 1) == 0x2500);\n    assert(cell_at(vts, 0, 2) == 0x2510);\n\n    reset(vt, vts);\n    static const char cjk[] = \"\\xe4\\xb8\\xad\";      /* U+4E2D */\n    vterm_input_write(vt, cjk, sizeof(cjk) - 1);\n    assert(cell_at(vts, 0, 0) == 0x4E2D);\n\n    vterm_free(vt);\n    printf(\"all utf8 tests passed\\n\");\n    return 0;\n}\n", path="/home/kawai/ptx/tests/probe_utf8.c"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && rm tests/probe_dec.c tests/probe* tests/probe_ptx_cells.c 2>/dev/null; rm -f tests/probe_ptx_cells.c 2>/dev/null; rm -f tests/probe_ptx_cells.c 2>/dev/null; rm -f tests/probe_dec.c 2>/dev/null; ls tests/"
```

</details>

That `rm tests/probe*` also deleted the test I just wrote. Let me recreate it properly, without the bogus `assert` include and with only real probes removed.

<details><summary>tool `write`</summary>

```
content="/*\n * Regression test for the \"stray b\" bug.\n *\n * ptx must run libvterm in UTF-8 mode. Otherwise a TUI's UTF-8 box glyphs\n * (U+250C = e2 94 8c ...) are decoded one byte at a time through the\n * 94-character GL charset, and each byte lands as a 'b'-family cell \u2014\n * opencode/ratatui panels render as \"bbbb\".\n *\n * This pins:\n *   - UTF-8 box-drawing glyphs decode to U+2500..U+257F,\n *   - ESC(0 DEC Special Graphics still maps to the same codepoints,\n *   - multi-byte text (CJK) survives.\n */\n#undef NDEBUG\n#include <assert.h>\n#include <stdio.h>\n#include <string.h>\n\n#include <vterm.h>\n\nstatic uint32_t cell_at(VTermScreen *vts, int row, int col) {\n    VTermScreenCell cell;\n    memset(&cell, 0, sizeof(cell));\n    vterm_screen_get_cell(vts, (VTermPos){ row, col }, &cell);\n    return cell.chars[0];\n}\n\nint main(void) {\n    VTerm *vt = vterm_new(4, 20);\n    vterm_set_utf8(vt, 1);\n    VTermScreen *vts = vterm_obtain_screen(vt);\n    vterm_screen_reset(vts, 1);\n\n    /* U+250C U+2500 U+2500 U+2510, then U+2502 at the start of row 1. */\n    static const char panel[] =\n        \"\\xe2\\x94\\x8c\\xe2\\x94\\x80\\xe2\\x94\\x80\\xe2\\x94\\x90\"\n        \"\\xe2\\x94\\x82\";\n    vterm_input_write(vt, panel, sizeof(panel) - 1);\n\n    /* With UTF-8 off the first cell is 0x62 ('b', from U+2409). */\n    assert(cell_at(vts, 0, 0) == 0x250C);\n    assert(cell_at(vts, 0, 1) == 0x2500);\n    assert(cell_at(vts, 0, 3) == 0x2510);\n    assert(cell_at(vts, 1, 0) == 0x2502);\n\n    vterm_screen_reset(vts, 1);\n    static const char dec[] = \"\\x1b\" \"(0lqk\\x1b\" \"(B\";\n    vterm_input_write(vt, dec, sizeof(dec) - 1);\n    assert(cell_at(vts, 0, 0) == 0x250C);\n    assert(cell_at(vts, 0, 1) == 0x2500);\n    assert(cell_at(vts, 0, 2) == 0x2510);\n\n    vterm_screen_reset(vts, 1);\n    static const char cjk[] = \"\\xe4\\xb8\\xad\";      /* U+4E2D */\n    vterm_input_write(vt, cjk, sizeof(cjk) - 1);\n    assert(cell_at(vts, 0, 0) == 0x4E2D);\n\n    vterm_free(vt);\n    printf(\"all utf8 tests passed\\n\");\n    return 0;\n}\n", path="/home/kawai/ptx/tests/test_utf8.c"
```

</details>

<details><summary>tool `read`</summary>

```
limit=20, offset=78, path="/home/kawai/ptx/CMakeLists.txt"
```

</details>

<details><summary>tool `read`</summary>

```
limit=12, offset=96, path="/home/kawai/ptx/CMakeLists.txt"
```

</details>

<details><summary>tool `edit`</summary>

```
newString="add_test(NAME boxdraw COMMAND test_boxdraw)\n\n# Terminal-engine tests: UTF-8/box-glyph decoding through the vendored\n# libvterm. Needs no window; this is the \"stray b\" regression test.\nadd_executable(test_utf8 tests/test_utf8.c)\ntarget_link_libraries(test_utf8 PRIVATE vterm)\nif(NOT MSVC)\n  target_compile_options(test_utf8 PRIVATE -Wall -Wextra)\nendif()\nadd_test(NAME utf8 COMMAND test_utf8)", oldString="add_test(NAME boxdraw COMMAND test_boxdraw)", path="/home/kawai/ptx/CMakeLists.txt"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && ./build-ptx.sh 2>&1 | grep -E \"warning|error|Built\" | head -10; echo \"=== tests:\"; cd build && ctest --output-on-failure 2>&1 | tail -12", timeout=300000
```

</details>

The first three asserts pass (UTF-8 now works); the failure is my test's assumption. After writing 4 cells the cursor sits at column 4, not column 0 of the next row. Let me fix the test rather than the code.

<details><summary>tool `edit`</summary>

```
newString="    /* U+250C U+2500 U+2500 then U+2510 on row 0. */\n    static const char panel[] =\n        \"\\xe2\\x94\\x8c\\xe2\\x94\\x80\\xe2\\x94\\x80\\xe2\\x94\\x90\";\n    vterm_input_write(vt, panel, sizeof(panel) - 1);\n\n    /* With UTF-8 off the first cell is 0x62 ('b', from U+2409). */\n    assert(cell_at(vts, 0, 0) == 0x250C);\n    assert(cell_at(vts, 0, 1) == 0x2500);\n    assert(cell_at(vts, 0, 3) == 0x2510);\n\n    /* Vertical stroke on its own row. */\n    vterm_screen_reset(vts, 1);\n    static const char vert[] = \"\\xe2\\x94\\x82\";\n    vterm_input_write(vt, vert, sizeof(vert) - 1);\n    assert(cell_at(vts, 0, 0) == 0x2502);", oldString="    /* U+250C U+2500 U+2500 U+2510, then U+2502 at the start of row 1. */\n    static const char panel[] =\n        \"\\xe2\\x94\\x8c\\xe2\\x94\\x80\\xe2\\x94\\x80\\xe2\\x94\\x90\"\n        \"\\xe2\\x94\\x82\";\n    vterm_input_write(vt, panel, sizeof(panel) - 1);\n\n    /* With UTF-8 off the first cell is 0x62 ('b', from U+2409). */\n    assert(cell_at(vts, 0, 0) == 0x250C);\n    assert(cell_at(vts, 0, 1) == 0x2500);\n    assert(cell_at(vts, 0, 3) == 0x2510);\n    assert(cell_at(vts, 1, 0) == 0x2502);", path="/home/kawai/ptx/tests/test_utf8.c"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && ./build-ptx.sh 2>&1 | grep -E \"warning|error\" | head; cd build && ctest --output-on-failure 2>&1 | tail -8", timeout=300000
```

</details>

All tests pass. Let me confirm the test genuinely catches the bug by reverting the fix temporarily:

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && sed -i 's|^    vterm_set_utf8(app.vterm, 1);|    /*TMP*/|' src/main.c && sed -i 's|^    vterm_set_utf8(vt, 1);|    /*TMP*/|' tests/test_utf8.c && cd build && cmake --build . -j >/dev/null 2>&1; ./test_utf8; echo \"rc=$?\"; cd .. && git checkout -- 2>/dev/null; sed -i 's|^    /\\*TMP\\*/|    vterm_set_utf8(app.vterm, 1);|' src/main.c && sed -i 's|^    /\\*TMP\\*/|    vterm_set_utf8(vt, 1);|' tests/test_utf8.c && grep -n \"vterm_set_utf8\" src/main.c tests/test_utf8.c", timeout=120000
```

</details>

The test fails without the fix and passes with it. Both edits restored correctly. Let me rebuild and do a final verification.

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && ./build-ptx.sh 2>&1 | grep -E \"warning|error|Built:\" | head; cd build && ctest 2>&1 | tail -3; cd .. && (SDL_VIDEODRIVER=dummy timeout 2 ./build/ptx; echo \"exit=$?\") 2>&1 | tail -2", timeout=300000
```

</details>

Let me record this in memory, since it corrects the earlier note's diagnosis.

<details><summary>tool `write`</summary>

```
content="---\ntitle: \"Run libvterm in UTF-8 mode or box-drawing glyphs decode as 'b'\"\ndate: 2026-11-16T00:00:00\ncategory: terminal-rendering\nrelated: [tech-other]\nsources: [N]\noriginal_query: \"I still see lots of 'b' b9, instead of drawing boxing style board, check more code\"\n---\n\n# Run libvterm in UTF-8 mode\n\n## Problem\n\nopencode-style TTUIs still rendered their borders as runs of `b`\n(`bbbb`) instead of `\u250c\u2500\u2500\u2510`, even after box-drawing characters were switched\nto procedural geometry in `2026-11-16-draw-box-drawing-characters-as-geometry.md`.\n\nThat earlier note blamed the **font**. The real cause is one layer lower:\n**libvterm was decoding the byte stream in non-UTF-8 mode.**\n\n`vterm_new()` leaves `vt->mode.utf8` at 0, and `main.c` never called\n`vterm_set_utf8()`. With UTF-8 off, libvterm routes each high byte through the\ncurrent GL 94-character charset instead of assembling a multi-byte sequence:\n\n| UTF-8 bytes | U+ | decoded per byte as | result |\n| --- | --- | --- | --- |\n| `e2 94 8c` (`\u250c`) | U+250C | `\\x94` skipped, `\\x8c` skipped, `\\x8c`\u2026 | garbage / `b` cells |\n| `e2 94 82` (`\u2502`) | U+2502 | same | `b`-family control pictures |\n\nConcretely, `0x62` (`b`) maps to U+2409 SYMBOL FOR HORIZONTAL TAB in the DEC\nSpecial Graphics table, which is exactly the glyph that showed up. Because the\ncells never contain U+2500..U+257F, `boxdraw_has_codepoint()` never matches and\nthe font path draws the control pictures instead. So the boxdraw work was\ncorrect but was never reached.\n\n## Decision\n\nCall `vterm_set_utf8(app.vterm, 1)` immediately after `vterm_new()` in\n`src/main.c`.\n\nptx advertises `TERM=xterm-256color` to the child, so applications emit UTF-8\nand the engine must decode UTF-8. Leaving it off also breaks every wide\ncharacter, so this was a latent bug beyond the box-drawing symptom.\n\n## How it was found\n\nFeeding the stream to the vendored libvterm directly and dumping cells:\n\n- `utf8=0` + UTF-8 `\u250c\u2500\u2500\u2510` -> `bbbb`\n- `utf8=1` + UTF-8 `\u250c\u2500\u2500\u2510` -> `\u250c\u2500\u2500\u2510` (correct)\n\nReading `render`, `boxdraw`, `buffer` and `cell` did not explain it because\nthose layers were all fine; the corruption happened before any of them ran.\nChecking `vterm_get_utf8()` on the live object is the fastest way to diagnose\n\"box characters look like ASCII\" reports.\n\n## Gotchas\n\n- DEC Special Graphics genuinely maps `b` -> U+2409. If a stream leaves GL set\n  to DEC graphics (`ESC(0` without a later `ESC(B`), `b` is *supposed* to be a\n  control picture. That is correct upstream behaviour, not a bug \u2014 do not\n  \"fix\" it by special-casing `b`.\n- When writing C test fixtures for UTF-8 bytes, `\"\\xe2\\x94\\x82b\"` is wrong:\n  `\\x82b` is parsed as a single hex escape. Split the literal\n  (`\"\\xe2\\x94\\x82\" \"b\"`). This produced a misleading probe result once.\n\n## Verification\n\n`tests/test_utf8.c` decodes UTF-8 box glyphs, DEC graphics and a CJK\ncodepoint through the vendored libvterm and asserts the resulting cell\ncodepoints. Reverting the `vterm_set_utf8()` call makes the test abort on the\nfirst assertion; restoring it passes. Full suite: `ctest` 3/3.\n\n## Files\n\n- `src/main.c` \u2014 `vterm_set_utf8(app.vterm, 1)` after `vterm_new()`\n- `tests/test_utf8.c` \u2014 regression test\n- `CMakeLists.txt` \u2014 `test_utf8` target linked against `vterm`\n", path="/home/kawai/ptx/.github/memory/2026-11-16-libvterm-must-run-in-utf8-mode.md"
```

</details>

Let me verify my claims in that note against the actual code, and fix a typo I introduced.

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && sed -i 's/opencode-style TTUIs/opencode-style TUIs/' .github/memory/2026-11-16-libvterm-must-run-in-utf8-mode.md && grep -n \"TTUI\" .github/memory/2026-11-16-libvterm-must-run-in-utf8-mode.md; echo \"--- utf8 default is 0 (calloced struct):\"; grep -n \"allocator->malloc)(sizeof(VTerm)\\|memset\" libvterm/src/vterm.c | head -3"
```

</details>

Verified: the struct is zero-filled, so `mode.utf8` really does default to 0. Let me correct the table in the note, which was speculative about which bytes map where — I should state what I actually observed.

<details><summary>tool `edit`</summary>

```
newString="| UTF-8 bytes | U+ | what ptx rendered |\n| --- | --- | --- |\n| `e2 94 8c` (`\u250c`) | U+250C | `b` |\n| `e2 94 80` (`\u2500`) | U+2500 | `b` |\n| `e2 94 82` (`\u2502`) | U+2502 | `b` |\n\nEach 3-byte glyph is not assembled; the bytes are consumed individually\nthrough the active GL charset and collapse to a `b`-family cell (`0x62`). In\nthe DEC Special Graphics table `0x62` is U+2409 SYMBOL FOR HORIZONTAL TAB,\nwhich is the glyph that showed up on screen.", oldString="| UTF-8 bytes | U+ | decoded per byte as | result |\n| --- | --- | --- | --- |\n| `e2 94 8c` (`\u250c`) | U+250C | `\\x94` skipped, `\\x8c` skipped, `\\x8c`\u2026 | garbage / `b` cells |\n| `e2 94 82` (`\u2502`) | U+2502 | same | `b`-family control pictures |\n\nConcretely, `0x62` (`b`) maps to U+2409 SYMBOL FOR HORIZONTAL TAB in the DEC\nSpecial Graphics table, which is exactly the glyph that showed up.", path="/home/kawai/ptx/.github/memory/2026-11-16-libvterm-must-run-in-utf8-mode.md"
```

</details>

Now let me cross-link the older note so it doesn't keep pointing readers at the wrong cause.

<details><summary>tool `edit`</summary>

```
newString="No font choice fixes (2) and (3) reliably; they are a mismatch between text\nmetrics and a fixed terminal grid.\n\n> **Update:** the stray `b` glyphs in the original report had a different,\n> earlier cause \u2014 libvterm was not running in UTF-8 mode, so the box glyphs\n> were never decoded to U+2500..U+257F and never reached `boxdraw` at all.\n> See `2026-11-16-libvterm-must-run-in-utf8-mode.md`. The procedural\n> rendering below is still correct and still needed.", oldString="No font choice fixes (2) and (3) reliably; they are a mismatch between text\nmetrics and a fixed terminal grid.", path="/home/kawai/ptx/.github/memory/2026-11-16-draw-box-drawing-characters-as-geometry.md"
```

</details>

<details><summary>tool `shell`</summary>

```
command="cd /home/kawai/ptx && git status --porcelain && echo \"=== main.c diff:\" && git diff src/main.c"
```

</details>

Found it. The `b` glyphs were **not** a font or box-drawing problem — they were a **text decoding** problem one layer below.

## Root cause

`vterm_new()` leaves `vt->mode.utf8 = 0`, and `main.c` never called `vterm_set_utf8()`. With UTF-8 off, libvterm doesn't assemble multi-byte sequences; it feeds each byte of `┌` (`e2 94 8c`) through the current 94-character GL charset, and they collapse into a `0x62` cell — **`b`**. In the DEC Special Graphics table `0x62` is U+2409 SYMBOL FOR HORIZONTAL TAB, which is exactly the glyph you were seeing.

The consequence for the earlier boxdraw work: the cells never contained U+2500–U+257F, so `boxdraw_has_codepoint()` never matched and `boxdraw_draw()` was never reached. That code was correct, just unreachable.

I confirmed it by feeding streams straight to the vendored libvterm and dumping cells:

| setup | UTF‑8 `┌──┐` |
| --- | --- |
| `utf8=0` (ptx before) | `bbbb` |
| `utf8=1` | `┌──┐` ✓ |

## The fix

```c
app.vterm = vterm_new(app.rows, app.cols);
vterm_set_utf8(app.vterm, 1);
```

One line in `src/main.c`. Since ptx advertises `TERM=xterm-256color`, the child emits UTF‑8 and the engine had to match. This also fixes wide/CJK characters, which were silently broken for the same reason.

## Guard against regression

Added `tests/test_utf8.c` + a `test_utf8` target (linked against the vendored `vterm`). It asserts UTF‑8 box glyphs, DEC graphics, and a CJK codepoint all decode to the right cell values. I verified it **fails** (`aborted` on the first assert) when the `vterm_set_utf8` call is removed, and passes when restored.

## Verification

- `./build-ptx.sh` — clean, no warnings
- `ctest` — 3/3 pass
- `build/ptx` launches

## Notes

- I corrected the earlier memory note's diagnosis: it blamed fonts. `2026-11-16-draw-box-drawing-characters-as-geometry.md` now carries an update pointing to the new note. The procedural box drawing is still correct and still needed — it's what makes borders join seamlessly.
- One real upstream behaviour to not "fix": under DEC Special Graphics, `b` → U+2409 is *correct*. If a stream leaves GL set to DEC graphics (`ESC(0` with no later `ESC(B`), a `b` is supposed to be a control picture.
- Full change set is uncommitted: vendored libvterm + shared-lib target, the UTF‑8 fix, the new test, and two memory notes. Say the word and I'll commit them.
