[Русский оригинал](../ru/ARCHITECTURE.md)

# Flare architecture

The QML shell and reusable visual components remain under `qml/`. Existing icons, fonts, shaders, localization and tray integration are independent of the device protocol.

`src/platform_app/` contains PlatformClient, IgniteHub, Studio, Preview and CompanionService. These services use binary typed method IDs and the shared v1 codecs. They do not expose old textual commands or a compatibility facade to QML.

In the overview, watch settings and diagnostics, `WatchPreview` shows the `flint_spark` display with a corner radius of 43 pixels at 280×240. The radius scales with the image. QML draws the corners only in the preview. Saved PNGs contain the full rectangular 280×240 frame.

`src/device/` contains only the reusable Qt Bluetooth/BlueZ hardware lifecycle. `platform/` is the pinned Flint IgniteSDK submodule containing the portable Core, package manager, Runtime, ResourceManager, event queue, renderer, compiler and contracts. The simulator executes that same Core in an isolated temporary directory.

The first complete `info` reply in a session enables installation and starts active remote Preview. Both use the independent internal and external limits from `info`, the capabilities from `hello` and the SDK default instruction limit, which the device does not transmit. A zero external budget is valid. The Preview cache key includes both memory limits.

The `scene` response carries no package identity. Remote Preview reads `info` before fetching resources and the frame, then checks `info` again before rendering. A change in package, component, generation or either memory limit invalidates the frame and the cached resources. A failed check leaves the last rendered frame in place until the next successful poll.

Hub associates permission writes with the package selection and tracks the read generation separately. After all outstanding writes reply, Hub reads the resulting grants and retains write errors. A failed durable revocation can still block access in memory. The warning stays with the package until Core confirms a successful grants table write via `permission_set` or the session ends.

`WatchTimeZone` runs independently of the settings panel. Flare stores only the opt-in flag `connection/followComputerTimeZone` in `QSettings`. On connection and when the panel opens, it reads `utc_offset` with `settings_get`. Manual writes require explicit action. In follow mode it checks the computer offset on read, after UTC synchronization and every 30 seconds. Timer ticks with an unchanged offset generate no traffic. A change triggers a fresh read and `settings_set` only if the offsets differ. The protocol carries an absolute offset in whole minutes from −720 to +840, without zone names or daylight saving rules. Readback verifies writes and preserves write errors until retry. Disconnect clears the confirmed value and stops polling.

In follow mode PlatformClient keeps automatic UTC sync in `Preparing` while WatchTimeZone checks the offset. It queues no `time_set` until the watch offset matches the current computer offset, including readback after a write. This prevents the first valid epoch from triggering alarms in the previous zone. A failed check ends automatic sync without sending UTC. Disconnect cancels the wait. Reading a manual offset does not block UTC sync.

PC time synchronization has one five-second deadline covering offset confirmation, queueing, `time_set` and `time_status`. PlatformClient samples the PC clock at dispatch. BLE waits for the last fragment's write acknowledgement before accepting a new frame. Each fragment has a separate 30-second timer. Missing acknowledgement closes the session even if a command reply arrived earlier. Expiration drops queued synchronization requests. A transmitted command can still take effect, and its late reply cannot confirm a retry.

The complete [shared specification](../../platform/README.md) defines installed formats, consent, transactions, trust and explicit unsupported features.


Demand-driven Companion uses the [shared SDK contract](../../platform/docs/en/COMPANION.md). Ignite Hub does not activate sampling. Local consent, active demand, binding and a supported source are all required. There is no permissions polling. Events do not complete pending requests or reset timeouts. CPU/RAM collection currently supports Linux only. `FLINT_PLATFORM_DIR` is an explicit development override; normal builds use pinned `platform/`.

PlatformClient keeps a separate bounded slot and timeout for resumable `install_commit`; ordinary commands and Companion samples continue while the SDK validates the package. The queue holds at most 64 requests, samples coalesce, and management commands precede queued samples. BLE serializes frames and signals readiness for the next frame; callbacks from an old connection generation are ignored.

If a `changed` handler synchronously disconnects or replaces the device during the handshake, PlatformClient stops before emitting `ready`. Bluetooth policy writes also check the session generation after notifying listeners that the operation has started, so the command cannot reach a different device. When a `disconnected` or `changed` handler immediately retries, the previous connection error cannot overwrite the new status.

With `CapSessionClose`, USB shutdown sends `session_close` and asynchronously waits up to 100 ms for its ACK. Late installation replies cannot complete shutdown. Without confirmation, check the installation catalog after reconnecting. The SDK provider lease releases an abandoned binding.

The watch Bluetooth policy is exposed only with `CapBlePolicy`. Flare reads it at handshake, displays confirmed settings and blocks duplicate writes until a reply. Errors preserve the displayed policy. Re-enabling a disabled radio requires USB. Companion consent and Ignite Hub never change this setting.

Disconnect cancels resumable install verification only before publication starts. Beyond that boundary the SDK completes durable publication and discards the old session reply. After reconnect Hub refreshes the catalog; losing the connection/ACK does not prove installation cancellation. Wire method/request ID and the 45-second timeout are unchanged.
