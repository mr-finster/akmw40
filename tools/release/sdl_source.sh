#!/bin/sh
set -e
cd "$(dirname "$0")/../.."
URL=https://github.com/libsdl-org/SDL/releases/download/release-3.4.18/SDL3-3.4.18.tar.gz
SUM=9c75cf16330322c217dedd2e0609f1124f1b54b8633e763467b4684d0f4334a3
F=build/deps/SDL3.tar.gz
mkdir -p build/deps
if [ ! -f $F ]; then
	curl -fsSL -o $F.part $URL
	mv $F.part $F
fi
if command -v shasum >/dev/null; then GOT=$(shasum -a 256 $F | cut -d' ' -f1); else GOT=$(sha256sum $F | cut -d' ' -f1); fi
[ "$GOT" = "$SUM" ] || { echo "$F: SHA-256 $GOT, not SDL 3.4.18's ($SUM): deleted, run again" >&2; rm -f $F; exit 1; }
