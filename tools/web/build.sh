#!/bin/bash
set -e
cd "$(dirname "$0")/../.."
command -v em++ >/dev/null || { echo "no em++: source <emsdk>/emsdk_env.sh first (emsdk install 4.0.10)" >&2; exit 1; }
SDL_VERSION=3.4.18
D=${AK_WEB_DIR:-$PWD/build/web}
mkdir -p "$D/obj" "$D/out"
JOBS=${JOBS:-$(nproc 2>/dev/null || sysctl -n hw.ncpu)}

if [ ! -f "$D/sdl/lib/libSDL3.a" ]; then
	tools/release/sdl_source.sh
	rm -rf "$D/sdl-build" && mkdir -p "$D/sdl-build"
	(cd "$D/sdl-build" && emcmake cmake "$PWD/../../sdl3-src/SDL3-$SDL_VERSION" -DCMAKE_BUILD_TYPE=Release -DSDL_SHARED=OFF \
		-DSDL_STATIC=ON -DSDL_PTHREADS=ON -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF -DCMAKE_INSTALL_PREFIX="$D/sdl" -DCMAKE_C_FLAGS=-pthread >/dev/null &&
		cmake --build . -j"$JOBS" >/dev/null && cmake --install . >/dev/null)
fi

make -s ROM=disasm build/gen/ak_rec.cpp build/gen/z80_interp.cpp build/gen/shaders.cpp build/gen/ak_syms.h build/gen/ak_cost.h

VER=${AK_VERSION:-$(git describe --tags --always 2>/dev/null || echo dev)}
printf '#define AK_BUILD_ID "%s-web"\n' "$VER" > "$D/build_id.tmp"
cmp -s "$D/build_id.tmp" "$D/build_id.h" && rm -f "$D/build_id.tmp" || mv "$D/build_id.tmp" "$D/build_id.h"
CXXF="-std=c++20 -O2 -Isrc -Isrc/z80 -Ibuild/gen -I$D/sdl/include -pthread -ffp-contract=off -include $D/build_id.h"
SRCS="src/sms/sms.cpp src/sms/vdp.cpp src/sms/psg.cpp src/rt/rec.cpp src/host/game.cpp src/host/miracle.cpp src/host/arena.cpp
src/host/food.cpp src/host/title_art.cpp src/host/icons.cpp src/host/i18n.cpp src/host/text.cpp src/host/msgtext.cpp
src/host/endtext.cpp src/host/menu_sfx.cpp src/host/fm.cpp src/host/zip.cpp src/engine/engine.cpp src/engine/verify.cpp
src/engine/hooks.cpp build/gen/ak_routines.cpp src/render/build.cpp src/render/akwide.cpp src/render/artpack.cpp
src/render/cells.cpp src/render/glyphs.cpp build/gen/z80_interp.cpp build/gen/ak_rec.cpp src/render/renderer.cpp
src/render/gl.cpp src/render/gfx_gl.cpp build/gen/shaders.cpp src/host/main.cpp src/host/menu.cpp src/host/settings.cpp
src/render/gfx_sdlgpu.cpp src/pack/packgen.cpp src/pack/dumps.cpp src/pack/enhance.cpp src/pack/backdrops.cpp
src/pack/writepng.cpp"
CSRCS="third_party/emu2413/emu2413.c third_party/puff/puff.c"
objs=()
compile() {
	local s=$1 o=$2; shift 2
	if [ -f "$o" ] && [ "$o" -nt "$s" ] && ! { [ -f "${o%.o}.d" ] && find $(sed -e 's/\\$//' -e 's/^[^:]*://' "${o%.o}.d" | tr ' ' '\n' | grep -v '^$') -newer "$o" 2>/dev/null | grep -q .; }; then return 0; fi
	echo "  $s"
	"$@" -MMD -c "$s" -o "$o"
}
export -f compile
list=()
for s in $SRCS; do
	o=$D/obj/$(echo "$s" | tr / _).o; objs+=("$o")
	case $s in build/gen/ak_rec.cpp|build/gen/ak_routines.cpp) opt=${AK_WEB_REC_OPT:--O2} ;; *) opt=${AK_WEB_OPT:--O3} ;; esac
	list+=("$s|$o|em++ $CXXF $opt")
done
for s in $CSRCS; do
	o=$D/obj/$(echo "$s" | tr / _).o; objs+=("$o")
	list+=("$s|$o|emcc -O2 -pthread -std=gnu99 -w")
done
printf '%s\n' "${list[@]}" | xargs -P "$JOBS" -I{} bash -c 'IFS="|" read -r s o c <<< "{}"; compile "$s" "$o" $c'

say() { printf '== %s\n' "$*"; }
say "linking"
em++ "${objs[@]}" "$D/sdl/lib/libSDL3.a" -o "$D/out/alexkidd.js" -O3 -pthread \
	-sASYNCIFY -sASYNCIFY_IGNORE_INDIRECT=1 -sASYNCIFY_STACK_SIZE=1048576 \
	-sPTHREAD_POOL_SIZE=12 -sSTACK_SIZE=8388608 -sDEFAULT_PTHREAD_STACK_SIZE=4194304 \
	-sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=268435456 -sMAXIMUM_MEMORY=2147483648 \
	-sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2 -sGL_ENABLE_GET_PROC_ADDRESS=1 \
	-lidbfs.js -sEXPORTED_FUNCTIONS=_main,_ak_web_rom -sEXPORTED_RUNTIME_METHODS=FS,IDBFS,ENV,ccall,addRunDependency,removeRunDependency \
	-sENVIRONMENT=web,worker ${AK_WEB_LDFLAGS:-}
cp tools/web/shell.html "$D/out/index.html"
cp tools/web/_headers "$D/out/_headers"
say "built: $D/out ($(du -sh "$D/out" | cut -f1)); test it with tools/web/serve.py"
