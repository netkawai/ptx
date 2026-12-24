cmake_minimum_required(VERSION 3.16)
project(ptx VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)   # forkpty / GNU extensions on POSIX

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

if(WIN32)
  if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "ptx supports Windows x64 only (32-bit is not supported)")
  endif()
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64|ARM64EC|arm64ec)$")
    message(FATAL_ERROR "ptx supports Windows x64 only (ARM64 is not supported)")
  endif()
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
  set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

  # Dependencies come from the repo-local vcpkg manifest via
  # CMAKE_TOOLCHAIN_FILE (see ms-windows/build-system.md).
  find_package(SDL3 CONFIG REQUIRED)
  set(PTX_SDL3 SDL3::SDL3)
  find_package(SDL3_ttf CONFIG REQUIRED)
  set(PTX_SDL3_TTF SDL3_ttf::SDL3_ttf)
else()
  find_package(PkgConfig REQUIRED)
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
endif()

find_package(Threads REQUIRED)

function(ptx_configure_target target)
  if(WIN32)
    target_compile_definitions(${target} PRIVATE
      _WIN32_WINNT=0x0A00
      WINVER=0x0A00
      UNICODE
      _UNICODE
      NOMINMAX
      PTX_HAVE_SERIAL=0)
    if(MSVC)
      target_compile_options(${target} PRIVATE /utf-8 /W4 /wd4100)
    endif()
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wno-unused-parameter)
  endif()
endfunction()

# libvterm is vendored (MIT, see libvterm/README.md) and built here as a
# shared library; ptx links against it rather than compiling it in.
add_subdirectory(libvterm)
if(WIN32)
  # libvterm has no __declspec(dllexport); let CMake generate the export table
  # without modifying the vendored sources.
  set_target_properties(vterm PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
endif()

# ---- Target -------------------------------------------------------
set(PTX_SHARED_SOURCES
  src/main.c
  src/shim.c
  src/ptx_draw.c
  src/strutil.c
  src/cell.c
  src/buffer.c
  src/terminal.c
  src/scp.c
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
  src/serial_common.c
)

if(WIN32)
  set(PTX_PLATFORM_SOURCES
    ms-windows/src/entry.c
    ms-windows/src/pty_conpty.c
    ms-windows/src/win32_compat.c
    ms-windows/src/serial_win32.c
  )
else()
  set(PTX_PLATFORM_SOURCES
    src/pty_posix.c
    src/io_posix.c
    src/platform_posix.c
    src/serial.c
  )
endif()

add_executable(ptx ${PTX_SHARED_SOURCES} ${PTX_PLATFORM_SOURCES})
target_include_directories(ptx PRIVATE src)
ptx_configure_target(ptx)

target_link_libraries(ptx PRIVATE
  ${PTX_SDL3}
  ${PTX_SDL3_TTF}
  vterm
  Threads::Threads
)

if(WIN32)
  # GUI subsystem: /SUBSYSTEM:WINDOWS; entry.c provides wWinMain.
  set_target_properties(ptx PROPERTIES WIN32_EXECUTABLE TRUE)
  target_link_libraries(ptx PRIVATE shell32 ole32)
else()
  # forkpty() lives in libutil on macOS/BSD.
  if(APPLE OR CMAKE_SYSTEM_NAME MATCHES "BSD")
    target_link_libraries(ptx PRIVATE util)
  endif()
endif()

install(TARGETS ptx RUNTIME DESTINATION bin)

# ---- Tests --------------------------------------------------------
# Widget model tests (adjustment / range / scrollbar) need no window: the
# toolkit scene and text types they touch are inert without an application.
enable_testing()

if(WIN32)
  set(PTX_TEST_PLATFORM_COMPAT ms-windows/src/win32_compat.c)
  set(PTX_TEST_PLATFORM_SESSION
    ms-windows/src/pty_conpty.c
    ms-windows/src/win32_compat.c
    ms-windows/src/serial_win32.c
    src/serial_common.c)
  set(PTX_TEST_SYSTEM_LIBS shell32 ole32)
else()
  set(PTX_TEST_PLATFORM_COMPAT src/platform_posix.c)
  set(PTX_TEST_PLATFORM_SESSION
    src/pty_posix.c
    src/io_posix.c
    src/platform_posix.c
    src/serial.c
    src/serial_common.c)
  set(PTX_TEST_SYSTEM_LIBS m)
  if(APPLE OR CMAKE_SYSTEM_NAME MATCHES "BSD")
    list(APPEND PTX_TEST_SYSTEM_LIBS util)
  endif()
endif()

add_executable(test_widgets
  tests/test_widgets.c
  src/adjustment.c
  src/orientable.c
  src/range.c
  src/scrollbar.c
  src/ptx_draw.c
  src/shim.c
  ${PTX_TEST_PLATFORM_COMPAT}
)
target_include_directories(test_widgets PRIVATE src)
ptx_configure_target(test_widgets)
target_link_libraries(test_widgets PRIVATE ${PTX_SDL3} ${PTX_SDL3_TTF} ${PTX_TEST_SYSTEM_LIBS})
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
  ${PTX_TEST_PLATFORM_COMPAT}
)
target_include_directories(test_scrollbar PRIVATE src)
ptx_configure_target(test_scrollbar)
target_link_libraries(test_scrollbar PRIVATE ${PTX_SDL3} ${PTX_SDL3_TTF} ${PTX_TEST_SYSTEM_LIBS})
add_test(NAME scrollbar COMMAND test_scrollbar)

add_executable(test_boxdraw
  tests/test_boxdraw.c
  src/boxdraw.c
  src/ptx_draw.c
  src/shim.c
  ${PTX_TEST_PLATFORM_COMPAT}
)
target_include_directories(test_boxdraw PRIVATE src)
ptx_configure_target(test_boxdraw)
target_link_libraries(test_boxdraw PRIVATE ${PTX_SDL3} ${PTX_SDL3_TTF} ${PTX_TEST_SYSTEM_LIBS})
add_test(NAME boxdraw COMMAND test_boxdraw)

if(WIN32)
  # git-config-format reader: grammar, errors, and typed [ptx]/[serial] keys.
  add_executable(test_config
    tests/test_config.c
    src/config.c
    src/serial_common.c
    src/shim.c
    ms-windows/src/serial_win32.c
    ms-windows/src/win32_compat.c
  )
  target_include_directories(test_config PRIVATE src)
  ptx_configure_target(test_config)
  target_link_libraries(test_config PRIVATE ${PTX_SDL3} ${PTX_SDL3_TTF} vterm ${PTX_TEST_SYSTEM_LIBS})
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

  add_executable(test_conpty
    tests/test_conpty.c
    src/terminal.c
    src/scp.c
    src/buffer.c
    src/cell.c
    src/adjustment.c
    src/orientable.c
    src/range.c
    src/ptx_draw.c
    src/shim.c
    ${PTX_TEST_PLATFORM_SESSION}
  )
  target_include_directories(test_conpty PRIVATE src)
  ptx_configure_target(test_conpty)
  target_link_libraries(test_conpty PRIVATE ${PTX_SDL3} ${PTX_SDL3_TTF}
    vterm Threads::Threads ${PTX_TEST_SYSTEM_LIBS})
  add_test(NAME conpty COMMAND test_conpty)
else()
  add_executable(test_config
    tests/test_config.c
    src/config.c
    src/serial.c
    src/serial_common.c
    src/pty_posix.c
    src/io_posix.c
    src/platform_posix.c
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
  target_include_directories(test_config PRIVATE src)
  ptx_configure_target(test_config)
  target_link_libraries(test_config PRIVATE ${PTX_SDL3} ${PTX_SDL3_TTF} vterm ${PTX_TEST_SYSTEM_LIBS})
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
endif()

if(NOT WIN32)
  # Serial backend: drives serial.c / the reader thread over a real PTY pair
  # (the same kind of node the QEMU test VM exposes). No window, no hardware.
  add_executable(test_serial
    tests/test_serial.c
    src/serial.c
    src/serial_common.c
    src/config.c
    src/pty_posix.c
    src/io_posix.c
    src/platform_posix.c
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
  ptx_configure_target(test_serial)
  target_link_libraries(test_serial PRIVATE ${PTX_SDL3} ${PTX_SDL3_TTF}
    vterm Threads::Threads ${PTX_TEST_SYSTEM_LIBS})
  add_test(NAME serial COMMAND test_serial)

  # End-to-end UART echo (not part of ctest: needs the QEMU guest). Builds the
  # same session as ptx --serial and checks typed text reaches the screen.
  add_executable(test_uart_echo
    tests/test_uart_echo.c
    src/serial.c
    src/serial_common.c
    src/config.c
    src/pty_posix.c
    src/io_posix.c
    src/platform_posix.c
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
  ptx_configure_target(test_uart_echo)
  target_link_libraries(test_uart_echo PRIVATE ${PTX_SDL3} ${PTX_SDL3_TTF}
    vterm Threads::Threads ${PTX_TEST_SYSTEM_LIBS})

  # Cursor-visibility (DECTCEM) and bare "CSI s" (SCP) regressions: a real PTY
  # pair feeds the reader thread, so the stream rewrite and the movecursor
  # callback are exercised the way ptx runs them. Needs no window.
  add_executable(test_cursor
    tests/test_cursor.c
    src/serial.c
    src/serial_common.c
    src/pty_posix.c
    src/io_posix.c
    src/platform_posix.c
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
  target_include_directories(test_cursor PRIVATE src)
  ptx_configure_target(test_cursor)
  target_link_libraries(test_cursor PRIVATE ${PTX_SDL3} ${PTX_SDL3_TTF}
    vterm Threads::Threads ${PTX_TEST_SYSTEM_LIBS})
  add_test(NAME cursor COMMAND test_cursor)
endif()

# Cursor blink: the phase must be clock-derived and drawing a frame must not be
# what re-arms the blink (the "cursor disappears while idle" deadlock). Renders
# the real render_terminal_cells() on a hidden window; needs no display.
add_executable(test_blink
  tests/test_blink.c
  src/render.c
  src/terminal.c
  src/scp.c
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
  ${PTX_TEST_PLATFORM_SESSION}
)
target_include_directories(test_blink PRIVATE src)
ptx_configure_target(test_blink)
target_link_libraries(test_blink PRIVATE ${PTX_SDL3} ${PTX_SDL3_TTF}
  vterm Threads::Threads ${PTX_TEST_SYSTEM_LIBS})
add_test(NAME blink COMMAND test_blink)

# Terminal-engine tests: UTF-8/box-glyph decoding through the vendored
# libvterm. Needs no window; this is the "stray b" regression test.
add_executable(test_utf8 tests/test_utf8.c)
target_link_libraries(test_utf8 PRIVATE vterm)
if(NOT MSVC)
  target_compile_options(test_utf8 PRIVATE -Wall -Wextra)
endif()
add_test(NAME utf8 COMMAND test_utf8)
