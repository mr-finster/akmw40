#!/bin/sh
set -e
cd "$(dirname "$0")/../.."
ROM=${1:-disasm}
DEPS=build/deps/mac
MIN=$(cat tools/mac/min.txt)
if [ ! -f $DEPS/lib/libSDL3.a ] || [ "$(cat $DEPS/min.txt 2>/dev/null)" != "$MIN" ]; then
	rm -rf $DEPS build/deps/sdl-build
	tools/mac/deps.sh
	echo "$MIN" > $DEPS/min.txt
fi
if [ "$(cat build/rel/min.txt 2>/dev/null)" != "$MIN" ]; then rm -rf build/rel && mkdir -p build/rel && echo "$MIN" > build/rel/min.txt; fi
FW="-Wl,-framework,CoreMedia -Wl,-framework,CoreVideo -Wl,-framework,Cocoa -Wl,-weak_framework,UniformTypeIdentifiers \
-Wl,-framework,IOKit -Wl,-framework,ForceFeedback -Wl,-framework,Carbon -Wl,-framework,CoreAudio -Wl,-framework,AudioToolbox \
-Wl,-framework,AVFoundation -Wl,-framework,Foundation -Wl,-framework,GameController -Wl,-framework,Metal \
-Wl,-framework,QuartzCore -Wl,-framework,OpenGL -Wl,-weak_framework,CoreHaptics"
make -s ROM="$ROM" build/gen/ak_rec.cpp build/gen/shaders.cpp
for A in arm64 x86_64; do
	make -s -j10 ROM="$ROM" OBJ=build/rel/$A/obj BIN=build/rel/$A/bin \
		CXX="clang++ -arch $A -mmacosx-version-min=$MIN" CC="clang -arch $A -mmacosx-version-min=$MIN" \
		SDL_CFLAGS="-I$DEPS/include" SDL_LIBS="$DEPS/lib/libSDL3.a $FW -liconv" \
		build/rel/$A/bin/alexkidd
done
lipo -create build/rel/arm64/bin/alexkidd build/rel/x86_64/bin/alexkidd -output build/rel/alexkidd
lipo -archs build/rel/alexkidd
vtool -show-build build/rel/alexkidd | grep -E "minos|platform|version" | sort -u
lipo -archs build/rel/alexkidd | grep -q x86_64 && lipo -archs build/rel/alexkidd | grep -q arm64 || { echo "not universal" >&2; exit 1; }
VERS=$(vtool -arch x86_64 -show-build build/rel/alexkidd | awk '$1=="minos"||$1=="version"{print $2}' | sort -u)
[ -n "$VERS" ] || { echo "no minimum macOS found in the program" >&2; exit 1; }
BAD=$(echo "$VERS" | grep -vx "$MIN" || true)
[ -z "$BAD" ] || { echo "the program needs macOS $BAD, not $MIN" >&2; exit 1; }
