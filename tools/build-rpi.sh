#!/usr/bin/env bash
# Cross-compiles qt-cnc for Raspberry Pi OS and packages it as a .deb, using
# a Docker image with Debian's cross compiler and target Qt libraries.
#
#   tools/build-rpi.sh [arm64|armhf] [trixie|bookworm]
#
# Defaults: arm64 (64-bit Pi OS, Pi 3/4/5/Zero 2) on trixie (current Pi OS).
# Use bookworm for the previous Pi OS release. The armhf build targets
# ARMv7 (Pi 2 and later running 32-bit Pi OS); it won't run on Pi 1/Zero.
#
# Output: build-rpi-<dist>-<arch>/qt-cnc_<version>_<arch>.deb
# Install on the Pi with: sudo apt install ./qt-cnc_<version>_<arch>.deb
set -euo pipefail
arch="${1:-arm64}"
dist="${2:-trixie}"
case "$arch" in
    arm64) triplet=aarch64-linux-gnu ;;
    armhf) triplet=arm-linux-gnueabihf ;;
    *) echo "unknown arch '$arch' (arm64 or armhf)" >&2; exit 1 ;;
esac
case "$dist" in trixie|bookworm) ;; *) echo "unknown dist '$dist' (trixie or bookworm)" >&2; exit 1 ;; esac

here="$(cd "$(dirname "$0")/.." && pwd)"
image="qtcnc-rpi-$dist-$arch"
build="build-rpi-$dist-$arch"

docker build -t "$image" --build-arg DIST="$dist" --build-arg ARCH="$arch" \
    --build-arg TRIPLET="$triplet" "$here/packaging/rpi"

docker run --rm -u "$(id -u):$(id -g)" -e RPI_TRIPLET="$triplet" \
    -v "$here:/src" -w /src "$image" bash -ec "
    cmake -S . -B $build -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE=packaging/rpi/toolchain.cmake \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
        -DQTCNC_BUILD_TESTS=OFF -DCPACK_DEBIAN_PACKAGE_ARCHITECTURE=$arch
    cmake --build $build
    cd $build && rm -f *.deb && cpack -G DEB"
ls "$here/$build"/*.deb
