# qt-cnc

A native Qt 6 / C++ controller for Grbl 1.1 and grblHAL CNC machines, ported from
[OpenBuilds CONTROL](https://github.com/OpenBuilds/OpenBuilds-CONTROL) (Node.js/Electron).

Phases 1 and 2 are done: a desktop G-code sender covering the core of OpenBuilds CONTROL,
plus its settings editor, macros, keyboard shortcuts, tool changes and wizards.

![qt-cnc running a job on the grblHAL simulator: G-code editor following the running line, 3D toolpath with the finished part in green, position readout, jog, overrides and spindle controls](docs/screenshot.png)

## Features

- **Connection** over USB/serial or network (raw TCP/"telnet", e.g. grblHAL Ethernet/WiFi boards).
  A controller that is already running is identified without being reset; only silent
  boards get Ctrl-X, then DTR + Ctrl-X.
- **Streaming** with Grbl's character-counting protocol, sized to the receive buffer the
  controller reports in `$I`. `$` system commands are sent one at a time, as Grbl requires.
- **Jobs**: open/drag-and-drop G-code, run, pause/resume (feed hold), stop. Stop holds
  first and resets only once the machine has stopped, so no "reset while in motion"
  alarm and position is kept. A controller error during a job holds the machine and asks
  whether to resume or stop. Progress, elapsed time and an estimate of time remaining.
- **3D toolpath view** (OpenGL): cuts, rapids, arcs in G17/G18/G19 (IJK and R), inch/mm,
  absolute/relative. The completed part is tracked from the real tool position,
  not just what the controller has buffered.
- **G-code editor** (dockable): line numbers, syntax highlighting (bad words underlined),
  find/replace, go to line, undo. The 3D preview updates as you type (or with Ctrl+Enter
  for files over 20,000 lines). Selected lines are highlighted in the 3D view. Run uses
  the edited text, whether or not it has been saved; File > New/Save/Save As write it to disk,
  and you are asked before unsaved edits would be lost. During a job the editor is
  read-only and follows the line the job has reached. Right-click > Run From Line starts
  the job part-way through.
- **Position (DRO)**: work and machine coordinates, zero/go-to-zero per axis,
  double-click to set a position, machine state, feed/spindle, pins and accessories.
- **Jog**: XY pad with diagonals, Z, A (shown when the machine has a 4th axis), step sizes
  0.1–100 mm, speed as a percentage of `$110`–`$113`, and continuous press-and-hold jogging
  that stays inside soft limits.
- **Overrides**: feed and spindle 10–200 %, rapid 25/50/100 %.
- **Spindle & coolant**: CW/CCW/Stop at a set speed (limited to `$30`), change the speed
  of a running spindle, flood and mist, with the actual speed and state shown. While a
  job is held, Stop uses Grbl's spindle-stop override (the spindle restarts when the job
  resumes); while a job runs, flood and mist use the real-time coolant toggles. At a tool
  change only Stop and coolant are available. Laser mode (`$32=1`) is noted.
- **Console** with command history, colour-coded output and full Grbl error/alarm texts
  (generated from OpenBuilds' `grblStrings.js`).
- **Alarm banner** with Unlock / Home / Reset.
- Dockable, rearrangeable panels; layout and connection settings are remembered.
- **Controller settings** (Tools menu): every `$` setting with a suitable editor
  (checkboxes for flags and axis masks, lists for choices, validated numbers), grouped and
  searchable, with descriptions. grblHAL describes its own settings (`$ES`, `$EG`, `$ESH`);
  for classic Grbl the descriptions come from OpenBuilds. Only changed values are written,
  one at a time, and read back. Backup/restore to a text file (OpenBuilds-compatible),
  OpenBuilds machine profiles, `$RST` resets, and a steps/mm calibration helper
  (calculated from the drive train or from a measured move).
- **Macros**: buttons that run a few lines of G-code, with colours, tooltips and keyboard
  shortcuts. A macro runs like a small job, so it stops on an error or alarm. Import and
  export use OpenBuilds' JSON format (its JavaScript macros are kept but can't run).
- **Keyboard shortcuts** (Tools > Keyboard Shortcuts), with OpenBuilds' defaults: arrow
  keys/PgUp/PgDn jog, held for continuous jogging (two keys jog diagonally) or one step
  per press; Space pauses/resumes, Esc stops, Home/End/Insert/Delete home, unlock, zero
  and go to zero. Jog keys stop the machine when released or when the window loses focus,
  and are ignored while typing.
- **Tool changes**: the file is sent up to each `M6`; the spindle and coolant are switched
  off and a prompt shows the tool (with its description from the CAM comments). Jog,
  probe Z and re-zero as needed; Continue returns to where the job stopped via a safe
  height, restarts the spindle and coolant, restores the feed and modal state and carries
  on. An `M6` before the first move is assumed to be the tool already fitted. Alternatively
  `M6` can be passed to a grblHAL controller or ignored (Machine > Tool Changes).
- **Start from line** (File menu): restarts a stopped job part-way through, restoring the
  modal state, spindle, coolant and feed the file had at that line, moving there via a
  safe height. It suggests the line the last unfinished job reached.
- **Probe** (Tools menu): OpenBuilds XYZ Probe Plus (including the automatic hole-centre
  mode that doesn't need the bit diameter), Z touch plate and custom XYZ probes; XYZ corner,
  X, Y or Z only, with work zero at any corner or the centre of the stock. The probe input
  is tested before moving.
- **Surfacing** (Tools menu): generates a flattening job like OpenBuilds' wizard (which
  is loaded and previewed like a file).
- **Job history** of the last 50 jobs.

Not yet ported (phase 3): firmware flashing, Interface/USB drive support, remote web
access; also OpenBuilds' servo/pen calibration and JavaScript macros.

## Building

Requires Qt ≥ 6.4 (Core, Gui, Widgets, Network, SerialPort, OpenGL, OpenGLWidgets,
Concurrent, Test) and CMake ≥ 3.21.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/qt-cnc [file.nc]
```

On Debian/Ubuntu, `sudo packaging/linux/install-build-deps.sh` installs everything needed
(the package names differ a little between releases).
On Linux, serial ports need membership of the `dialout` group.

Command line: `qt-cnc [--connect] [file]`. `--connect` connects with the last-used settings.

### Debian/Ubuntu package

```sh
tools/build-deb.sh                          # Release build + cpack, output in build-deb/
sudo apt install ./build-deb/qt-cnc_*.deb
```

The package installs the binary, a `qt-cnc.desktop` launcher (also offered for
`*.gcode` files) and the icon in the hicolor theme. Its Qt dependencies are taken from
the system it is built on, so build it on the Debian/Ubuntu release you will install it
on. `cmake --install build --prefix ~/.local` installs the same files without a package.

### Raspberry Pi OS package (cross-compiled)

```sh
tools/build-rpi.sh                  # 64-bit Pi OS (trixie): build-rpi-trixie-arm64/
tools/build-rpi.sh arm64 bookworm   # previous Pi OS release
tools/build-rpi.sh armhf            # 32-bit Pi OS, ARMv7 (Pi 2 and later)
```

Needs Docker. The script builds an image (`packaging/rpi/Dockerfile`) holding Debian's
cross compiler and the target's Qt packages, which are the ones Raspberry Pi OS uses,
then cross-compiles with `packaging/rpi/toolchain.cmake` and runs cpack. Copy the
`.deb` to the Pi and install it with `sudo apt install ./qt-cnc_*.deb`, which pulls in
the Qt libraries. Pi 1 and Zero (ARMv6) are not supported.

### Automated builds (GitHub Actions)

`.github/workflows/packages.yml` builds, tests and packages qt-cnc on every push (any branch)
and every pull request:

| Package | Built on |
|---|---|
| `qt-cnc_<version>_ubuntu24.04_amd64.deb` | Ubuntu 24.04 |
| `qt-cnc_<version>_debian13_amd64.deb`, `..._debian12_amd64.deb` | Debian 13 (trixie), 12 (bookworm) |
| `qt-cnc_<version>_pios-trixie_arm64.deb`, `..._armhf.deb` | Raspberry Pi OS trixie, 64- and 32-bit |
| `qt-cnc_<version>_pios-bookworm_arm64.deb`, `..._armhf.deb` | Raspberry Pi OS bookworm, 64- and 32-bit |

The packages are attached to each run (Actions tab > the run > Artifacts). To publish a
release, set `VERSION` in `CMakeLists.txt`, commit, then push a matching tag:

```sh
git tag v0.3.0 && git push origin v0.3.0
```

The workflow checks the tag matches `VERSION` and creates a GitHub release with all the
packages attached.

The icon source is `packaging/icons/qt-cnc.svg`; after editing it, run
`tools/gen_icons.sh` (needs Inkscape) to re-render the PNGs.

## Testing

```sh
# Unit tests (status reports, G-code/arc parsing, job preparation)
./build/tst_parsers

# Integration tests against the real grblHAL firmware running in its simulator:
export GRBLHAL_SIM=$(tools/sim.sh --build-only)   # clones and builds it into .sim/ the first time
ctest --test-dir build --output-on-failure
```

The simulator tests cover detection, manual commands and work offsets, streaming a
400-line job without overflowing the buffer, errors during a job (including on the last
line), pause/resume, stop without alarm (also straight after resuming), dwells, continuous
and incremental jogging (including a quick tap), overrides, over-long commands,
disconnecting mid-jog, reconnecting to a moving machine without resetting it, querying
settings descriptions, a failed probe stopping its program, pausing at a tool change and
returning to the right place afterwards (with Z re-zeroed), and starting from a line.
`tst_keyjog` drives keyboard jogging against the simulator (hold, release, diagonals,
focus loss, typing), and `tst_spindle` the spindle and coolant panel. `tst_editor` covers the G-code editor. `tst_planner` covers modal-state scanning, M6 detection, resume
preambles, settings descriptions, probe and surfacing G-code, and the macro format.

To try the app without a machine, run `tools/sim.sh 2323`, then in qt-cnc choose
**Network (Telnet)** and connect to `127.0.0.1:2323`. `samples/toolchange.nc` has two
tools for trying tool changes. (The simulator's probe input never triggers, so probing
ends with a probe-fail alarm there.)

## Layout

| Path | |
|---|---|
| `src/grblcontroller.*` | Connection, protocol, streaming, jobs, jog, overrides, queries (no UI) |
| `src/jobrunner.*` | Runs files in sections around tool changes, and short programs (macros, probing) |
| `src/jobplanner.*` | Modal state, M6 detection, tool-change and start-from-line preambles |
| `src/settingsmodel.*`, `src/settingsdata.*` | Setting descriptions (`$ES`/`$ESH`, or OpenBuilds' table via `tools/gen_settingsdata.js`) |
| `src/probeprograms.*`, `src/surfacing.*` | Probe and surfacing G-code |
| `src/statusreport.*` | `<...>` status report parser |
| `src/gcodejob.*` | Comment stripping, job lines → source line mapping |
| `src/gcodeparser.*` | G-code → toolpath segments for the viewer |
| `src/grblstrings.*` | Error/alarm texts (generated by `tools/gen_grblstrings.sh`) |
| `src/toolpathview.*` | OpenGL toolpath view |
| `src/mainwindow.*`, `src/*widget.*`, `src/*dialog*.*`, `src/macros.*`, `src/shortcuts.*` | UI |
| `tests/` | Qt Test unit and simulator integration tests |
| `packaging/` | Icon and Linux `.desktop` file |

## Licence

Derived from OpenBuilds CONTROL, so distributed under the same terms. OpenBuilds'
`LICENSE` file is the GNU GPL v3 (copied here as `LICENSE`), while its `package.json`
declares AGPL-3.0; if you distribute this, treat it as AGPL-3.0 to be safe (the AGPL's
extra obligation only matters when offering the software over a network).
