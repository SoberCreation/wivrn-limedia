# Building the fork's server

This builds `wivrn-server` and `wivrnctl` into a prefix of their own, next to a
distribution package of WiVRn, which is not touched. The recipe is written for
Nobara 44 (Fedora based). For a general description of the build see
[building.md](building.md).

## What is needed

```sh
sudo dnf install cmake ninja-build gcc-c++ git patch python3 util-linux \
    glslang spirv-tools glib2-devel boost-devel vulkan-loader-devel vulkan-headers \
    openssl-devel avahi-devel avahi-glib-devel cli11-devel eigen3-devel json-devel \
    libarchive-devel libnotify-devel librsvg2-devel libpng-devel x264-devel \
    ffmpeg-devel libdrm-devel pipewire-devel systemd-devel libbsd-devel \
    wayland-devel libXrandr-devel
```

`ffmpeg-devel` and `x264-devel` are Nobara's packages. Plain Fedora names FFmpeg's
package `ffmpeg-free-devel`.

The configure step also needs network access: it downloads Monado at the commit
in `monado-rev`, and a few other sources.

## Build and install

```sh
tools/fork/build-server.sh
```

The script lists missing packages and stops if there are any. It also refuses to
build while a game is running. It configures the `server` preset as `Release`
without the dashboard, builds in `build-server/` with `nice -n 19` on at most 6
jobs and CPUs, and installs.

| Variable | Default |
|---|---|
| `PREFIX` | `~/.local/opt/wivrn-limedia` |
| `BUILD_DIR` | `build-server` in the source tree |
| `JOBS` | `6` |

Arguments go to the configure step. For example, if a newer compiler fails the
build only because warnings are errors, run
`tools/fork/build-server.sh -DWIVRN_WERROR=OFF`.

Downloaded sources go to `build-deps/`. Both `build-*` folders are ignored by git
and can be deleted.

## The user unit

Write `~/.config/systemd/user/wivrn-limedia.service`:

```ini
[Unit]
Description=OpenXR streaming server (wivrn-limedia)
Conflicts=wivrn.service

[Service]
Type=simple
ExecStart=%h/.local/opt/wivrn-limedia/bin/wivrn-server
```

then run `systemctl --user daemon-reload`.

## Running it

Only one server can own the D-Bus name `io.github.wivrn.Server`. Before starting
this one, make sure no other WiVRn server, Monado or SteamVR is running:

```sh
pgrep -ax 'wivrn-server|monado-service|vrserver'
systemctl --user start wivrn-limedia.service
~/.local/opt/wivrn-limedia/bin/wivrnctl list-paired
```

It uses the same settings as the packaged server, in `~/.config/wivrn`.

## Going back to the packaged server

```sh
systemctl --user stop wivrn-limedia.service
systemctl --user start wivrn.service   # or start it the way you usually do
```

To remove the fork build completely:

```sh
rm ~/.config/systemd/user/wivrn-limedia.service
systemctl --user daemon-reload
rm -r ~/.local/opt/wivrn-limedia
```
