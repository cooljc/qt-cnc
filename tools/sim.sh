#!/usr/bin/env bash
# Builds (once) and runs the grblHAL simulator as a TCP "telnet" controller,
# so qt-cnc can connect to it via Network (Telnet) -> 127.0.0.1:<port>.
#
#   tools/sim.sh [port]          (default port 23)
#   tools/sim.sh --build-only    just clone/build it (prints the binary path)
#
# Override the location with SIM_DIR=/path/to/Simulator.
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
SIM_DIR="${SIM_DIR:-$here/.sim/Simulator}"
BUILD_ONLY=0
if [[ "${1:-}" == "--build-only" ]]; then BUILD_ONLY=1; shift; fi
PORT="${1:-23}"

if [[ ! -x "$SIM_DIR/build/grblHAL_sim" ]]; then
    if [[ ! -d "$SIM_DIR" ]]; then
        mkdir -p "$(dirname "$SIM_DIR")"
        git clone --depth 1 --recurse-submodules https://github.com/grblHAL/Simulator.git "$SIM_DIR"
    fi
    # GCC 15 defaults to C23, whose <math.h> declares powr(); that clashes with
    # grblHAL's own powr macro, so build as C11.
    cmake -S "$SIM_DIR" -B "$SIM_DIR/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_FLAGS="-std=gnu11"
    cmake --build "$SIM_DIR/build" -j
fi

if (( BUILD_ONLY )); then
    echo "$SIM_DIR/build/grblHAL_sim"
    exit 0
fi

run_dir="$here/.sim/run"
mkdir -p "$run_dir"
cd "$run_dir" # the simulator keeps its settings in EEPROM.DAT here
echo "grblHAL simulator listening on 127.0.0.1:$PORT (Ctrl-C to stop)"
exec "$SIM_DIR/build/grblHAL_sim" -n -p "$PORT" -s /dev/null -b /dev/null
