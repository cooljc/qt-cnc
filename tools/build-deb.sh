#!/usr/bin/env bash
# Builds a Release qt-cnc and packages it as a .deb in build-deb/.
#
#   tools/build-deb.sh
#   sudo apt install ./build-deb/qt-cnc_*.deb
#
# The package depends on the Qt libraries of the distribution it is built on,
# so build it on (or in a container of) the release you want to install it on.
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
build="$here/build-deb"
cmake -S "$here" -B "$build" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr -DQTCNC_BUILD_TESTS=OFF
cmake --build "$build" -j
(cd "$build" && cpack -G DEB)
ls "$build"/*.deb
