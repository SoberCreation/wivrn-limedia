#!/usr/bin/env bash
# Configure, build and install the WiVRn server and wivrnctl into their own prefix.
# See docs/fork-build.md.
#
# Overrides (environment): PREFIX, BUILD_DIR, JOBS.
# Extra arguments are passed to the CMake configure step.
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
PREFIX=${PREFIX:-$HOME/.local/opt/wivrn-limedia}
BUILD_DIR=${BUILD_DIR:-$root/build-server}
JOBS=${JOBS:-6}

die() {
	echo "build-server: $*" >&2
	exit 1
}

check_no_game() {
	if pgrep -x gamescope-wl >/dev/null || pgrep -f 'SteamLaunch AppId=' >/dev/null; then
		die "a game is running, not building"
	fi
}

# Fedora/Nobara only: "what the build needs=package that provides it"
check_packages() {
	command -v rpm >/dev/null || return 0

	local needs=(
		cmake=cmake
		/usr/bin/ninja=ninja-build
		gcc-c++=gcc-c++
		/usr/bin/git=git
		/usr/bin/patch=patch
		/usr/bin/python3=python3
		/usr/bin/hexdump=util-linux
		/usr/bin/glslangValidator=glslang
		/usr/bin/spirv-opt=spirv-tools
		/usr/bin/gdbus-codegen=glib2-devel
		boost-devel=boost-devel
		'pkgconfig(vulkan)=vulkan-loader-devel'
		vulkan-headers=vulkan-headers
		'pkgconfig(openssl)=openssl-devel'
		'pkgconfig(avahi-client)=avahi-devel'
		'pkgconfig(avahi-glib)=avahi-glib-devel'
		'pkgconfig(CLI11)=cli11-devel'
		'pkgconfig(eigen3)=eigen3-devel'
		'pkgconfig(nlohmann_json)=json-devel'
		'pkgconfig(libarchive)=libarchive-devel'
		'pkgconfig(libnotify)=libnotify-devel'
		'pkgconfig(librsvg-2.0)=librsvg2-devel'
		'pkgconfig(libpng)=libpng-devel'
		'pkgconfig(x264)=x264-devel'
		'pkgconfig(libavcodec)=ffmpeg-devel'
		'pkgconfig(libavutil)=ffmpeg-devel'
		'pkgconfig(libdrm)=libdrm-devel'
		'pkgconfig(libpipewire-0.3)=pipewire-devel'
		'pkgconfig(libsystemd)=systemd-devel'
		'pkgconfig(libbsd)=libbsd-devel'
		'pkgconfig(wayland-client)=wayland-devel'
		'pkgconfig(xrandr)=libXrandr-devel'
	)

	local need missing=()
	for need in "${needs[@]}"; do
		rpm -q --whatprovides "${need%=*}" >/dev/null 2>&1 || missing+=("${need##*=}")
	done

	if ((${#missing[@]})); then
		echo "build-server: missing packages, install them with:" >&2
		echo "sudo dnf install $(printf '%s\n' "${missing[@]}" | awk '!seen[$0]++' | paste -sd' ')" >&2
		exit 1
	fi
	echo "build-server: no missing packages"
}

check_packages
check_no_game

# GCC's link time optimisation ignores the job count and uses every CPU it may
# run on, so limit the CPUs as well.
limit=(nice -n 19)
if command -v taskset >/dev/null && ((JOBS < $(nproc))); then
	limit+=(taskset -c "0-$((JOBS - 1))")
fi

cd "$root"
SECONDS=0

"${limit[@]}" cmake --preset server -B "$BUILD_DIR" \
	-DCMAKE_BUILD_TYPE=Release \
	-DCMAKE_INSTALL_PREFIX="$PREFIX" \
	-DWIVRN_BUILD_DASHBOARD=OFF \
	"$@"

check_no_game
"${limit[@]}" cmake --build "$BUILD_DIR" --parallel "$JOBS"
"${limit[@]}" cmake --install "$BUILD_DIR"

echo "build-server: done in ${SECONDS}s"
echo "build-server: installed to $PREFIX, build folder $(du -sh "$BUILD_DIR" | cut -f1)"
"$PREFIX/bin/wivrn-server" --version
