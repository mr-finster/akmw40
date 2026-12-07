#!/bin/bash
set -e
cd "$(dirname "$0")/../.."
case $PWD in *' '*) echo "The folder's path has a space in it ($PWD): SDL's build and the compiler flags here can't take one. Move or clone it to a path without spaces." >&2; exit 1 ;; esac
ARCH=${AK_LINUX_ARCH:-x86_64}
if [ "${1:-}" = --arm64 ]; then ARCH=arm64; shift; fi
case $ARCH in
x86_64) PLATFORM=linux/amd64 D=build/linux BUILDER=akmw-recomp-linux-builder ;;
arm64) PLATFORM=linux/arm64 D=build/linux-arm64 BUILDER=akmw-recomp-linux-arm64-builder ;;
*) echo "AK_LINUX_ARCH is x86_64 or arm64, not $ARCH" >&2; exit 1 ;;
esac
ROM=${1:-${ROM:-disasm}}
IMG=mirror.gcr.io/library/ubuntu:22.04
PKGS="gcc-12 g++-12 make cmake ninja-build pkg-config python3 xz-utils file zlib1g-dev libx11-dev libxext-dev
 libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxfixes-dev libxtst-dev libxkbcommon-dev libwayland-dev
 wayland-protocols libdecor-0-dev libegl1-mesa-dev libgles2-mesa-dev libgl1-mesa-dev libdrm-dev libgbm-dev
 libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev"
PKGS=$(echo $PKGS)
if [ "${1:-}" = --packages ]; then echo "$PKGS"; exit 0; fi
command -v docker >/dev/null && docker info >/dev/null 2>&1 || { echo "Docker isn't running: open Docker Desktop" >&2; exit 1; }
[ -f third_party/akmw/README.md ] || git submodule update --init third_party/akmw

tools/release/sdl_source.sh
mkdir -p $D
tools/release/licenses.sh $D/LICENSES.txt
sh tools/release/icon.sh $D/icon "$ROM"
make -s ROM="$ROM" build/gen/ak_rec.cpp build/gen/shaders.cpp build/gen/z80_interp.cpp
case $ROM in *' '*) ROM=$(cat build/gen/rom.txt) ;; esac
R=$(cd "$(dirname "$(cat build/gen/rom.txt)")" && pwd)
MOUNT_ROM=(); case "$R/" in "$PWD"/*) ;; *) MOUNT_ROM=(-v "$R":"$R":ro) ;; esac

printf '%s\n' "FROM $IMG" \
	"RUN apt-get update -qq && DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends $PKGS >/dev/null && dpkg -s $PKGS >/dev/null" \
	| docker build -q --platform $PLATFORM -t "$BUILDER" - >/dev/null
AK_APP_ID=${AK_VERSION:-$(git describe --tags --always 2>/dev/null || echo local)$(git diff --quiet HEAD 2>/dev/null || echo +)}
docker run --rm --platform $PLATFORM -e AK_ROM="$ROM" -e AK_APP_ID="$AK_APP_ID" -e AK_LINUX_ARCH="$ARCH" -v "$PWD":"$PWD" "${MOUNT_ROM[@]}" -w "$PWD" \
	"$BUILDER" bash tools/linux/inside.sh
