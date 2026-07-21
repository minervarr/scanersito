#!/usr/bin/env bash
# scanersito desktop build (Linux). Builds the CLI + server + tests, and the
# dual-display GUI (Wayland) when a slangc shader compiler is found.
#
# Dependencies (Arch: pacman / Debian: apt names in parens):
#   cmake g++ ninja                       — toolchain
#   wayland wayland-protocols libxkbcommon (libwayland-dev,
#   wayland-protocols, libxkbcommon-dev)  — GUI only
#   slangc — Slang shader compiler, GUI only: AUR shader-slang-bin
#   (installs to /opt/shader-slang-bin), a Vulkan SDK, or anything on PATH.
#
# Raspberry Pi (server only, no GUI): the script just skips the GUI when
# slangc is absent — nothing extra to install beyond the toolchain.
#   sudo apt install -y git cmake g++ ninja-build libudev-dev
#   git clone <repo> && cd scanersito
#   git submodule update --init --recursive
#   scripts/linux/build.sh
#
# Run the server on boot (systemd), backups on a USB stick:
#   build/linux/cli/scanersito --db /home/pi/shop.db serve \
#       --backup-dir /media/usb/backups
#
# Scanner permissions (GUI/CLI scan without root): install the udev rule
#   sudo cp scripts/linux/99-scanersito-scanner.rules /etc/udev/rules.d/
#   sudo udevadm control --reload && sudo udevadm trigger
set -e

root="$(cd "$(dirname "$0")/../.." && pwd)"
build="$root/build/linux"

# slangc autodetect: env override > AUR shader-slang-bin > Vulkan SDK > PATH.
slangc="${VCE_SLANGC:-}"
if [ -z "$slangc" ]; then
    for c in /opt/shader-slang-bin/bin/slangc \
             "${VULKAN_SDK:+$VULKAN_SDK/bin/slangc}" \
             "$(command -v slangc || true)"; do
        if [ -n "$c" ] && [ -x "$c" ]; then slangc="$c"; break; fi
    done
fi

extra=()
if [ -n "$slangc" ]; then
    extra+=("-DVCE_SLANGC=$slangc" "-DSCANERSITO_GUI=ON")
    echo "==> slangc: $slangc (GUI enabled)"
else
    echo "==> slangc not found — building without the GUI"
fi

cmake -S "$root" -B "$build" -DCMAKE_BUILD_TYPE=Release "${extra[@]}"
cmake --build "$build" -j"$(nproc)"

echo
echo "Done: $build/cli/scanersito"
echo "Test: $build/tests/scanersito_tests"
if [ -n "$slangc" ]; then
    echo "GUI:  $build/gui/scanersito_gui"
fi
