#!/bin/sh
# Installs what is needed to build, test and package qt-cnc on Debian or
# Ubuntu (Qt 6.2 or later: Ubuntu 22.04+, Debian 12+). Run as root.
#
#   sudo packaging/linux/install-build-deps.sh
set -eu
export DEBIAN_FRONTEND=noninteractive
apt-get update
have() { apt-cache show "$1" >/dev/null 2>&1; }

pkgs="cmake ninja-build g++ dpkg-dev file qt6-base-dev qt6-base-dev-tools libgl-dev"
# Package names differ between releases.
if have qt6-serialport-dev; then pkgs="$pkgs qt6-serialport-dev"; else pkgs="$pkgs libqt6serialport6-dev"; fi
if have libqt6opengl6-dev; then pkgs="$pkgs libqt6opengl6-dev"; fi # split out of qt6-base-dev before Qt 6.6

# shellcheck disable=SC2086
apt-get install -y --no-install-recommends $pkgs
