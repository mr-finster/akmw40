#!/bin/sh
set -e
cd "$(dirname "$0")/../.."
OUT=${1:?usage: tools/release/licenses.sh OUT [--windows]}
[ -f third_party/akmw/README.md ] || { echo "third_party/akmw is empty: git submodule update --init" >&2; exit 1; }
tools/release/sdl_source.sh
mkdir -p "$(dirname "$OUT")"
sec() { printf '\n\n==============================================================================\n%s\n==============================================================================\n\n' "$1"; }
{
echo "Alex Kidd in Miracle World Recomp, and the third-party software in it, with their licences."
echo "An unofficial fan project, not made, approved or supported by Sega. No game files are included."
sec "Alex Kidd in Miracle World Recomp (MIT)"; cat LICENSE
sec "The lhsazevedo/akmw disassembly (https://github.com/lhsazevedo/akmw): the program's Z80 code is recompiled from it"
echo "The disassembly has no licence file. Its README's thanks and disclaimer, as they are there:"; echo
sed -n '/^## Thanks/,$p' third_party/akmw/README.md
sec "emu2413, Mitsutaka Okazaki (MIT): the YM2413 the FM music plays on"; cat third_party/emu2413/LICENSE
sec "puff, Mark Adler (zlib licence): the inflate that opens a zipped ROM"; cat third_party/puff/LICENSE
sec "Fusion Pixel font, TakWolf (SIL Open Font License 1.1): the menus' Chinese, Japanese and Korean letters"
cat third_party/fonts/OFL-FusionPixel.txt
sec "SDL 3 (zlib)"; tar xzf build/deps/SDL3.tar.gz -O SDL3-3.4.18/LICENSE.txt
if [ "$2" = --windows ]; then
	sec "MinGW-w64 runtime (the Windows build links it in)"; cat tools/win/licenses/mingw-w64-runtime.txt
	sec "winpthreads, the MinGW-w64 project (the Windows build links it in)"; cat tools/win/licenses/winpthreads.txt
fi
} > "$OUT"
