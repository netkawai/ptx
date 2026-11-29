#!/bin/sh
#
# Parked: repair absolute dylib install names (macOS).
#
# ptx used to link against a libvterm from a non-default prefix (e.g.
# ~/.local/lib). Some builds recorded an install name like
# /usr/local/lib/libvterm.0.dylib, which dyld resolves directly — rpath
# does not help — so the binary failed at launch.
#
# libvterm is now vendored and built inside this repo as a shared library
# (see libvterm/README.md), so the install name points into the build tree
# and this step is no longer wired into CMakeLists.txt. The script is kept
# for anyone who reintroduces an external libvterm; re-add the POST_BUILD
# command documented in docs/sessions/memory/2026-11-16-vendor-libvterm-as-shared-lib.md
# if that happens.
#
# Usage: fix-macos-install-names.sh <binary>
#        (VTERM_LIBRARY_DIRS may list additional directories to check)
#
set -eu

bin=${1:?usage: fix-macos-install-names.sh <binary>}

if [ "$(uname -s)" != Darwin ]; then
    echo "fix-macos-install-names: not macOS, nothing to do" >&2
    exit 0
fi

for dylib in $(otool -L "$bin" | awk 'NR > 1 { print $1 }'); do
    case $dylib in
        /usr/local/lib/*|/opt/homebrew/lib/*)
            name=$(basename "$dylib")
            for dir in ${VTERM_LIBRARY_DIRS:-}; do
                if [ -f "$dir/$name" ]; then
                    echo "repairing $name -> $dir/$name" >&2
                    install_name_tool -change "$dylib" "$dir/$name" "$bin"
                    break
                fi
            done
            ;;
    esac
done
