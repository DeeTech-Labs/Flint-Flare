# Flare: connecting and managing applications

[Index](INDEX.md) · [Canonical Russian](../ru/USER-GUIDE.md) · [Build](BUILD.md)

Use a compatible preflashed FlinT device, data USB and matching development contracts.
To try Flare without a watch, choose **Start simulator** on the connection screen. The simulator cannot verify hardware, radio or power.
Flare has no firmware updater. Building source in Studio needs Python/Pillow on Flare's
process PATH; installing an already compiled .ignit does not.

## Connect

Open **Connection**. Flare checks USB ports in the background every three seconds
while this page is visible and the port menu is closed. You can start a Bluetooth
scan immediately. The refresh button beside the USB list keeps the current
connection. If the list is empty, check the cable and refresh. Select a port
and click USB. Flare checks the selected port again before switching sessions.
If it disappeared or its reported details changed, select it again. Wait for
the handshake and device details.
Close a serial monitor occupying the port. First BLE pairing: retain trusted USB, click
Open pairing for 60 seconds → Scan Bluetooth → select device → BLE; compare code and confirm
through the shown trusted USB path. Cancel mismatches/no trusted path. A board may lack a
physical confirmation button. Select transport explicitly; OS 'paired' is not Core connection.
If Bluetooth is off, turn it on in **Settings → Bluetooth** on Spark or in Flare over USB. Re-pairing cannot fix a contract mismatch.

On Linux, a scan runs for 12 seconds once started. Select the watch and click
`BLE` as soon as it appears. If the scan fails to start, check that Bluetooth is
enabled on the computer. The system discovery indicator may stay active while
other applications are scanning.

**Cancel scan** stops the search and keeps an existing USB session open.
**Cancel connection** ends a pending connection attempt. You can then
choose BLE again.

For a new Linux pairing, keep USB connected. Compare all six digits in the
popup with the USB code. **Codes match** becomes available only when both
codes agree. Selecting it sends confirmation to the watch over USB. Flare
waits for the watch to acknowledge before accepting the BlueZ request.
Choose **Reject** if a code is missing or different. Flare declines the BlueZ
request immediately and asks the watch over USB to close pairing. If Flare
cannot confirm closure, check the watch before retrying. The prompt expires after
at most 25 seconds. To retry, reopen pairing over USB and select BLE again.
An existing pairing normally skips the prompt.

After pairing, wait for the watch details. On Linux, Flare checks the FlinT
service and subscribes to watch replies. If interrupted, scan again and
reselect the watch.

## Simulator controls

Choose **Connection → Start simulator** and open **Overview → Watch screen**. Tap or drag the preview with a finger or mouse. Swipe left on the watch face to open Apps, or hold it for 600 ms to choose a face. On a scripted watch face, start the swipe or hold in the rightmost 36 pixels. Swipe down from the top for quick settings. The Apps list shows four rows at a time. When you return, the list restores its position and focus. Changing the package catalog or restarting the simulator resets the list. Start scrolling above the bottom 8 pixels. Tap a row to open an app. Swipe up from the bottom edge to return to the watch face.

In button-only apps such as Counter, a click simulates a button press and release. Space and Enter also act as the button. Up, Down and the mouse wheel send rotation events. A connected watch preview only displays the screen.

In **My watch** or **Diagnostics**, open **Watch screen → Metrics**. Flare measures the last successful preview frame on this computer. It times scene creation in the simulator or decoding of a received scene, then rasterization. The command count describes that scene. Transfer time is excluded.

Starting with the second frame, Flare compares all 280 × 240 pixels with the previous frame. The rate is one divided by the seconds between those two preview updates. Identical frames count and show 0% changed. A static preview retains the last sample without requesting another frame. Pausing, disconnecting or a frame error clears the comparison. These measurements do not describe watch display refresh or SPI speed.

### App details in the simulator

In Apps, hold a row for at least 600 ms and release. The card shows the
name, package ID, component, publisher and version. Swipe right to return
to the same row.

Scroll until the whole watch screen is visible to use touch controls.
For a package you installed, choose **Remove package**. Check the complete
package ID on the confirmation screen. **Remove** deletes the
whole package, all its components and their data from the simulator.
**Cancel** occupies the original button position. Ignite Hub refreshes
after removal. Factory packages only show information.

### Quick settings on the virtual watch

Swipe down from the top of the watch face. The top row shows the current
profile. Tap **Use Economy** to limit brightness to 40% and pause background
services. **Turn economy off** always selects Balanced. In Watch only, use
**Exit** to return to Balanced or **Economy** to switch directly to Economy.
Both buttons close the panel. The Settings gear is disabled in Watch only.

With quick settings open, swipe left across the bottom row of buttons to open
the second page. Starting on the brightness slider adjusts brightness instead.
Select **Flashlight**. Swipe up or down on the white screen to temporarily
adjust brightness. The level and the current power profile limit appear while
you drag. Tap without moving to return to quick settings and restore the usual
brightness policy. The simulator changes the virtual watch brightness.

Select **Lock touch input** to prevent accidental taps. To unlock, hold
**Unlock** still for two seconds. When **Release** appears, release the mouse
button or lift your finger. A short tap keeps the screen locked. Swipe right
to return to the first page, then swipe up to close quick settings.

### Watch safe mode

When the watch reports safe mode (`safe_mode=1`), **Overview** and **Ignite Hub**
show a notice. The factory watch face is active. User apps and background services
cannot run. In Diagnostics, you can inspect services and grant permissions.
Service controls, execution revocation and the autostart switch are disabled
until a normal boot.

If the problem started after installing an app, open **Ignite Hub** on an
authorized computer. Select the app and confirm removal. This also deletes the
app’s data, permissions and autostart settings. Restart the watch normally to
leave safe mode. No factory reset is needed.

### Device Info in the simulator

Install the IgniteSDK example `device-info/sample.ignit` through **Ignite Hub**
and open **Device Info**. The **Simulator** heading identifies the virtual watch.
The app shows the model, screen dimensions, build ID and power mode. Change the
watch language or power mode to see the open app update. **Watch only** closes it.

Installation on a watch requires preference notifications (`CapPreferenceEvents`)
and touch bounds (`CapTouchBounds`). If either is missing, update the watch
firmware and reconnect.

### Notes in the simulator

Use **Ignite Hub** to install `notes/sample.ignit` from the IgniteSDK examples
and open **Notes**. On a watch set to English, select **+ New note** to start
a note. The app needs to read UTF-8 text one character at a time
(`CapUtf8Cursor`). If the watch does not report this capability, Ignite Hub
stops before sending the package. Update the watch firmware, reconnect and
try again.

### World Clock in the simulator

World Clock v4 requires the watch to track touches that cross a button edge
(`CapTouchBounds`). This lets you cancel **Remove** by dragging off the button,
even if you return before releasing. If the watch does not report this capability,
Ignite Hub stops before sending the package. Update the watch firmware, reconnect
and try again.

If you have v2 or v3, install v4 over it to keep your saved offsets. Uninstalling
World Clock deletes them.

In Ignite Hub, select **Install Ignite** and open the built
`world-clock/sample.ignit` package from the IgniteSDK examples. From a Flare
source checkout, you can also build `platform/examples/world-clock/project.json`
in Ignite Studio. Once installation is confirmed, open **World Clock** from its
app card. Go to **Overview → Watch screen**.

The top row shows the watch’s local time. Tap **+ Add**, set a UTC offset
in hours and minutes, then tap **Save**. You can add three fixed offsets.
Adjust them manually for seasonal changes. The number beside an offset shows
the day difference relative to the local watch date.

If you see dashes or **Check time**, go to **My watch → Watch settings →
Time and time zone** and select **Sync time**. World Clock v4 clears
**Check time** when the watch accepts a manual time setting. The warning
returns if the watch restores a saved time after a restart. The list updates
after a time or offset change without restarting World Clock. Disconnecting
the simulator removes its packages and data.

### Settings in the simulator

Swipe left on the watch face and open **Settings** in the app list.
Tap a row to open a section or change a setting.

- **Display** lets you change the screen timeout, seconds and animations.
  **Paused by profile** means your power profile temporarily disables animations
  even when you have enabled them.

  In **Display → Brightness**, **Current** shows the confirmed brightness
  of the virtual screen. Tap **−** or **+** to change manual brightness by
  five percentage points within 5–100%. The value is saved once on release.
  If you choose 90%, Economy limits the current level to 40% and keeps your
  manual setting at 90%.

  Turn on **Auto brightness** to use the ambient light sensor. The **−** and
  **+** buttons under **Without sensor data** adjust the fallback level
  (50% by default) by five percentage points per tap. Your manual setting is
  saved separately. If readings stop, the watch gradually approaches the
  fallback level within the profile limit. For example, Economy caps a 55%
  fallback at 40%. Automatic adjustment resumes when readings return.
  Without a sensor, you can still turn off a previously enabled automatic
  mode. Swipe right to return to **Display**.

- **Date & time** has **−** and **+** buttons to adjust the UTC offset in
  15-minute steps from −12:00 to +14:00. Tap the rows below to select a 12- or
  24-hour clock, date order and first day of the week. **Date** shows an example.
  **Last sync** shows the date of the last successful sync using the selected
  offset and date format. A dash means the date is unknown.
  Choose **Set manually**, tap a field and adjust it with **−** or **+**.
  Tap **Next**. Keep the whole watch screen in view and check the local date,
  time and UTC offset. If the clock was unset, check the draft date carefully.
  Tap **Set time** to apply the change and reset seconds to zero.
  Swipe right on the confirmation screen to return to the editor.
  Swipe right in the editor to cancel without saving.
  On a watch with a real-time clock (RTC), **Time set** and **RTC unconfirmed**
  mean the system accepted the time but could not confirm the hardware write.
- **Power** offers five profiles. An arrow marks the active one.
- **Bluetooth** shows **Unavailable** in the simulator.
- **Language** switches between English and Russian when you tap the bottom row.

Swipe right from a section to return to the five rows and right again to return
to the watch face. Swipe up from the bottom edge to go straight to the watch face.
Check the time and date on the stock watch face and the weekday order in
**Events**. These changes apply only to the simulator session.

### Events

The Lua-enabled Spark factory menu has six entries. Look for Alarms, Countdown, Events, Services, Settings and Watch faces. Their order can vary. You can try the calendar in the simulator.

1. On the watch screen, open **Apps → Events** with the notebook icon. If you see **Set time first**, click **Sync time** in **Overview**.
2. Select a date, tap **+ Add event** and set the time. To edit the title, tap it, enter the text and tap **Done**. Tap **Save**.
3. Reopen the date and check the entry. In Ignite Hub, the Events package (`system.calendar`) offers **Open main**. Open its other screens from within the calendar.

Disconnecting removes simulator entries. [Events](https://github.com/DeeTech-Labs/Flint-IgniteSDK/blob/main/docs/en/SYSTEM-CALENDAR.md) stay local to the simulator and have no alerts. Use **Alarms** for an audible reminder.

## Packages and permissions

Installation in Hub and Studio waits for device information. Use Refresh in Hub if the
information is missing. Internal and external memory limits apply independently.

Open **Ignite Hub → Installed applications**. For a ready-made package, select **Install Ignite** and choose the `.ignit` file.

To build from source, click **Choose project** in the Ignite Studio panel on this tab, open `project.json` and click **Build Ignite**. Choose a separate `.ignit` file. Studio protects the project JSON and its inputs from overwrites. After a successful build, click **Install build**. If you switch projects, build the new project first. You can also build with the [SDK CLI](https://github.com/DeeTech-Labs/Flint-IgniteSDK/blob/main/docs/en/APP-QUICKSTART.md).

Wait for the installation confirmation after the transfer reaches 100%. If the connection drops,
refresh the catalog after reconnecting. The watch may have installed the package before the reply was lost.

Open a component from its package card. **Use as clock** appears only for a `watchface` with the `clock` role.
You can open a face without that role for a single session. Flare checks each component in a mixed package separately.
Installing a package or opening its UI does not start its background service automatically.
Remove requires confirmation, factory identities are protected. Uninstall stops package instances
and removes app kv; do not assume secure erase of shared state/all stored values. Updates stop
old instances/handles and never auto-grant new permissions. Incompatible retained objects may
be hidden from executable catalog until rebuilt/reinstalled.

Card → Permissions (or permissions tab), select package, review permission/scope, Allow/Revoke,
confirm and wait for Core. Storage error can mean access denied in RAM while durable revoke
failed. An old grant may return after reboot. For consecutive changes, Hub reads back the
list after the last reply. A rejected change leaves an unsaved revocation warning visible
until a successful write or the end of the session. Temperature does not permit humidity/pressure.
Background execution does not grant sensors/Companion/audio/network. Each component declares
its own operations despite package grants. Session grants do not survive reconnect/reboot;
Allow/Revoke supports persistent/session/selected-resource with the shown declared scope;
there is no arbitrary file/resource picker. Restricted/explicit-action have no generic button,
and actual backend support is still required. Registry names do not prove working API. Already delivered/stored
values cannot be recalled. [SDK access rules](https://github.com/DeeTech-Labs/Flint-IgniteSDK/blob/main/docs/en/LUA-API.md).

### Edit a static layout

In **Ignite Studio**, choose the SDK example `examples/hello-world/project.json` and select **Edit layout**. Studio compiles a temporary package with the project's original resource paths. The canvas shows a 280 × 240 screen rendered locally by Ignite. The background is locked. Choose a layer from the list or drag it on the canvas. X and Y refer to the source coordinates, including the anchor for centered text. Use the arrow keys for one pixel, Shift for eight and Esc to cancel a drag. A focus ring marks the canvas when it accepts keyboard input. Enter a whole number from −320 to 640. Ctrl+S includes the active field before you press Enter. Undo and redo cancel a drag. Zoom depends on available width. The optional grid has an 8 px pitch.

Use **Undo** (Ctrl+Z), **Redo** (Ctrl+Shift+Z) and **Save project** (Ctrl+S). Navigating between tabs keeps the draft. Saving recompiles it and checks the original file for external changes before replacing it. If the file changed, keep a note of your edits and reopen the project. **Build Ignite** prompts you to resolve pending changes, then builds from disk. Installation is a separate action.

When you quit Flare, including from the macOS Dock or the system tray, Studio asks what to do with unsaved layout changes. **Cancel** keeps the project open. **Discard** quits without writing to the project. **Save** quits once the file has been saved successfully. If saving fails, the draft stays open. In tray mode, closing the window only hides it.

The canvas accepts regular UTF-8 JSON files up to 2 MiB with unique keys. It lists static screens with literal colors, built-in fonts, text, shapes and bitmaps. Screens that depend on Lua, bindings, themes, resource images, catalog icons or external fonts require the standard build workflow. The editor never runs project Lua.

The temporary folder path can include Cyrillic characters. If Studio cannot read the temporary Ignite package, check access to that folder. If the package is invalid, rebuild the project. When saving fails, the original file stays unchanged and your edits remain on the canvas.

## Services

Select Manage service on the package card or open Diagnostics → Background services.
Opening the panel neither starts a service nor grants access. The panel shows each
component, instance, state and reason reported by Core.

1. Click **Allow execution…** and confirm **Background execution** (`app.background.execute`). Grant sensor access separately in Ignite Hub.
2. Click **Start** and wait for **Running**. If the service fails, check its reason and error code.
3. **Pause** suspends timers and releases sensor requests. Click **Resume** to continue. **Stop** releases the instance. **Revoke execution** also prevents a restart.
4. Click **Allow automatic start permission…** (`app.background.autostart`), confirm and enable **Start this service automatically**. Both permissions and the switch are required. All three are off by default.

Closing the app, Diagnostics, Watch screen or Flare leaves the service running on a physical watch.
Disconnect ends monitoring, not persistent execution. Manual pause is not automatically resumed;
energy pause follows Core policy. Faulted instances need explicit restart after fixing cause.
Failed crash-latch persistence can leave old boot preference after reboot. Host tests do not
guarantee two physical VMs. [Detailed policy](background-services.md).

Disconnecting the simulator removes its virtual device and temporary storage. Starting it again creates a new session. This differs from unplugging physical watches.

## Memory and USB

Open **Diagnostics → Memory and USB** and select **Read snapshot**. Flare asks the watch for its counters once. Select the button again to update them. A new request, an error or a disconnect clears the previous snapshot.

For on-chip RAM and PSRAM, the snapshot shows free bytes, the largest free block and the recorded minimum free bytes. USB counters cover bytes received and sent, transmission errors and disconnects on the watch, even when you read them over Bluetooth.

Zero is a reported value. “Not reported” means the field was absent from a complete reply. A partial snapshot shows only the fields received. The simulator indicates when hardware counters are unavailable.

## Sensors/settings

Open **Diagnostics → Sensors**, select a source and click **Start diagnostics**. The sample rate and session duration are limited. **Stop diagnostics**, closing the page or window, or disconnecting ends the request. This session consent is separate from app grants. BLE does not stream raw IMU samples at the sensor rate by default.

### Time and time zone

Open My watch → Watch settings → Time and time zone to compare the computer’s current offset with the last offset confirmed by the watch.

Return to **Overview** or reopen **My watch → Watch settings** to refresh the time source. When the watch reports a manual setting, Flare shows **Time set manually on the watch** in both places. During a sync, Flare shows progress. If the previous attempt failed, the message appears below the current manual time source. If the reply to a time update arrives late or has an invalid format, Flare asks the watch for its current time source. The sync error stays visible until the next attempt or disconnect. A missing RTC confirmation does not tell you whether the hardware clock changed. Check the time after restarting the watch. The date under **Last confirmed sync** in watch settings stays the same. The next computer sync replaces the manual time.

After a restart, the watch determines the source again. It can read the RTC, restore a saved time or report that the clock is unset. If the hardware write was unconfirmed, the RTC may still hold the previous time.

**Last confirmed sync** shows the record from the connected watch using its current UTC offset, date order and 12- or 24-hour format. Changing the offset displays the same instant in the new local time. Flare reads the history on connection, when opening watch settings and after confirmation. The restored-time warning clears when the watch accepts UTC from the computer. While a real-time clock (RTC) write is pending or if it fails, the previous sync date stays visible. Missing or invalid history appears as unknown. If the watch restored a saved time, its clock may be behind. Select **Sync time**.

- Manual mode is the default. Enter a signed offset such as `+05:45`, `-03:30` or `+00:00` for UTC and select **Apply to watch**. Valid offsets run from −12:00 through +14:00 in one-minute steps. Flare reads each watch’s own setting on reconnect.
- Turn on **Follow this computer’s time zone** to update every watch connected to this computer. Flare remembers this choice and checks the computer’s offset on connection and every 30 seconds while connected, including daylight saving transitions. Turning the switch off leaves the last offset in place.

The watch receives only an offset in minutes. When offline it keeps that offset through zone and daylight saving changes until it reconnects. Automatic UTC sync on connection has a separate switch in Flare settings. When following the computer, Flare confirms the watch offset before sending UTC automatically. If confirmation fails or times out, Flare skips automatic sync. Select **Retry**, check that the offsets match, then select **Sync time**. If you select **Sync time** while the offset check is running, Flare waits for the result. Even if the check fails, Flare can send UTC within the original five-second deadline. Verify the offset so alarms use the intended local time. UTC sync preserves a manually chosen offset.

### Power profile

Open **My watch → Watch settings → Power profile**. The card shows the active profile reported by Spark. Choose a profile, read its description and select **Apply profile**. Flare reads the setting back before confirming the change.

| Profile | Effect |
| --- | --- |
| Balanced | Default profile for everyday use. |
| Performance | Shortens the time between frames in menus, lists and the splash screen. Respects reduced motion. |
| Economy | Caps brightness at 40%. |
| Watch only | Caps brightness at 20% and switches to the factory clock. Apps are restricted. Open Quick Settings to leave this profile. |
| Night | Caps brightness at 10% and silences app sounds. System alarms and the timer follow the watch’s mute setting. |

In Economy, Watch only and Night, background services pause, system animations stop and the factory clock hides seconds.

Spark preserves personal settings when switching profiles. If the watch omits the setting or reports an unknown profile, Flare shows its availability and offers **Refresh settings**. After a write error, the active profile shows the last readback from the watch.

### Other settings

**My watch → Watch settings** also provides **Bluetooth availability** and the supported output controls. ALS/brightness/mute
require configured hardware; not_supported cannot be fixed with a grant. RTC may report partial
Core success/RTC failure. Unknown battery is not 0% or charging.
To share CPU and RAM data, grant the app `companion.pc.metrics` with the `cpu,ram` scope in Ignite Hub. In **Companion**, turn on **Allow CPU and RAM metrics**. An active consumer is required. Computer metrics are currently available on Linux only.

## Troubleshooting/recovery

- If USB fails, check the data cable and the OS port. Close any program using the port. In **Connection**, select the port, click **USB** and wait for the compatibility check.
- If the watch is missing, check **Settings → Bluetooth** on Spark. For first pairing, connect USB and select **Open pairing for 60 seconds**. Select **Scan Bluetooth**, choose the watch and click **BLE**.
- For **Incompatible build** or a contract mismatch, compare the firmware, factory image, Flare and package versions. Rebuild the package with a compatible SDK revision. Keep your data.
- For **Not supported**, check whether the device supports the feature and the module is configured.
- For **Source unavailable**, inspect the state, reason and age of the last sample. Check the sensor connection with the developer if needed.
- For **Permission denied**, compare the component declaration and scope with the confirmed permissions for the current package version.
- For **Pending** or **Initializing**, wait for the source to become ready. A missing reading does not mean zero.
- If installation stops, reconnect and click **Refresh** in Ignite Hub. Check the package version before retrying.
- If a service fails to start, check **Background execution**, device limits, energy, memory and the failure reason. Stop another service if necessary.
- If Ignite Studio cannot find Pillow or Python, activate the Python environment with Pillow installed before launching Flare. Flare looks for Python in PATH.

[Support](../../SUPPORT.md) needs version/OS/model/transport/error and safe reproduction, not keys.

When connected My watch → Watch settings → Restore factory components → confirm clears role
selections/activates factory components. It is not format/reflash/stop-all-services. Stop services
separately. If Core/factory/storage cannot start this action may be unavailable:
[OS recovery](https://github.com/DeeTech-Labs/FlinT-OS/blob/main/docs/en/getting-started/device-use.md).
Firmware uses OS/ESP-IDF plus matching factory.bin; partition changes need a separate data
migration plan. Sensor/service integration changed no partition layout.
