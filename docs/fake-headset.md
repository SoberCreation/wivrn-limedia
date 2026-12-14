# The stand-in headset

`fake-headset` connects to a server the way a headset does, so that the server
can be tested without one. It pairs, does the handshake, sends a headset info
packet with PICO 4 values, then stays connected and prints one line for each
packet it receives. It does not decode video and does not send tracking or input.

It only talks to a server built from the same commit, because the protocol
version must match.

## Build

It is not built unless asked for. It needs the server build:

```sh
PREFIX=$PWD/build-server/prefix tools/fork/build-server.sh -DWIVRN_BUILD_FAKE_HEADSET=ON
```

The program is `build-server/tools/fake-headset/fake-headset`. The first
configure downloads spdlog.

## First pairing

With the server running, ask it for a PIN and give it to the stand-in, with the
file that will hold its key:

```sh
wivrnctl pair
fake-headset --key headset.key --pin 123456
```

The key file is created if it is missing. A server which knows no headset at all
is already in pairing mode and prints its PIN at start.

## A normal run

```sh
fake-headset --key headset.key --duration 10
```

No PIN is needed once the key is paired. The exit code is 0 when the run lasted
the whole duration (or was stopped with Ctrl+C), 1 on any error, including the
server closing the connection.

To send the headset's own `settings_changed`, once, one second after connecting:

```sh
fake-headset --key headset.key \
    --send-settings-changed bitrate_bps=30000000 \
    --send-settings-changed preferred_refresh_rate=72
```

All the values given go in one packet; the others keep the values of the headset
info. Keys: `preferred_refresh_rate` (0 for automatic), `minimum_refresh_rate`,
`fps_divider`, `bitrate_bps`, `mirror_gamepad` (`true` or `false`),
`enabled_body_parts` (bit mask).

| Option | Default |
|---|---|
| `--server`, `--port` | `127.0.0.1`, `9757` |
| `--tcp-only` | off |
| `--duration` | 5 seconds, 0 for no limit |
| `--panel` | `2160 2160` per eye |
| `--resolution-scale` | 1.2 (render size relative to the panel) |
| `--stream-scale` | 0.5 (stream size relative to the render size) |
| `--refresh-rates` | `72,90` |
| `--preferred-refresh-rate` | 90, 0 for automatic |
| `--bitrate` | 50000000 |
| `--codecs` | `h265,h264` |
| `--system-name` | `PICO 4` |
| `--audio` | off; reports a speaker and a microphone, and the server then creates sound devices on the PC |

## The log

Each line starts with the seconds since the program started, then the packet's
name. Lines in brackets come from the client's connection code.

| Line | Meaning |
|---|---|
| `handshake finished` | paired or recognised, and encryption is set up |
| `sent ...` | what the stand-in sent |
| `video_stream_description` | size per eye, codec of the left, right and alpha streams, frame and refresh rate. The server sends it again when a session resumes |
| `settings_push` | the values set on the PC, only the keys that have one, named as in [pc-settings.md](pc-settings.md) |
| `refresh_rate_change` | the server asks for another refresh rate (0 means automatic). The stand-in answers with `refresh_rate_changed` |
| `video_stream_data_shard` | first video packet; the following ones are only counted |
| `audio_data` | first audio packet; the following ones are only counted |
| `counts` | video packets, bytes and frames, audio packets, every 5 s once some arrived, and at the end |
| `timesync_query` | clock synchronisation, about 10 a second. Answered |
| `tracking_control` | which poses the server wants, about once a second |

`grep -v -e timesync_query -e tracking_control` removes the periodic lines.

Video packets only arrive while an OpenXR application renders on the server.
With automatic refresh rate, the server's first `refresh_rate_change` comes
about 10 s after connecting.

## Testing apart from the desktop session

Give the server its own configuration, runtime folder and D-Bus, so that it
touches nothing of the desktop's. Two things to know:

- A plain `dbus-run-session` starts desktop services on demand. The server then
  waits for a notification service to show the PIN and stops answering for tens
  of seconds. Use a bus without service activation (`--config-file` with no
  `servicedir`).
- With `--no-publish-service`, create `$XDG_CONFIG_HOME/wivrn` first, or the
  server cannot save the paired key.

`bus.conf`:

```xml
<busconfig>
  <type>session</type>
  <listen>unix:runtime=yes</listen>
  <policy context="default">
    <allow send_destination="*" eavesdrop="true"/>
    <allow eavesdrop="true"/>
    <allow own="*"/>
  </policy>
</busconfig>
```

```sh
export XDG_CONFIG_HOME=$PWD/build-test/config
mkdir -p "$XDG_CONFIG_HOME/wivrn" && mkdir -p -m 700 build-test/bus build-test/r
XDG_RUNTIME_DIR=$PWD/build-test/bus dbus-run-session --config-file=bus.conf -- bash
# in that shell:
export XDG_RUNTIME_DIR=$PWD/build-test/r
build-server/prefix/bin/wivrn-server --no-manage-active-runtime --no-publish-service &
```

Stop it with `build-server/prefix/bin/wivrnctl stop-server`.
