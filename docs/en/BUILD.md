# Building and validating Flare

[Index](INDEX.md) · [Canonical Russian](../ru/BUILD.md) · [Use](USER-GUIDE.md) · [Development](DEVELOPMENT.md)

With `BUILD_TESTING` enabled, install Qt Test. The `timezone_sessions` test checks zone and daylight saving changes in the simulator. The `--smoke --capture` output includes `.zone.png` and `.zone-narrow.png` views of manual and follow modes.

Git, CMake3.21+, C/C++20, Qt6.5+ Quick/Controls/Dialogs, SerialPort, Bluetooth, Widgets,
ShaderTools and Linux QtDBus development modules are required. Use one matching Qt/compiler/
architecture kit, never Qt MinGW with MSVC. CI config uses Qt6.10.2 on Linux/macOS/Windows;
local validation is Windows Qt6.12 MinGW15.1, not proof of every OS/physical transport.
Python3.11+/Pillow must be installed before configure: SDK always generates factory assets.
SVG conversion additionally needs CairoSVG/system Cairo. Lua is bundled. Launch Studio from
the intended Python environment because its compiler subprocess selects Python on PATH.

From Flare root after inspecting git/submodule status:

```sh
git submodule update --init --recursive
python -m pip install Pillow
cmake -S . -B build/docs-flare -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH=/path/to/Qt/kit
cmake --build build/docs-flare --config Debug --parallel 2
ctest --test-dir build/docs-flare -C Debug --output-on-failure
```

Replace the kit path or omit it for system Qt. Windows Developer PowerShell/MSVC executable:
build/docs-flare/Debug/flint_flare.exe; Windows Ninja/MinGW: build/docs-flare/flint_flare.exe; Linux: build/docs-flare/flint_flare; macOS single-config: build/docs-flare/flint_flare.app/Contents/MacOS/flint_flare.
Use `-G Ninja` on first configure and keep one generator per build tree. Run the app and all tests.

Use the SDK pinned in `platform/` (contract `0x20261115`, FLM3). To clear a stale override,
pass `-DFLINT_PLATFORM_DIR=<Flare checkout>/platform`. Flare also checks the device profile
during the Companion handshake. Update Flare and the firmware together so both use `flint_spark`.

Generated registries/factory/examples live under build/.../platform/generated, not source snapshots.

### Compare the Spark factory packages

CMake generates 14 packages for this SDK revision, including `calendar.ignit` (Events). Flare embeds them under `:/factory`. To compare with an independent OS build, use the same SDK commit in both checkouts. From the Flare root, replace `../flint_os/build/events` with the actual firmware build directory.

```sh
python platform/tools/compare_factory.py ../flint_os/build/events/generated/sdk/factory build/docs-flare/platform/generated/factory
```

Expect `matched=14 errors=0`. This checks package integrity, names and bytes. The `preview_hub` test checks which factory screens can open in Ignite Hub. Use `preview_navigation` for gestures and settings, `preview_application_api` for input, generation changes and frame transfers, and `preview_diagnostics` for device snapshots. Run `preview_world_clock`, `preview_device_info` and `preview_notes` to check the three apps independently. The `preview_metrics` suite checks frame timings and pixel counts on the host. Each suite has its own 15-second timeout. Run all Preview suites with `ctest --test-dir build -R '^preview_' --output-on-failure`.

## Linux Bluetooth and Flare UI tests

With `BUILD_TESTING=ON`, install `dbus-daemon` and Qt Test. The UI test uses `/dev/ptmx` for a pseudo-terminal. To run the focused tests
without a watch or Bluetooth adapter, use the project root.

```sh
cmake --build build/docs-flare --target bluez_discovery_tests bluez_ui_tests --parallel 1
ctest --test-dir build/docs-flare -R '^bluez_(discovery|pairing|gatt|ui|ui_animated)$' --parallel 1 --output-on-failure
```

Each test launches a private D-Bus daemon. A test service delays, rejects
and reorders replies to exercise device selection, cancellation, rapid
rescans, disconnect and session cleanup. The pairing test checks numeric
comparison, sender and device validation, rejection and late replies.
The GATT test exercises delayed connection and service discovery, indication
subscription, acknowledged writes, cancellation and rapid reconnection.

`bluez_ui_animated` runs the Flare window with animations enabled and
`bluez_ui` repeats the same flow with animations disabled. Both use Qt Quick
software rendering and isolated preferences. Qt Test clicks Connect as soon
as the window is exposed. Use `ctest -V` to see window startup, click times,
the first frame, the end of the page transition and the longest GUI timer gap.
The test checks the rendered position of the page before clicking Scan Bluetooth.
The 1.5-second limit detects stalls under load. It is not a frame rate target.

The test delays USB enumeration and BlueZ replies while checking GUI timer
delivery and frame swaps. The port list contains only a pseudo-terminal.
The pinned SDK Core processes the `hello` and `info` frames. GPU effects,
radio behavior, USB hardware and watch interoperability require separate checks.

### Optional GPU check on Linux

Run this on a local X11 or XWayland display with accelerated Mesa GLX and
a Qt offscreen plugin built with GLX support. The GPU test is off by default.

```sh
cmake -S . -B build/docs-flare -DBUILD_TESTING=ON -DFLINT_BLUEZ_GPU_TEST=ON
cmake --build build/docs-flare --target bluez_ui_tests --parallel 1
ctest --test-dir build/docs-flare -R '^bluez_ui_gpu$' --parallel 1 -V
```

Qt Quick renders offscreen using OpenGL. The test checks the current render
context with `GLX_MESA_query_renderer` and fails if acceleration cannot be
confirmed, including when Mesa selects llvmpipe. It verifies that the Overview
shader clock advances during a delayed scan and that watch details and Hub
cards load when visited. Bluetooth remains on a private D-Bus.

For GUI timer intervals of 80 ms or more, the log records the last action,
elapsed time, GUI thread CPU time and involuntary context switches. The
last action gives context for investigation. A timer interval can include
scheduling delays, rendering and work in the test process. It does not
measure the duration of a Bluetooth call or the physical display latency.

## Offline/UI and apps

With testing enabled, Qt Quick Test provides `usb_port_picker`. It checks
refresh, selection, port removal and replacement without device access.
Build the `usb_port_tests` target and run `ctest -R '^usb_port_picker$'`
from the build directory.

The checks advance on simulator signals and rendered frames. `desktop_offline` verifies seven pages at widths of 1320 and 540 pixels, then checks the offset and UTC confirmation after reconnecting. The scenario deadlines are 15 seconds for `desktop_offline` and 20 seconds for `background_service_ui`, including any capture writes. On timeout, check the reported `phase`. During page navigation, `page` 1–7 covers the wide window and 8–14 the narrow window. The `zoneStep` field identifies the current time zone check.

desktop_offline runs QML with a disposable simulator and skips port enumeration.
On Linux, run `companion_tests --simulator-only` and `preview_input_tests --simulator-only`
from the build directory to skip pseudo-terminal and unavailable Bluetooth bus scenarios.
The default CTest run still includes them. For capture
set QT_QPA_PLATFORM=offscreen and QT_QUICK_BACKEND=software (PowerShell uses `$env:NAME='value'`):

```sh
build/docs-flare/flint_flare --smoke --capture build/docs-flare/flare.png
```

Use Debug/ and .exe for Visual Studio, the bundle executable above for macOS. Additional watch/overview wide/narrow/state PNGs are
written beside it. background_service_ui installs a real thermometer-service in Simulator,
captures wide RU/narrow EN; not fake model rows or physical validation. ctest -N lists tests,
-R background_service selects controller/UI. BUILD_TESTING enables SDK tests, Lua flag gates
Lua-specific tests. [Validation map](DEVELOPMENT.md).

Studio runs SDK compile_ignite.py as a Python subprocess. CLI: `python platform/tools/compile_ignite.py
platform/examples/counter/project.json build/docs-flare/counter.ignit`; also validate with SDK
ignite-check. Simulator shares Core/nextWake, session temporary storage and explicitly virtual
sensor data, no physical battery. A new simulator session is not physical durable reboot.
Remote Preview displays device scenes without a second Lua copy; local input uses focused
generation-bound mouse and touch coordinates, keyboard and wheel events. Connected watch previews are read-only. [App guide](https://github.com/DeeTech-Labs/Flint-IgniteSDK/blob/main/docs/en/APP-QUICKSTART.md).
Artifacts belong to owning build/temp; independent SDK builds use platform/build/.
