cmake_minimum_required(VERSION 3.16)
project(ptx VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)   # forkpty / GNU extensions

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)

# ---- Dependencies -------------------------------------------------
# Prefer the upstream CMake config packages when the SDK ships them, and fall
# back to pkg-config otherwise. libvterm only ships a .pc file.
find_package(SDL3 CONFIG QUIET)
if(SDL3_FOUND)
  set(PTX_SDL3 SDL3::SDL3)
else()
  pkg_check_modules(SDL3 REQUIRED IMPORTED_TARGET sdl3)
  set(PTX_SDL3 PkgConfig::SDL3)
endif()

find_package(SDL3_ttf CONFIG QUIET)
if(SDL3_ttf_FOUND)
  set(PTX_SDL3_TTF SDL3_ttf::SDL3_ttf)
else()
  pkg_check_modules(SDL3_TTF REQUIRED IMPORTED_TARGET sdl3-ttf)
  set(PTX_SDL3_TTF PkgConfig::SDL3_TTF)
endif()

# libvterm is vendored (MIT, see libvterm/README.md) and built here as a
# shared library; ptx links against it rather than compiling it in.
add_subdirectory(libvterm)

# ---- Target -------------------------------------------------------
add_executable(ptx
  src/main.c
  src/shim.c
  src/ptx_draw.c
  src/strutil.c
  src/cell.c
  src/buffer.c
  src/terminal.c
  src/scp.c
  src/serial.c
  src/config.c
  src/selection.c
  src/menu.c
  src/render.c
  src/input.c
  src/layout.c
  src/boxdraw.c
  src/adjustment.c
  src/orientable.c
  src/range.c
  src/scrollbar.c
)

target_include_directories(ptx PRIVATE src)

target_link_libraries(ptx PRIVATE
  ${PTX_SDL3}
  ${PTX_SDL3_TTF}
  vterm
  Threads::Threads
)

# forkpty() lives in libutil on macOS/BSD.
if(APPLE OR CMAKE_SYSTEM_NAME MATCHES "BSD")
  target_link_libraries(ptx PRIVATE util)
endif()

if(NOT MSVC)
  target_compile_options(ptx PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

install(TARGETS ptx RUNTIME DESTINATION bin)

# ---- Tests --------------------------------------------------------
# Widget model tests (adjustment / range / scrollbar) need no window: the
# toolkit scene and text types they touch are inert without an application.
enable_testing()
add_executable(test_widgets
  tests/test_widgets.c
  src/adjustment.c
  src/orientable.c
  src/range.c
  src/scrollbar.c
  src/ptx_draw.c
  src/shim.c
)
target_include_directories(test_widgets PRIVATE src)
target_link_libraries(test_widgets PRIVATE ${PTX_SDL3} ${PTX_SDL3_TTF} m)
if(NOT MSVC)
  target_compile_options(test_widgets PRIVATE -Wall -Wextra)
endif()
add_test(NAME widgets COMMAND test_widgets)

# Scrollbar pixel-level rendering: the slider must actually paint, be
# bottom-anchored at the live screen, and move with the viewport value. This
# is the "vertical scrollbar is invisible" regression.
add_executable(test_scrollbar
  tests/test_scrollbar.c
  src/adjustment.c
  src/orientable.c
  src/range.c
  src/scrollbar.c
  src/ptx_draw.c
  src/shim.c
)
target_include_directories(test_scrollbar PRIVATE src)
target_link_libraries(test_scrollbar PRIVATE ${PTX_SDL3} ${PTX_SDL3_TTF} m)
if(NOT MSVC)
  target_compile_options(test_scrollbar PRIVATE -Wall -Wextra)
endif()
add_test(NAME scrollbar COMMAND test_scrollbar)

add_executable(test_boxdraw tests/test_boxdraw.c src/boxdraw.c src/ptx_draw.c src/shim.c)
target_include_directories(test_boxdraw PRIVATE src)
target_link_libraries(test_boxdraw PRIVATE ${PTX_SDL3} ${PTX_SDL3_TTF})
if(NOT MSVC)
  target_compile_options(test_boxdraw PRIVATE -Wall -Wextra)
endif()
add_test(NAME boxdraw COMMAND test_boxdraw)

# Serial backend: drives serial.c / the reader thread over a real PTY pair
# (the same kind of node the QEMU test VM exposes). No window, no hardware.
add_executable(test_serial
  tests/test_serial.c
  src/serial.c
  src/config.c
  src/terminal.c
  src/scp.c
  src/buffer.c
  src/cell.c
  src/adjustment.c
  src/orientable.c
  src/range.c
  src/ptx_draw.c
  src/shim.c
)
target_include_directories(test_serial PRIVATE src)
target_link_libraries(test_serial PRIVATE ${PTX_SDL3} ${PTX_SDL3_TTF}
  vterm Threads::Threads m)
if(APPLE OR CMAKE_SYSTEM_NAME MATCHES "BSD")
  target_link_libraries(test_serial PRIVATE util)
endif()
if(NOT MSVC)
  target_compile_options(test_serial PRIVATE -Wall -Wextra)
endif()
add_test(NAME serial COMMAND test_serial)

# End-to-end UART echo (not part of ctest: needs the QEMU guest). Builds the
# same session as ptx --serial and checks typed text reaches the screen.
add_executable(test_uart_echo
  tests/test_uart_echo.c
  src/serial.c
  src/terminal.c
  src/scp.c
  src/buffer.c
  src/cell.c
  src/adjustment.c
  src/orientable.c
  src/range.c
  src/ptx_draw.c
  src/shim.c
)
target_include_directories(test_uart_echo PRIVATE src)
target_link_libraries(test_uart_echo PRIVATE ${PTX_SDL3} ${PTX_SDL3_TTF}
  vterm Threads::Threads m)
if(NOT MSVC)
  target_compile_options(test_uart_echo PRIVATE -Wall -Wextra)
endif()

# git-config-format reader: grammar, errors, and the typed [ptx]/[serial]
# keys. Needs no window.
add_executable(test_config tests/test_config.c src/config.c src/serial.c
  src/terminal.c src/scp.c src/buffer.c src/cell.c src/adjustment.c src/orientable.c
  src/range.c src/ptx_draw.c src/shim.c)
target_include_directories(test_config PRIVATE src)
target_link_libraries(test_config PRIVATE ${PTX_SDL3} ${PTX_SDL3_TTF} vterm)
if(NOT MSVC)
  target_compile_options(test_config PRIVATE -Wall -Wextra)
endif()
file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/test_config.ini CONTENT
"[ptx]
    scrollback = 12345
    cols = 132
    paste-newline = as-is
[serial]
    path = /dev/ttyS1
    baud = 57600
    parity = even
    data-bits = 7
    stop-bits = 2
    hardware-flow = hardware
")
add_test(NAME config COMMAND test_config ${CMAKE_CURRENT_BINARY_DIR}/test_config.ini)

# Cursor-visibility (DECTCEM) and bare "CSI s" (SCP) regressions: a real PTY
# pair feeds the reader thread, so the stream rewrite and the movecursor
# callback are exercised the way ptx runs them. Needs no window.
add_executable(test_cursor
  tests/test_cursor.c
  src/terminal.c
  src/scp.c
  src/serial.c
  src/buffer.c
  src/cell.c
  src/adjustment.c
  src/orientable.c
  src/range.c
  src/ptx_draw.c
  src/shim.c
)
target_include_directories(test_cursor PRIVATE src)
target_link_libraries(test_cursor PRIVATE ${PTX_SDL3} ${PTX_SDL3_TTF}
  vterm Threads::Threads m)
if(APPLE OR CMAKE_SYSTEM_NAME MATCHES "BSD")
  target_link_libraries(test_cursor PRIVATE util)
endif()
if(NOT MSVC)
  target_compile_options(test_cursor PRIVATE -Wall -Wextra)
endif()
add_test(NAME cursor COMMAND test_cursor)

# Cursor blink: the phase must be clock-derived and drawing a frame must not be
# what re-arms the blink (the "cursor disappears while idle" deadlock). Renders
# the real render_terminal_cells() on a hidden window; needs no display.
add_executable(test_blink
  tests/test_blink.c
  src/render.c
  src/terminal.c
  src/scp.c
  src/serial.c
  src/buffer.c
  src/cell.c
  src/selection.c
  src/menu.c
  src/strutil.c
  src/boxdraw.c
  src/adjustment.c
  src/orientable.c
  src/range.c
  src/scrollbar.c
  src/ptx_draw.c
  src/shim.c
)
target_include_directories(test_blink PRIVATE src)
target_link_libraries(test_blink PRIVATE ${PTX_SDL3} ${PTX_SDL3_TTF}
  vterm Threads::Threads m)
if(APPLE OR CMAKE_SYSTEM_NAME MATCHES "BSD")
  target_link_libraries(test_blink PRIVATE util)
endif()
if(NOT MSVC)
  target_compile_options(test_blink PRIVATE -Wall -Wextra)
endif()
add_test(NAME blink COMMAND test_blink)

# Terminal-engine tests: UTF-8/box-glyph decoding through the vendored
# libvterm. Needs no window; this is the "stray b" regression test.
add_executable(test_utf8 tests/test_utf8.c)
target_link_libraries(test_utf8 PRIVATE vterm)
if(NOT MSVC)
  target_compile_options(test_utf8 PRIVATE -Wall -Wextra)
endif()
add_test(NAME utf8 COMMAND test_utf8)
