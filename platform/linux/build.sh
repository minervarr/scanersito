#!/bin/sh
# scanersito desktop build (Linux). Requires cmake >= 3.24 and a C++17
# compiler; libusb is fetched on first configure. The scanner needs no
# Zadig/libusbK dance on Linux — libusb talks to the device directly.
set -e

root="$(cd "$(dirname "$0")/../.." && pwd)"
build="$root/build/linux"

cmake -S "$root" -B "$build" -DCMAKE_BUILD_TYPE=Release
cmake --build "$build" -j"$(nproc)"

echo
echo "Done: $build/cli/scanersito"
