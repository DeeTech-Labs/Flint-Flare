# Changelog

All notable changes to **Flint Flare** are documented here.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).
Application versions in `CMakeLists.txt` aim to follow
[Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

The second 0.4.0 preview uses IgniteSDK `6581725` for Spark simulation and keeps Companion protocol 1.

### Changed
- In the simulator’s Settings → Display → Brightness, use − and + in automatic mode to adjust the fallback level separately from manual brightness. Spark applies the profile limit while sensor readings are unavailable and resumes automatic adjustment when they return.
- Hold a row in the simulated Apps list to inspect a package. Touch controls require the whole watch screen to be in view. Removal requires a separate confirmation after the full package ID has been displayed. Ignite Hub refreshes on changes to the simulated catalog and hides internal launcher actions.
- Preview Spark Settings v12 and Status v11 in the simulator. Display → Brightness shows the confirmed level, profile limit, saved manual value and automatic brightness state. Open Display, Date & time or Power from the main list. Tap Language to switch languages and swipe right to go back. Bluetooth shows Unavailable in the simulator.
- Use the same Countdown v2 factory package as Spark. Updating individual time fields reduces Lua allocations during a countdown.
- Update the simulator to IgniteSDK `3a8b669`. Events keeps long titles inside the agenda rows and preserves open drafts when the format changes. Swipe down on the watch face to switch to Economy or return to Balanced.
- Align the simulator with Spark on IgniteSDK `b22ca85` for the five power profiles and their factory screens.
- Use IgniteSDK `746ad0a` for the simulator. Failed package replacements preserve partial data and rollback targets. A failed watch face change returns to the prior screen. The Spark launcher ignores taps on the scroll indicator and uses a package ID for an unreadable name.
- Use IgniteSDK `c9ff0ab` in the simulator. Apps restores its position after returning from a screen. Lua watch face previews keep the time and UTC offset together. Dragging off the delete button cancels deletion in Events.
- Pin IgniteSDK `a453e55` for Spark’s 14 factory packages. Preview Classic and Orbit with the simulated local time. Open Events in the simulator to create and edit local entries. [Compare the factory files with an OS build](docs/en/BUILD.md#compare-the-spark-factory-packages).
- Use Spark’s IgniteSDK `205a991` factory packages in the simulator. The four-row app list includes Watch faces, Alarms and Countdown. Settings saves the screen timeout. Only a physical watch controls its panel and backlight.
- Update IgniteSDK to `6534eb5` so the simulator reports failed recovery, validates rollback targets before stopping apps, restores the selected theme and language after rollback, and repaints changed images and fonts that reuse resource IDs.
- Pin IgniteSDK `f73d57a` for a faster slide from the watch face to Apps. The simulator still loads mutable packages on demand.
- Pin IgniteSDK `b214d7a` for launcher preview and localization fixes. Device adapters can prepare the preview during idle time. Flare keeps its on-demand loading path.
- Pin IgniteSDK `fb80cbf` for the shared launcher icon validation path. Flare keeps loading icons on demand from its mutable package files.
- Pin IgniteSDK `288afbc` to batch clipped icon reads and preserve the first tap as the Apps preview settles. The immutable factory cache is opt-in.
- Pin IgniteSDK `5a5e81c` for Spark's new system screens, optional seconds, swipe home, reduced motion, and service and launcher fixes. Show the display's rounded corners in the Spark preview while preserving the original image and PNG exports.
- Update IgniteSDK to `92273cc` so the simulator and Spark share full-face clock swipes, cached launcher rows and batched icon reads.
- Connect to FlinT Spark using the `flint_spark` Companion profile. Update the firmware and Flare together. The build now detects incompatible SDK overrides even if their contract versions match.
- Update IgniteSDK to `80718d7` for package recovery, rendering, validation and reliable IPC completion notifications when the event queue fills.
- Reduce desktop preview pixel conversion overhead without changing rendered frames or captures.
- Pin the SDK fix that refreshes dispatch time after autostart loading, preventing an immediate invalid_state fault on advancing real clocks; stopped instances report zero current memory.
- Integrate optional SDK text boxes and explicit system/example layouts with development contract `0x20261115`; rebuild matching firmware, desktop tools and packages together. Unbounded text remains available to application authors.
- Refresh RU/EN onboarding, build/test/contributor routes, user recovery and extension guides against the implemented shared SDK contract.
- Require SDK development contract `0x20261115` and FLM3 packages with component-local budgets, permissions, capabilities and Lua sections. See [background services](docs/en/background-services.md).

### Added
- Set the simulated watch’s local date and time in Settings → Date & time. Flare shows when the watch uses manually set time and keeps the last confirmed computer sync separate.
- Ignite Hub explains when a package such as Notes requires a UTF-8 text feature missing from the watch firmware. It stops before sending the package and recommends a firmware update.
- Read internal heap, PSRAM and USB counters from the watch on demand in Diagnostics. Partial snapshots and missing counters have distinct labels. The source stays visible during reads and errors. Screen readers announce the group and units for each value.
- Move layers on static Ignite Studio screens using a pixel canvas or X/Y fields. Undo and redo moves, zoom, toggle an 8 px grid and save coordinate changes after recompilation and an external file check. Saving includes valid coordinates still in focus. Undo and redo cancel a drag, and a focus ring marks the keyboard target.
- Measure successful Preview frames on this computer. Expand Metrics in My watch or Diagnostics for scene preparation, rasterization, command count, changed pixels and the rate between the last two frames.
- Show the connected watch’s safe mode in Overview and Ignite Hub, with steps to remove an app and restart normally. Keep service details and permission changes available while blocking unsupported service controls.
- Preview Spark flashlight brightness controls from `system.status` v8 and live language and power mode changes in Device Info. Ignite Hub asks for a firmware update before transferring packages that require unavailable preference notifications.
- Update the simulator to IgniteSDK `6513317`. Swipe left below the brightness slider to try the flashlight and touch lock. Install World Clock through Ignite Hub to compare local time with three saved UTC offsets. The open list follows watch time and offset changes.
- Show the last confirmed sync from the connected watch using its date order, time format and current UTC offset. Warn when the watch has restored a saved time.
- Select and confirm the Spark power profile in My watch. Flare explains all five profiles and offers selection when the connected watch reports a supported profile.
- Add an opt-in Linux BLE UI test for accelerated Mesa GLX with animations, private D-Bus and GUI thread timing diagnostics. See the [build guide](docs/en/BUILD.md#optional-gpu-check-on-linux).
- Use mouse or touch gestures in the local Spark preview. Swipe to Apps, hold the watch face to open the chooser and interact with launcher rows. Button-only apps retain click input. Physical watch previews remain read-only.
- Choose a fixed watch offset or follow this computer’s time zone in My watch. Flare checks for daylight saving and zone changes while connected and confirms the offset on reconnect. Offline watches keep their last offset. The automatic UTC sync preference is separate.
- Test builds now require Qt Test for the offline time zone suite.
- Refresh the USB port list without disconnecting. Flare keeps the selected path if it is still present and checks it again before connecting. A missing port clears the selection.
- Explicit background service monitoring, execution/autostart permissions and start/stop/pause/resume/revoke actions through the shared Core, with metadata-only diagnostics and a virtual low-energy simulator policy.
- Sensor availability/state catalog, explicitly enabled diagnostic leases, bounded sampling and local simulation controls through the shared SDK Core.
- Confirmed brightness/mute policy settings, localized sensor permission labels and explicit RTC acknowledgement/partial-failure reporting.
- Studio support for prepared FLIM v2 icons, including the image converter in the compiler bundle.
- Device overview actions and session-aware time synchronization and permission feedback.
- Protocol v1 request IDs, atomic device settings, local profiles and settings backup/restore.
- Protocol simulator and Ignite Studio with pixel icon editing, library, favorites and device installation.
- BLE discovery, GATT connection, shared INFO/STATUS/TIME commands and session reconnect.
- System/light/dark themes, larger clock preview and overlay notifications.
- Companion protocol documentation and Bluetooth build dependencies.
- USB Companion notes, clipboard send, focus timer, Linux CPU/RAM metrics and find-watch indicator.
- Local event timeline with JSON export, file live reload and optional system tray mode.

- Qt6 / C++17 / QML application with CMake and Qt Creator support.
- USB device discovery, protocol handshake and capability-based device information.
- Periodic status collection, PC time synchronization and bounded USB diagnostics.
- Manual JSON session export and command-line capture.
- Serial-emulator integration tests for real Qt client behavior and error handling.
- Shared FlinT branding, contributor documentation, issue forms and CODEOWNERS.
- Linux Qt build and test workflow for pull requests and `main`.
- Dark dashboard with reusable QML controls, responsive pages and a shared theme.
- English and Russian JSON language packs split by page, with runtime switching.
- UI, catalog and timezone tests, plus Linux/macOS/Windows build checks.

### Fixed
- Refresh the watch’s time source after a late or malformed UTC acknowledgement. Keep the failed attempt visible in the current interface language.
- Keep the manual time source visible alongside the last sync error. Wait for the watch to report its source before showing synchronized time and distinguish an unconfirmed RTC write from a rejected time update.

- Ask before quitting Flare with unsaved Studio layout changes, including when using Quit from the macOS Dock. A failed save keeps the draft open.
- Open and save static layouts in Ignite Studio when the temporary folder contains characters such as Cyrillic on Windows. Studio reports missing or invalid temporary packages separately from unsupported screens.
- Stop before transferring World Clock v3 or other packages that require touch bounds when the watch lacks support. Ignite Hub prompts you to update the firmware and sends only the bytes it validated.
- Install World Clock v4 over v2 or v3 to retain saved offsets and recognize manually set time. World Clock keeps a saved offset when a drag leaves Remove and returns before the next frame. A direct tap still removes the offset.
- Keep host scheduling pauses from faulting background services during offline simulator checks on systems with a precise thread CPU clock.
- Fail the desktop smoke test if the Spark simulator omits the expected power profile before applying a change or during readback.
- Link the English and Russian architecture and Companion guides directly to IgniteSDK so the references work on GitHub.
- Match the Russian and English guides to the simulator, sensor and background service controls in Flare.
- Keep a manual UTC sync request when the watch offset check is still running. If the check fails, the request can still set UTC within its original deadline. Automatic sync continues to require a confirmed offset in follow mode.
- Show devices that BlueZ adds while Flare is reading the initial discovery list on Linux. Apply additions, removals and property updates in order before showing the results.
- Hide direct launch actions for internal factory screens in Ignite Hub while keeping the launcher, package details and all user components available. Remove obsolete USB auto-connect and serial-monitor pairing hints from both translation catalogs.
- Defer hidden Ignite Hub cards and watch details during connection and pairing. Load cards asynchronously when the user opens the catalog.
- Show Use as clock only for watch faces that declare the clock role, even in mixed packages. Other faces remain available to open once.
- Reject mismatched Linux pairing codes immediately in BlueZ and request closure of the watch pairing window over trusted USB. Report missing confirmation without affecting a new session.
- Keep the current session if the selected USB port disappears or its reported adapter details change during the connection check.
- Keep the current page aligned when resizing the window with animations enabled so connection controls remain clickable.
- Keep Bluetooth controls responsive while the system lists USB ports. Flare refreshes ports in the background on the connection page, independently of Bluetooth updates.
- Let users cancel Bluetooth scans and pending connections from the connection screen. On Linux the pairing dialog now checks a fresh USB code and waits for the watch to acknowledge confirmation before accepting BlueZ pairing.
- Keep Linux GATT connection, service discovery, subscription and writes asynchronous. Cancelling discards delayed replies and releases the Flare subscription without closing a pre-existing connection.
- Pair asynchronously with BlueZ on Linux. New pairings require explicit six-digit confirmation and a verified paired state. Cancelling a request discards its pending code and late replies.
- Keep Linux Bluetooth discovery responsive while BlueZ is slow. Cancelling or restarting a scan releases only that scan's session. Disconnect requests and pairing agent removal no longer wait for a BlueZ reply.
- Offline UI checks now advance on simulator replies and rendered frames. They verify each page at both widths, confirm UTC after reconnect, and reject late success or a failed screenshot write. The existing 15-second and 20-second deadlines are unchanged.
- When following the computer’s time zone, Flare now confirms the watch offset before sending UTC automatically. This prevents alarms from firing at the old local time when the watch first gets a valid clock. If confirmation fails or times out, Flare skips automatic UTC sync and reports the error.
- Close a stalled Bluetooth session if a fragment write goes unconfirmed, even when the watch has already replied.
- Check the active package and component before and after fetching a remote frame. Preview discards frames that cross a screen change.
- Wait for device information before installing or previewing remote packages. Ignite Hub and Preview now check internal and external memory against the connected device's separate limits.
- Open background service controls in Diagnostics from Ignite Hub. Selecting a service no longer sends a foreground launch command.
- Keep failures visible across consecutive permission changes and read back the resulting grants. Warnings about unsaved revocations survive rejected changes and permission list refreshes.
- Sample PC time when dispatching a synchronization request and discard queued writes and status checks when the five-second deadline expires.
- Deliver queued IPC messages and the low-energy exit notification when a simulated service resumes.
- Clear the Studio installation result when changing projects, even if the previous build is still running.
- Prevent a crash when closing Flare during a Studio build.
- Protect the source project and its inputs from being overwritten by a Studio build.
- Keep installed packages and rollback versions in the simulator after temporary storage read errors. An unreadable current version stops installation before publication.
- Prevent a cancelled handshake, a stale connection error or a pending Bluetooth setting from carrying over when a signal handler reconnects or switches devices.
- Offer the Studio output for installation only after a successful build; a failed build no longer exposes a pre-existing package.
- Translate shared protocol errors in the selected interface language and preserve background service status messages across language changes.
- Prevent launch, role changes, rollback and removal from interrupting an Ignite installation or reporting success before the device confirms activation.
- Stop diagnostic demand when its page/window becomes inactive or transport disconnects; do not resume session telemetry after reconnect.
- Recheck authoritative settings after a partial mutation failure while retaining the original error; never present failed grant/settings operations as successful.
- Ignore stale permission responses after package selection or connection changes.
- Recheck current Ignite access after a failed permission change without hiding the error or showing stale grants.
- Clear USB time synchronization state when switching to Bluetooth and preserve immediate Bluetooth connection errors instead of showing a stale connecting status.
- Embed factory packages and examples generated by the pinned SDK in the build directory.
- Prefer the available Windows Python interpreter over the Python 3 App Execution Alias.

- Handle delayed BLE service UUIDs, use a longer scan and select the public Spark address on Linux without CAP_NET_ADMIN.
- Own a Linux BlueZ discovery reference when another Bluetooth client is already scanning.
- Keep the current watch session connected when a Bluetooth scan fails, while showing the discovery error.
- Request Linux pairing explicitly before encrypted GATT access.

- Keep the interface stable during background status polling.
- Apply the device timezone when displaying its clock time.
- Retry preview resources after a failed watch package transfer instead of rendering without the resources until reconnect.
