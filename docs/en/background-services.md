# Background services in Flare

Open **Diagnostics → Background services** to see installed service components and their confirmed Core state, reason, instance generation, memory usage and execution counters. Polling runs every 500 ms while the page/window is active. The protocol carries metadata, not application state, IPC messages or sensor readings.

Callback counters represent dispatch batches: one runtime tick can deliver several Lua events/timers under one shared budget. Maximum callback time covers that whole batch. The dispatch counter does not measure physical OS wakeups.

Click **Allow execution…** and confirm the `app.background.execute` permission. Use **Start**, **Stop**, **Pause** and **Resume** to control the service. **Revoke execution** withdraws permission and stops the service. For automatic start, click **Allow automatic start permission…**, confirm the `app.background.autostart` permission and turn on **Start this service automatically**. For sensor and other application permissions, open **Ignite Hub → Permissions**.

Closing the panel or disconnecting Flare stops monitoring and sends no service-stop command. Core continues to own device services. Energy-paused services can resume when Core leaves its low-energy policy; manually paused services require an explicit resume. Actual device limits and failures are authoritative.

## Simulator

Select **Connection → Start simulator**. The local simulator uses the same SDK Core. Its explicit virtual policy allows two service slots, a 128 KiB background reservation limit and a 512 KiB virtual admission-availability budget. These are simulator configuration values, not measurements or hardware RAM guarantees. Interactive simulator runs measure elapsed time using the monotonic clock. The **Simulate low energy** switch changes only simulator policy; it does not represent a physical battery.

The SDK example `examples/thermometer-service/project.json` contains independent foreground `main` and background `worker` components, separate Lua sections and shared source includes. Install the generated package in Ignite Hub. On the **Permissions** tab, grant temperature and humidity access. On the package card, click **Manage service worker**, grant execution permission and start the service. Return to Ignite Hub and click **Open main** to read the shared values. Service metadata never exports those values. Automatic start is off by default. Grant the separate permission and enable the switch to turn it on. Disconnecting the simulator deletes the session data.

## Build and checks

This integration requires SDK development contract `0x20261115` and rebuilt FLM3 packages with explicit component-local budget, capabilities, permissions and logic. Root-level legacy fields are rejected. Use the [SDK pinned by Flare](BUILD.md) in `platform/`. Initialize the checked-in submodule and use the normal default:

```powershell
git submodule update --init --recursive
cmake -S . -B build/background-services
cmake --build build/background-services --config Debug
ctest --test-dir build/background-services --output-on-failure -C Debug
```

Use the normal Qt/compiler environment; relocated SDK tests also need the intended generator/compiler in the environment. `background_service_sessions` exercises actual package installation, explicit grants, foreground/service independence, hidden monitoring, low-energy/manual pause, automatic-start flags and execution revocation through Core. Physical resource admission, battery policy, USB/BLE unplug behavior, reboot/power interruption and GUI layout need separate device/manual verification. No latency, power or RAM savings are claimed.

Offline service tests and `--smoke` use the SDK scenario clock. On hosts where the thread CPU clock has a resolution of 1 µs or finer, callback and native-call budgets charge only time spent executing on that thread. The SDK uses elapsed time when that clock is unavailable, including on Windows. Service timers still use the simulator’s monotonic clock.

An existing CMake cache that points at a sibling SDK must be reconfigured with `-DFLINT_PLATFORM_DIR=<Flare checkout>/platform` before validating the pinned consumer.
