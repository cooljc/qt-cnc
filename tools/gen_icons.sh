#!/usr/bin/env bash
# Renders packaging/icons/qt-cnc.svg to the PNG sizes used by the app (window
# icon) and the Linux package (hicolor theme). The PNGs are committed, so
# building does not need Inkscape; rerun this after editing the SVG.
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
svg="$here/packaging/icons/qt-cnc.svg"
for s in 16 24 32 48 64 128 256 512; do
    inkscape "$svg" --export-type=png --export-width=$s --export-height=$s \
        --export-filename="$here/packaging/icons/qt-cnc-$s.png" >/dev/null 2>&1
done
echo "Rendered icons into packaging/icons/"
