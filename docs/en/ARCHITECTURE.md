[Русский оригинал](../ru/ARCHITECTURE.md)

# Flare architecture

The QML shell and reusable visual components remain under `qml/`. Existing icons, fonts, shaders, localization and tray integration are independent of the device protocol.

`src/platform_app/` contains PlatformClient, IgniteHub, Studio, Preview and CompanionService. These services use binary typed method IDs and the shared v1 codecs. They do not expose old textual commands or a compatibility facade to QML.

In **Overview → Watch screen**, watch settings and diagnostics, `WatchPreview` shows the `flint_spark` display with a corner radius of 43 pixels at 280×240. The radius scales with the image. QML draws the corners only in the preview. Saved PNGs contain the full rectangular 280×240 frame.

After selecting **Start simulator** on the connection screen, `WatchPreview` maps a single mouse or touch contact to the 280×240 screen, accounting for scaling and rounded corners. Leaving the screen, losing focus or disabling the preview cancels the contact. A change in Runtime generation prevents the rest of a gesture from reaching the next app. Core recognizes watch face holds and swipes. Apps without touch input receive button events outside the bottom Home gesture area.

`src/device/` contains only the reusable Qt Bluetooth/BlueZ hardware lifecycle. `platform/` is the pinned Flint IgniteSDK submodule containing the portable Core, package manager, Runtime, ResourceManager, event queue, renderer, compiler and contracts. The simulator executes that same Core in an isolated temporary directory.

The Ignite Studio panel on the Installed applications tab of Ignite Hub builds projects. For each component, `IgniteHub` checks for type `watchface` and role `clock` before offering **Use as clock** or sending `role_set`. A one-time `launch` does not require that role.

Ignite Hub keeps metadata for every component. The SDK’s `launcherApp` function determines which factory apps can open directly. Hub also allows opening the launcher itself (`system.launcher/main`). Core opens boot, status and operation screens. Of the four `system.calendar` components, only `main` opens directly. The others need a selected date or a draft. This filter does not apply to user packages.

The first complete `info` reply in a session enables installation and starts active remote Preview. Both use the independent internal and external limits from `info`, the capabilities from `hello` and the SDK default instruction limit, which the device does not transmit. A zero external budget is valid. The Preview cache key includes both memory limits.

The `scene` response carries no package identity. Remote Preview reads `info` before fetching resources and the frame, then checks `info` again before rendering. A change in package, component, generation or either memory limit invalidates the frame and the cached resources. A failed check leaves the last rendered frame in place until the next successful poll.

Hub associates permission writes with the package selection and tracks the read generation separately. After all outstanding writes reply, Hub reads the resulting grants and retains write errors. A failed durable revocation can still block access in memory. The warning stays with the package until Core confirms a successful grants table write via `permission_set` or the session ends.

`WatchTimeZone` runs independently of the settings panel. Flare stores only the opt-in flag `connection/followComputerTimeZone` in `QSettings`. On connection and when the panel opens, it reads `utc_offset` with `settings_get`. Manual writes require explicit action. In follow mode it checks the computer offset on read, after UTC synchronization and every 30 seconds. Timer ticks with an unchanged offset generate no traffic. A change triggers a fresh read and `settings_set` only if the offsets differ. The protocol carries an absolute offset in whole minutes from −720 to +840, without zone names or daylight saving rules. Readback verifies writes and preserves write errors until retry. Disconnect clears the confirmed value and stops polling.

While WatchTimeZone checks the offset, PlatformClient records the initiating action as `PreparingManual` or `PreparingAutomatic`. Duplicate requests cannot change that action or extend its deadline. A manual request can still send UTC after a failed check. In follow mode automatic sync queues `time_set` only when the watch offset matches the current computer offset, including readback after a write. This prevents the first valid epoch from triggering alarms in the previous zone. A failed check ends automatic sync without sending UTC. Disconnect cancels the wait. Reading a manual offset does not block UTC sync.

PC time synchronization has one five-second deadline covering offset confirmation, queueing, `time_set` and `time_status`. PlatformClient samples the PC clock at dispatch. BLE waits for the last fragment's write acknowledgement before accepting a new frame. Each fragment has a separate 30-second timer. Missing acknowledgement closes the session even if a command reply arrived earlier. Expiration drops queued synchronization requests. A transmitted command can still take effect, and its late reply cannot confirm a retry.

The [SDK architecture guide](https://github.com/DeeTech-Labs/Flint-IgniteSDK/blob/main/docs/en/ARCHITECTURE.md) describes package formats, consent, transactions, trust and unsupported features.

Demand-driven Companion uses the [shared SDK contract](https://github.com/DeeTech-Labs/Flint-IgniteSDK/blob/main/docs/en/COMPANION.md). Ignite Hub does not activate sampling. Local consent, active demand, binding and a supported source are all required. There is no permissions polling. Events do not complete pending requests or reset timeouts. CPU/RAM collection currently supports Linux only. `FLINT_PLATFORM_DIR` is an explicit development override; normal builds use pinned `platform/`.

PlatformClient keeps a separate bounded slot and timeout for resumable `install_commit`; ordinary commands and Companion samples continue while the SDK validates the package. The queue holds at most 64 requests, samples coalesce, and management commands precede queued samples. BLE serializes frames and signals readiness for the next frame; callbacks from an old connection generation are ignored.

If a `changed` handler synchronously disconnects or replaces the device during the handshake, PlatformClient stops before emitting `ready`. Bluetooth policy writes also check the session generation after notifying listeners that the operation has started, so the command cannot reach a different device. When a `disconnected` or `changed` handler immediately retries, the previous connection error cannot overwrite the new status.

With `CapSessionClose`, USB shutdown sends `session_close` and asynchronously waits up to 100 ms for its ACK. Late installation replies cannot complete shutdown. Without confirmation, check the installation catalog after reconnecting. The SDK provider lease releases an abandoned binding.

The watch Bluetooth policy is exposed only with `CapBlePolicy`. Flare reads it at handshake, displays confirmed settings and blocks duplicate writes until a reply. Errors preserve the displayed policy. On Spark, users can turn the radio back on in **Settings → Bluetooth**. Re-enabling it from Flare requires USB. Companion consent and Ignite Hub never change this setting.

Disconnect cancels resumable install verification only before publication starts. Beyond that boundary the SDK completes durable publication and discards the old session reply. After reconnect Hub refreshes the catalog; losing the connection/ACK does not prove installation cancellation. Wire method/request ID and the 45-second timeout are unchanged.

## Bluetooth discovery on Linux

When you select Scan Bluetooth, Flare requests a BLE scan on the default
BlueZ adapter. It collects results for 12 seconds after a successful start.
If the scan fails, check that Bluetooth is enabled and try again.
Flare opens a separate D-Bus connection for each scan. Ending a scan
releases only its own session, so the system discovery indicator can
stay active while another client scans.

Flare subscribes to the selected BlueZ owner before requesting the initial
object list. It applies device additions, removals and property updates received
while waiting for the reply in arrival order. The initial results appear only
after BlueZ confirms the scan. Cancelling discards the queued changes.

Discovery, BLE filtering and stop requests run asynchronously. Cancellation
immediately excludes results from the old session. If BlueZ acknowledges
a start late, Flare sends a stop from the same caller. The private connection
closes on timeout. Device disconnect and agent removal are queued without
waiting for acknowledgement. Delivery of the disconnect request during
application exit is best effort.

## Bluetooth pairing on Linux

Selecting a device and pressing BLE starts a separate asynchronous D-Bus
session. Flare checks that the BlueZ owner, adapter and device address match
the scan. If BlueZ already reports `Paired`, Flare proceeds to GATT.
Otherwise the same private client registers a `DisplayYesNo` agent and
requests `Device1.Pair`. The agent accepts a numeric challenge only from
that BlueZ owner for the selected device. The user must compare the code
over trusted USB and explicitly accept it within 25 seconds. Flare checks
`Paired` again after a successful reply before starting GATT.

When a challenge arrives, Flare clears the previous USB code and requests
fresh pairing status. Matching codes enable explicit confirmation in the
modal dialog. Only a successful USB confirmation reply from this session
can approve the BlueZ challenge. Cancellation and reconnect invalidate
pending callbacks.

The dialog's Reject action immediately rejects BlueZ. With trusted USB still
open, Flare sends `pairing reject` to the watch and allows three seconds for
the closed state (`open=0`). An error, timeout or unexpected state reports
that closure was unconfirmed. A reply from an old USB session cannot end a
new session.

Cancelling rejects a pending challenge and closes the private client.
Late replies cannot open a new connection. Flare does not remove an existing
bond or set `Trusted`. The overall connection deadline remains 30 seconds.
Other operating systems keep their existing Qt Bluetooth workflow.

## GATT on Linux

The verified private D-Bus connection continues into GATT. Flare subscribes
to BlueZ device changes, checks the selected peer again and requests
`Connect` only if needed. After `ServicesResolved`, it asynchronously matches
the FlinT service, writable RX, TX with indications and the client configuration
descriptor by UUID and parent object. BlueZ manages that descriptor through
`StartNotify`. Only a successful subscription starts the application handshake.

Flare sends one fragment of up to 20 bytes per `WriteValue` request. An early
indication cannot acknowledge a write. Each fragment has its own 30-second
deadline. Disconnecting discards the remaining fragments and late replies.
Flare releases its subscription and sends `Disconnect` only for a link it
initiated, including a pending connection. Pre-existing links stay open.
