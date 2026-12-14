# PC settings

A program on the PC can set the headset's stream settings on the WiVRn server, over D-Bus or with `wivrnctl`. The interface is defined in `dbus/io.github.wivrn.Server.xml`.

| | |
|---|---|
| Bus | session bus |
| Bus name | `io.github.wivrn.Server` |
| Object path | `/io/github/wivrn/Server` |
| Interface | `io.github.wivrn.Server` |

The PC **owns** a key once it has set it. For an owned key the PC's value is used instead of the headset's. For every other key the headset decides. `ResetSettings` gives a key back to the headset. There is one set of values for all headsets. The PC's values are never written to the headset's own configuration.

## Keys

"Default" is what happens when the PC does not own the key: the headset decides. The value in brackets is what a headset with unchanged settings uses.

"Live" keys change a running session. "Next session" keys take effect when a new session starts (see `RestartSession`).

After `codec`, `bit_depth` or `body_tracking` changed (set or reset) while a session is running, the server refuses a headset that reconnects to that session. The caller must then call `RestartSession`.

Step 1 keys work with any headset client of the same protocol version, and need only the server. Step 2 keys also need the headset client built from this fork.

| Key | D-Bus type | Range or allowed values | Default: the headset decides | Applies | Step |
|---|---|---|---|---|---|
| `bitrate_bps` | `u` | 5000000 to 800000000, in bit/s. The headset menu stops at 200000000 unless its extended settings are on | (50000000) | live | 1 |
| `preferred_refresh_rate` | `d` | 0 (automatic) or a refresh rate in Hz, see below | (highest rate below 100 Hz) | live | 1 |
| `minimum_refresh_rate` | `d` | 0 (no minimum) or a refresh rate in Hz, see below. Only used when the preferred rate is 0; automatic mode then picks a rate above this one, or the highest rate if none fits | (0) | live | 1 |
| `fps_divider` | `u` | 1 or 2. 2 renders at half the refresh rate. Ignored while the preferred refresh rate in use is 0 (automatic): the session then runs as with 1, as the headset menu does | (1) | live | 1 |
| `foveation_strength` | `d` | 0.0 to 0.80. 1 minus the ratio of stream size to render size. The headset menu stops at 0.30 unless its extended settings are on | (0.50, or 0.70 with eye tracking on) | next session | 1 |
| `body_parts` | `u` | bit mask 0 to 255: 1 chest, 2 left elbow, 4 right elbow, 8 hip, 16 left knee, 32 right knee, 64 left foot, 128 right foot. No effect with HTC trackers | (all on) | live | 1 |
| `resolution_scale` | `d` | 0.5 to 3.5. Render size relative to the headset's recommended size. The headset menu stops at 1.5 unless its extended settings are on | (1.2) | next session | 2 |
| `codec` | `s` | `auto`, `h264`, `h265`, `av1`. The server configuration's `encoder` codec, if set, wins | (`auto`) | next session | 2 |
| `bit_depth` | `u` | 8 or 10. Only used when the codec is forced to `h265` or `av1`, by `codec` or the headset's own setting; with `auto` or `h264` it is ignored and the server picks 10 if every encoder can, else 8. The server configuration's `bit-depth`, if set, wins. 8 is used if the codec or an encoder cannot do 10 | (10) | next session | 2 |
| `forward_keyboard` | `b` | needs `hid-forwarding` in the server configuration | (false) | live | 2 |
| `forward_mouse` | `b` | needs `hid-forwarding` in the server configuration | (false) | live | 2 |
| `forward_gamepad` | `b` | the virtual gamepad device on the PC needs `hid-forwarding` in the server configuration | (false) | live | 2 |
| `foveation_override` | `b` | true: the image quality is focused at the point given by the next two keys | (false) | live | 2 |
| `foveation_pitch` | `d` | -1.0471975511965976 to 1.0471975511965976 radians (±60°). The headset menu shows the height as minus this value | (-0.17453292519943295, which is -10°) | live | 2 |
| `foveation_distance` | `d` | 0.5 to 100, in metres | (3.0) | live | 2 |
| `supersampling` | `u` | 0 off, 1 normal, 2 quality. No effect on a headset without layer filtering support | (0) | live | 2 |
| `sharpening` | `u` | 0 off, 1 normal, 2 quality. Same limit as `supersampling` | (0) | live | 2 |
| `high_power_mode` | `b` | | (true) | live | 2 |
| `microphone` | `b` | a feature the headset lacks stays off | (the headset's own switch) | next session | 2 |
| `hand_tracking` | `b` | a feature the headset lacks stays off | (on if supported) | next session | 2 |
| `eye_gaze` | `b` | a feature the headset lacks stays off. Also changes the headset's default foveation strength | (the headset's own switch) | next session | 2 |
| `face_tracking` | `b` | a feature the headset lacks stays off | (the headset's own switch) | next session | 2 |
| `body_tracking` | `b` | a feature the headset lacks stays off | (the headset's own switch) | next session | 2 |

Each value must have exactly the D-Bus type shown. For example, a signed integer is not accepted for a `u` key.

A server that does not implement a key, for instance a step 2 key on a step 1 server, rejects it with `InvalidSetting`.

### Refresh rates

`preferred_refresh_rate` and `minimum_refresh_rate` are checked against the server property `AvailableRefreshRates` (`ad`), the rates of the last headset that connected.

- If the list is not empty, the value must be 0 or one of the rates in it.
- If the list is empty, because no headset has connected since the server started, the value must be 0 or between 30 and 240.
- If a saved rate is not offered by the headset of a session, the session keeps the headset's own value for that key. The key stays in `PcSettings`, and `EffectiveSettings` shows the value in use.

## Methods

### `SetSettings(a{sv} Values) → (as AppliedLive, as NextSession)`

Makes the PC own the given keys with the given values, and saves them. Keys not given are left as they are.

Every accepted key is returned in exactly one of the two lists:

- `AppliedLive`: live keys, when a session is running. The session uses the value now.
- `NextSession`: next session keys, and every key when no session is running. The value is saved and used when the next session starts.

The call is all or nothing: if one entry is rejected, nothing changes and nothing is saved.

### `ResetSettings(as Keys)`

The PC stops owning the given keys, so the headset decides them again. An empty list resets every key. Resetting a key the PC does not own does nothing.

A live key returns to the headset's own value at once. A next session key returns at the next session.

The call is all or nothing: if one name is not a known key, nothing changes.

### `RestartSession()`

Stops the running session: Monado and the applications the server started for it. The call returns before the session has stopped; watch `SessionRunning`. A headset with autoconnect on then reconnects, which starts a new session with the saved settings. Otherwise the user connects again from the headset.

When no session is running, the call succeeds and does nothing.

### Errors

| Error name | Methods | Meaning |
|---|---|---|
| `io.github.wivrn.Server.InvalidSetting` | `SetSettings`, `ResetSettings` | unknown key, wrong type or value out of range. The message names the key |
| `io.github.wivrn.Server.SaveFailed` | `SetSettings`, `ResetSettings` | the settings file could not be written. Nothing changes |
| `org.freedesktop.DBus.Error.UnknownMethod` | all three | this server has no PC settings support |

## Properties

All are read-only. Changes are announced with the standard `org.freedesktop.DBus.Properties.PropertiesChanged` signal.

| Property | Type | Content |
|---|---|---|
| `PcSettings` | `a{sv}` | the keys the PC owns, with their saved values. Empty when the headset decides everything |
| `EffectiveSettings` | `a{sv}` | the values the running session uses, for every key whose value the server knows. A missing key means unknown. Empty when no session is running. `preferred_refresh_rate` 0 means automatic; the rate picked at this moment is not reported |
| `PendingRestart` | `b` | true when a session is running and a next session key was set or reset to something the session does not use. False when no session is running |
| `HeadsetSettings` | `a{sv}` | the headset's own values, ignoring the PC's. Empty until the headset has reported them, which needs a step 2 client |

Values have the same types as in the key table.

A server without PC settings support does not have these four properties.

## `wivrnctl`

| Command | What it does |
|---|---|
| `wivrnctl settings` | lists every key with the PC's value (`PcSettings`) and the value in effect (`EffectiveSettings`) |
| `wivrnctl set KEY VALUE...` | `SetSettings`, with one or more pairs. Booleans are `true`, `false`, `on`, `off`, `1` or `0` |
| `wivrnctl reset [KEY...]` | `ResetSettings`. Without a key, every key is reset |
| `wivrnctl status` | server running, headset connected, session running, pending restart |
| `wivrnctl restart-session` | `RestartSession` |

For example: `wivrnctl set bitrate_bps 100000000 foveation_override true`.

With a server that has no PC settings support, these commands print an error and exit with status 1. `status` still answers when no server is running.

## State of the server

| Question | How to tell |
|---|---|
| Is the server running? | the name `io.github.wivrn.Server` has an owner. Watch `org.freedesktop.DBus.NameOwnerChanged` |
| Is a headset connected? | property `HeadsetConnected` |
| Is a session running? | property `SessionRunning`: true from the moment the server starts Monado until Monado exits |
| Is video streaming? | both `HeadsetConnected` and `SessionRunning` are true |

A session can run with no headset connected: after a disconnect, Monado stays up while an OpenXR application is still connected to it. In that state, live keys are reported in `AppliedLive` and are in use when the headset reconnects. That reconnect is refused if `codec`, `bit_depth` or `body_tracking` changed since the session started; the caller must then call `RestartSession`.

## Starting and stopping the server

Start it in one of these ways:

- the systemd user unit installed with the server, `wivrn.service`: `systemctl --user start wivrn`, or `StartUnit` on `org.freedesktop.systemd1`. An install kept next to another WiVRn may use a different unit name: this fork's local build uses `wivrn-limedia.service`;
- the command `wivrn-server`;
- the WiVRn dashboard, which starts the server as its own child process.

Stop it with the D-Bus method `Quit`, with `wivrnctl stop-server`, or with `systemctl --user stop wivrn` if systemd started it.

The server is not started by D-Bus activation: calling it when it is not running fails. Only one server can run at a time.

## The settings file

The PC settings are saved in `$XDG_CONFIG_HOME/wivrn/pc-settings.json` (`~/.config/wivrn/pc-settings.json` if `XDG_CONFIG_HOME` is not set). The server reads them again when it restarts.

**Only the server writes this file.** It writes a temporary file and renames it over the old one. No other program may write or edit it; change settings with `SetSettings` and `ResetSettings`, and read them from `PcSettings`. The file's format is not part of this interface.
