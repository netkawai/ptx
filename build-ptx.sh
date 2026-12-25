#!/bin/sh
# Convenience wrapper around the CMake build.
set -e
cd "$(dirname "$0")"
cmake -S . -B build
cmake --build build -j
if [ -d build/ptx.app ]; then
    echo "Built: build/ptx (macOS app bundle: build/ptx.app)"
else
    echo "Built: build/ptx"
fi
