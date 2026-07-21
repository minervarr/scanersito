#!/usr/bin/env bash
# scanersito desktop build (Linux / Raspberry Pi). Builds the CLI + server
# (the GUI is Windows-only until the engine grows its Wayland backend).
#
# Raspberry Pi (Raspberry Pi OS Lite, 64-bit) — first time:
#   sudo apt install -y git cmake g++ ninja-build libudev-dev
#   git clone <repo> && cd scanersito
#   git submodule update --init --recursive
#   platform/linux/build.sh
#
# Run the server on boot (systemd), backups on a USB stick:
#   build/linux/cli/scanersito --db /home/pi/shop.db serve \
#       --backup-dir /media/usb/backups
#
# NOTE: this script has not yet been exercised on real hardware — the first
# Pi build is the test. Report errors verbatim.
set -e

root="$(cd "$(dirname "$0")/../.." && pwd)"
build="$root/build/linux"

cmake -S "$root" -B "$build" -DCMAKE_BUILD_TYPE=Release
cmake --build "$build" -j"$(nproc)"

echo
echo "Done: $build/cli/scanersito"
echo "Test: $build/tests/scanersito_tests"
