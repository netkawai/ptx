cmake_minimum_required(VERSION 3.16)

# ptx targets macOS 11.0+ when built on/for macOS. Preserve an explicit
# -DCMAKE_OSX_DEPLOYMENT_TARGET=... from the caller.
if(CMAKE_HOST_APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
  set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version" FORCE)
endif()

project(ptx VERSION 0.1.0 LANGUAGES C)

if(APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
  set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version" FORCE)
endif()

set(PTX_APP_ID "com.netkawai.ptx")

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
endif()

# Text backend selection:
#   auto         -> coretext on macOS, dwrite on Windows, stb_truetype on Linux
#   coretext     -> native macOS CoreText/CoreGraphics/CoreFoundation (no SDL3_ttf)
#   dwrite       -> native Windows DirectWrite (no SDL3_ttf)
#   stb_truetype -> vendored public-domain stb_truetype header (no SDL3_ttf)
#   sdl3_ttf     -> SDL3_ttf (optional fallback on every platform)
set(PTX_TEXT_BACKEND "auto" CACHE STRING
    "Text backend: auto, coretext, dwrite, sdl3_ttf, or stb_truetype")
set_property(CACHE PTX_TEXT_BACKEND PROPERTY STRINGS
  auto coretext dwrite sdl3_ttf stb_truetype)

if(PTX_TEXT_BACKEND STREQUAL "auto")
  if(APPLE)
    set(PTX_TEXT_BACKEND_RESOLVED "coretext")
  elseif(WIN32)
    set(PTX_TEXT_BACKEND_RESOLVED "dwrite")
  else()
    set(PTX_TEXT_BACKEND_RESOLVED "stb_truetype")
  endif()
else()
  set(PTX_TEXT_BACKEND_RESOLVED "${PTX_TEXT_BACKEND}")
endif()
if(PTX_TEXT_BACKEND_RESOLVED STREQUAL "coretext" AND NOT APPLE)
  message(FATAL_ERROR "PTX_TEXT_BACKEND=coretext is only supported on macOS")
endif()
if(PTX_TEXT_BACKEND_RESOLVED STREQUAL "dwrite" AND NOT WIN32)
  message(FATAL_ERROR "PTX_TEXT_BACKEND=dwrite is only supported on Windows")
endif()
if(NOT PTX_TEXT_BACKEND_RESOLVED MATCHES "^(coretext|dwrite|sdl3_ttf|stb_truetype)$")
  message(FATAL_ERROR "Unsupported PTX_TEXT_BACKEND: ${PTX_TEXT_BACKEND}")
endif()
message(STATUS "ptx text backend: ${PTX_TEXT_BACKEND_RESOLVED}")

if(PTX_TEXT_BACKEND_RESOLVED STREQUAL "stb_truetype")
  add_library(ptx_stb_truetype_headers INTERFACE)
  target_include_directories(ptx_stb_truetype_headers INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb")
endif()

if(WIN32)
  # Dependencies come from the repo-local vcpkg manifest via
  # CMAKE_TOOLCHAIN_FILE (see ms-windows/build-system.md).
  find_package(SDL3 CONFIG REQUIRED)
  set(PTX_SDL3 SDL3::SDL3)
  if(PTX_TEXT_BACKEND_RESOLVED STREQUAL "dwrite")
    set(PTX_TEXT_SOURCES ms-windows/src/text_dwrite.c)
    set(PTX_TEXT_LIBS dwrite)
  elseif(PTX_TEXT_BACKEND_RESOLVED STREQUAL "stb_truetype")
    set(PTX_TEXT_SOURCES src/text_stbtt.c)
    set(PTX_TEXT_LIBS ptx_stb_truetype_headers)
  else()
    find_package(SDL3_ttf CONFIG REQUIRED)
    set(PTX_TEXT_SOURCES src/text_sdlttf.c)
    set(PTX_TEXT_LIBS SDL3_ttf::SDL3_ttf)
  endif()
else()
  find_package(PkgConfig REQUIRED)
  find_package(SDL3 CONFIG QUIET)
  if(SDL3_FOUND)
    set(PTX_SDL3 SDL3::SDL3)
  else()
    pkg_check_modules(SDL3 REQUIRED IMPORTED_TARGET sdl3)
    set(PTX_SDL3 PkgConfig::SDL3)
  endif()

  if(PTX_TEXT_BACKEND_RESOLVED STREQUAL "coretext")
    find_library(CORETEXT_FRAMEWORK CoreText)
    find_library(COREGRAPHICS_FRAMEWORK CoreGraphics)
    find_library(COREFOUNDATION_FRAMEWORK CoreFoundation)
    if(NOT CORETEXT_FRAMEWORK OR NOT COREGRAPHICS_FRAMEWORK OR
       NOT COREFOUNDATION_FRAMEWORK)
      message(FATAL_ERROR
        "CoreText/CoreGraphics/CoreFoundation frameworks are required")
    endif()
    set(PTX_TEXT_SOURCES macos/src/text_coretext.c)
    set(PTX_TEXT_LIBS
      ${CORETEXT_FRAMEWORK}
      ${COREGRAPHICS_FRAMEWORK}
      ${COREFOUNDATION_FRAMEWORK})
  elseif(PTX_TEXT_BACKEND_RESOLVED STREQUAL "stb_truetype")
    set(PTX_TEXT_SOURCES src/text_stbtt.c)
    set(PTX_TEXT_LIBS ptx_stb_truetype_headers)
  else()
    find_package(SDL3_ttf CONFIG QUIET)
    if(SDL3_ttf_FOUND)
      set(PTX_TEXT_LIBS SDL3_ttf::SDL3_ttf)
    else()
      pkg_check_modules(SDL3_TTF REQUIRED IMPORTED_TARGET sdl3-ttf)
      set(PTX_TEXT_LIBS PkgConfig::SDL3_TTF)
    endif()
    set(PTX_TEXT_SOURCES src/text_sdlttf.c)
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
      NOMINMAX)
    if(MSVC)
      target_compile_options(${target} PRIVATE /utf-8 /W4 /wd4100)
    endif()
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wno-unused-parameter)
  endif()
  if(PTX_TEXT_BACKEND_RESOLVED STREQUAL "coretext")
    target_compile_definitions(${target} PRIVATE PTX_TEXT_BACKEND_CORETEXT=1)
  elseif(PTX_TEXT_BACKEND_RESOLVED STREQUAL "dwrite")
    target_compile_definitions(${target} PRIVATE PTX_TEXT_BACKEND_DWRITE=1)
  elseif(PTX_TEXT_BACKEND_RESOLVED STREQUAL "stb_truetype")
    target_compile_definitions(${target} PRIVATE
      PTX_TEXT_BACKEND_STB_TRUETYPE=1)
  else()
    target_compile_definitions(${target} PRIVATE PTX_TEXT_BACKEND_SDL3_TTF=1)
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
  src/title.c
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

add_executable(ptx ${PTX_SHARED_SOURCES} ${PTX_PLATFORM_SOURCES} ${PTX_TEXT_SOURCES})
target_include_directories(ptx PRIVATE src)
ptx_configure_target(ptx)

target_link_libraries(ptx PRIVATE
  ${PTX_SDL3}
  ${PTX_TEXT_LIBS}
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
  # stb_truetype uses libm for glyph rasterization.
  if(PTX_TEXT_BACKEND_RESOLVED STREQUAL "stb_truetype")
    target_link_libraries(ptx PRIVATE m)
  endif()
endif()

if(APPLE)
  # Build a standard macOS application bundle alongside the plain build/ptx
  # binary used by scripts and tests:
  #   build/ptx.app/Contents/Info.plist  (CFBundleIdentifier com.netkawai.ptx)
  #   build/ptx.app/Contents/MacOS/ptx
  if(CMAKE_OSX_DEPLOYMENT_TARGET)
    set(PTX_MACOS_MIN_VERSION "${CMAKE_OSX_DEPLOYMENT_TARGET}")
  else()
    set(PTX_MACOS_MIN_VERSION "11.0")
  endif()
  configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/macos/Info.plist.in"
    "${CMAKE_CURRENT_BINARY_DIR}/Info.plist"
    @ONLY)
  set(PTX_APP_BUNDLE "${CMAKE_CURRENT_BINARY_DIR}/ptx.app")
  add_custom_target(ptx_bundle ALL
    DEPENDS ptx
    COMMAND ${CMAKE_COMMAND} -E rm -rf "${PTX_APP_BUNDLE}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${PTX_APP_BUNDLE}/Contents/MacOS"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${PTX_APP_BUNDLE}/Contents/Resources"
    COMMAND ${CMAKE_COMMAND} -E copy
      "$<TARGET_FILE:ptx>" "${PTX_APP_BUNDLE}/Contents/MacOS/ptx"
    COMMAND ${CMAKE_COMMAND} -E copy
      "${CMAKE_CURRENT_BINARY_DIR}/Info.plist"
      "${PTX_APP_BUNDLE}/Contents/Info.plist"
    COMMENT "Creating ptx.app bundle"
    VERBATIM)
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
  ${PTX_TEXT_SOURCES}
  ${PTX_TEST_PLATFORM_COMPAT}
)
target_include_directories(test_widgets PRIVATE src)
ptx_configure_target(test_widgets)
target_link_libraries(test_widgets PRIVATE ${PTX_SDL3} ${PTX_TEXT_LIBS} ${PTX_TEST_SYSTEM_LIBS})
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
  ${PTX_TEXT_SOURCES}
  ${PTX_TEST_PLATFORM_COMPAT}
)
target_include_directories(test_scrollbar PRIVATE src)
ptx_configure_target(test_scrollbar)
target_link_libraries(test_scrollbar PRIVATE ${PTX_SDL3} ${PTX_TEXT_LIBS} ${PTX_TEST_SYSTEM_LIBS})
add_test(NAME scrollbar COMMAND test_scrollbar)

add_executable(test_boxdraw
  tests/test_boxdraw.c
  src/boxdraw.c
  src/ptx_draw.c
  src/shim.c
  ${PTX_TEXT_SOURCES}
  ${PTX_TEST_PLATFORM_COMPAT}
)
target_include_directories(test_boxdraw PRIVATE src)
ptx_configure_target(test_boxdraw)
target_link_libraries(test_boxdraw PRIVATE ${PTX_SDL3} ${PTX_TEXT_LIBS} ${PTX_TEST_SYSTEM_LIBS})
add_test(NAME boxdraw COMMAND test_boxdraw)

add_executable(test_text
  tests/test_text.c
  src/ptx_draw.c
  src/shim.c
  ${PTX_TEXT_SOURCES}
  ${PTX_TEST_PLATFORM_COMPAT}
)
target_include_directories(test_text PRIVATE src)
ptx_configure_target(test_text)
target_link_libraries(test_text PRIVATE ${PTX_SDL3} ${PTX_TEXT_LIBS} ${PTX_TEST_SYSTEM_LIBS})
add_test(NAME text COMMAND test_text)

add_executable(test_title
  tests/test_title.c
  src/title.c
  src/ptx_draw.c
  src/shim.c
  ${PTX_TEXT_SOURCES}
  ${PTX_TEST_PLATFORM_COMPAT}
)
target_include_directories(test_title PRIVATE src)
ptx_configure_target(test_title)
target_link_libraries(test_title PRIVATE ${PTX_SDL3} ${PTX_TEXT_LIBS} vterm ${PTX_TEST_SYSTEM_LIBS})
add_test(NAME title COMMAND test_title)

add_executable(test_buffer
  tests/test_buffer.c
  src/buffer.c
  src/cell.c
  src/adjustment.c
  src/orientable.c
  src/range.c
  src/ptx_draw.c
  src/shim.c
  ${PTX_TEXT_SOURCES}
  ${PTX_TEST_PLATFORM_COMPAT}
)
target_include_directories(test_buffer PRIVATE src)
ptx_configure_target(test_buffer)
target_link_libraries(test_buffer PRIVATE ${PTX_SDL3} ${PTX_TEXT_LIBS} vterm ${PTX_TEST_SYSTEM_LIBS})
add_test(NAME buffer COMMAND test_buffer)

if(WIN32)
  # git-config-format reader: grammar, errors, and typed [ptx]/[serial] keys.
  add_executable(test_config
    tests/test_config.c
    src/config.c
    src/serial_common.c
    src/shim.c
    ${PTX_TEXT_SOURCES}
    ms-windows/src/win32_compat.c
  )
  target_include_directories(test_config PRIVATE src)
  ptx_configure_target(test_config)
  target_link_libraries(test_config PRIVATE ${PTX_SDL3} ${PTX_TEXT_LIBS} vterm ${PTX_TEST_SYSTEM_LIBS})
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
    ${PTX_TEXT_SOURCES}
    ${PTX_TEST_PLATFORM_SESSION}
  )
  target_include_directories(test_conpty PRIVATE src)
  ptx_configure_target(test_conpty)
  target_link_libraries(test_conpty PRIVATE ${PTX_SDL3} ${PTX_TEXT_LIBS}
    vterm Threads::Threads ${PTX_TEST_SYSTEM_LIBS})
  add_test(NAME conpty COMMAND test_conpty)

  # Windows serial backend over the virtual COM pair (COM4 <-> COM3 by
  # default). Skips cleanly when the ports are not present.
  add_executable(test_serial_win32
    tests/test_serial_win32.c
    src/terminal.c
    src/scp.c
    src/buffer.c
    src/cell.c
    src/adjustment.c
    src/orientable.c
    src/range.c
    src/ptx_draw.c
    src/shim.c
    ${PTX_TEXT_SOURCES}
    ${PTX_TEST_PLATFORM_SESSION}
  )
  target_include_directories(test_serial_win32 PRIVATE src)
  ptx_configure_target(test_serial_win32)
  target_link_libraries(test_serial_win32 PRIVATE ${PTX_SDL3} ${PTX_TEXT_LIBS}
    vterm Threads::Threads ${PTX_TEST_SYSTEM_LIBS})
  add_test(NAME serial_win32 COMMAND test_serial_win32)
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
    ${PTX_TEXT_SOURCES}
  )
  target_include_directories(test_config PRIVATE src)
  ptx_configure_target(test_config)
  target_link_libraries(test_config PRIVATE ${PTX_SDL3} ${PTX_TEXT_LIBS} vterm ${PTX_TEST_SYSTEM_LIBS})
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
    ${PTX_TEXT_SOURCES}
  )
  target_include_directories(test_serial PRIVATE src)
  ptx_configure_target(test_serial)
  target_link_libraries(test_serial PRIVATE ${PTX_SDL3} ${PTX_TEXT_LIBS}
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
    ${PTX_TEXT_SOURCES}
  )
  target_include_directories(test_uart_echo PRIVATE src)
  ptx_configure_target(test_uart_echo)
  target_link_libraries(test_uart_echo PRIVATE ${PTX_SDL3} ${PTX_TEXT_LIBS}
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
    ${PTX_TEXT_SOURCES}
  )
  target_include_directories(test_cursor PRIVATE src)
  ptx_configure_target(test_cursor)
  target_link_libraries(test_cursor PRIVATE ${PTX_SDL3} ${PTX_TEXT_LIBS}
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
  ${PTX_TEXT_SOURCES}
  ${PTX_TEST_PLATFORM_SESSION}
)
target_include_directories(test_blink PRIVATE src)
ptx_configure_target(test_blink)
target_link_libraries(test_blink PRIVATE ${PTX_SDL3} ${PTX_TEXT_LIBS}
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
