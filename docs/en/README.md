<p align="center">
  <img src="../../.github/assets/readme-hero.svg" width="960" alt="Illustration of the silver Flare mark, an Ignite preview window, and a FlinT Spark watch">
</p>

<h1 align="center">Flint Flare</h1>

<p align="center"><strong>The desktop companion for FlinT Spark: connect your watch, configure it, and try your Ignite apps.</strong></p>

<p align="center"><sub>Concept illustration: the simulator and FlinT Spark. Not an application screenshot.</sub></p>

<p align="center">
  <a href="https://github.com/DeeTech-Labs/Flint-Flare/actions/workflows/desktop-tests.yml"><img src="https://github.com/DeeTech-Labs/Flint-Flare/actions/workflows/desktop-tests.yml/badge.svg?branch=main" height="28" alt="Flint Flare desktop build and test status on main"></a>
  <a href="#status-and-scope"><img src="../../.github/assets/readme/badge-platforms.svg" width="198" height="28" alt="Desktop targets: Windows, Linux, and macOS"></a>
  <a href="#without-a-watch"><img src="../../.github/assets/readme/badge-simulator.svg" width="148" height="28" alt="Offline simulator, no watch needed"></a>
  <a href="INDEX.md"><img src="../../.github/assets/readme/badge-docs.svg" width="98" height="28" alt="Flare documentation"></a>
  <a href="../../LICENSE"><img src="../../.github/assets/readme/badge-license.svg" width="125" height="28" alt="PolyForm Noncommercial 1.0.0 license"></a>
</p>

<p align="center">
  <a href="#without-a-watch"><img src="../../.github/assets/readme/entry-simulator.svg" width="380" alt="Without a watch: try the local simulator"></a>
  <a href="#connect-a-device"><img src="../../.github/assets/readme/entry-spark.svg" width="380" alt="With FlinT Spark: connect over USB or Bluetooth LE"></a>
</p>

<p align="center">
  <a href="#quick-start">Quick start</a> ·
  <a href="#build-from-source">Build</a> ·
  <a href="#documentation">Documentation</a> ·
  <a href="#license">License</a> ·
  <a href="#contributors">Contributors</a> ·
  <a href="../../README.md">Русский</a>
</p>

## What it is

- **Connect your watch.** Choose USB or Bluetooth LE, see device details, and synchronize its clock.
- **Manage Ignite apps.** Install `.ignit` packages, launch components, and select a watch face, theme, or language. Review, grant, and revoke permissions in Ignite Hub.
- **Build and try your own app.** The Ignite Studio panel in Ignite Hub compiles a local project into an `.ignit` package. Run Ignite in the local simulator and open **Overview → Watch screen** to see the display.
- **Check background services.** Diagnostics shows their state and lets you manage them on a compatible device or in the simulator.

## Quick start

There is no prebuilt installer at present. Check [GitHub Releases](https://github.com/DeeTech-Labs/Flint-Flare/releases) for published builds or [build from source](#build-from-source).

### Without a watch

After launching Flare, choose **Start simulator** on the connection screen. Open **Overview → Watch screen** or try installing an `.ignit` through Ignite Hub. Stopping the simulator removes its temporary storage.
### With a watch

Connect FlinT Spark using a data-capable USB cable and select its port. To use Bluetooth, follow the pairing steps below.

### Build from source

Use Git, CMake 3.21+, a C++20 compiler, Python 3.11+ with Pillow, and Qt 6.5+ with Quick, Quick Controls, Quick Dialogs, Serial Port, Bluetooth, Widgets, and Shader Tools (also DBus on Linux). Linux builds with tests enabled also require `dbus-daemon` and Qt Test. Qt must match your compiler and architecture. For a non-system Qt installation, pass `-DCMAKE_PREFIX_PATH=/path/to/Qt/kit` when configuring. If CMake selects the wrong Python, pass `-DPython3_EXECUTABLE=/path/to/python` pointing to the interpreter with Pillow installed.

```sh
git clone --recurse-submodules https://github.com/DeeTech-Labs/Flint-Flare.git
cd Flint-Flare
cmake -S . -B build/readme -DCMAKE_BUILD_TYPE=Debug
cmake --build build/readme --config Debug --parallel 2
ctest --test-dir build/readme -C Debug -R '^desktop_offline$' --output-on-failure
```

| Build kit | Executable |
| --- | --- |
| Windows · Visual Studio | `build/readme/Debug/flint_flare.exe` |
| Windows · Ninja or MinGW | `build/readme/flint_flare.exe` |
| Linux | `build/readme/flint_flare` |
| macOS · single-config generator | `build/readme/flint_flare.app/Contents/MacOS/flint_flare` |

`desktop_offline` exercises the actual Qt Quick application with a disposable simulator; it does not scan for or connect to USB or Bluetooth devices. In an existing checkout, run `git submodule update --init --recursive`. See the [build and full test guide](BUILD.md).

## Connect a device

1. On the connection screen, choose USB or Bluetooth LE. Flare does not connect automatically.
2. For first-time BLE pairing, keep USB connected: open the pairing window, select the Bluetooth device, and confirm the matching code over the trusted USB channel.
   If Bluetooth is off, enable it in **Settings → Bluetooth** on Spark or in Flare over USB.
3. After the compatibility check, use Ignite Hub to manage apps or the overview to synchronize the clock.

CPU and RAM sharing needs both the active Ignite app's scoped permission and local consent in Flare. See the [full connection and permissions guide](USER-GUIDE.md).

## Status and scope

Flare is in development. Its first supported device is **FlinT Spark** with a compatible [FlinT OS](https://github.com/DeeTech-Labs/FlinT-OS) build. CI builds and tests the desktop app on Windows, Linux, and macOS; it does not certify physical USB or Bluetooth on every setup. Flare neither flashes firmware nor provides a remote Ignite marketplace. Use the FlinT OS and ESP-IDF tools for firmware updates.

## Project layout

`src/platform_app/` contains the application logic, `src/device/` contains Bluetooth and BlueZ integration, and `qml/` contains the Qt Quick interface. Icons, fonts, and effects are in `assets/`, `brand/`, and `shaders/`; interface translations are in `translations/`.

`platform/` pins the [Flint IgniteSDK](https://github.com/DeeTech-Labs/Flint-IgniteSDK) submodule, which provides the shared Core, Runtime, package formats, and compiler.

## Documentation

- **For users:** [User guide](USER-GUIDE.md) · [Build and verify](BUILD.md) · [Documentation index](INDEX.md).
- **For developers:** [Development](DEVELOPMENT.md) · [Architecture](ARCHITECTURE.md) · [Companion protocol](COMPANION-PROTOCOL.md) · [Localization](LOCALIZATION.md).
- **About the project:** [Logo and icons](BRANDING.md) · [Changelog](../../CHANGELOG.md) · [Ecosystem website](https://flint.deetech.ru/) · [DeeTech Labs](https://github.com/DeeTech-Labs).

## Contributing

[Contribution guide](CONTRIBUTING.md) · [Support](SUPPORT.md) · [Security](SECURITY.md) · [Code of conduct](CODE_OF_CONDUCT.md) · [GitHub Discussions](https://github.com/DeeTech-Labs/Flint-Flare/discussions).

## License

Flint Flare is distributed under [PolyForm Noncommercial 1.0.0](../../LICENSE). An [additional permission](SDK-DEVELOPMENT-PERMISSION.md) covers developing free and commercial independent Ignite apps with Studio and Preview. See [licensing details](LICENSING.md) and [third-party notices](../../NOTICE).

## Contributors

Thanks to everyone who writes code, tests builds, reports bugs, and improves translations. [Contributors on GitHub](https://github.com/DeeTech-Labs/Flint-Flare/graphs/contributors).
