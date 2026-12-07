#!/bin/bash
set -e
cd "$(dirname "$0")/../.."
case $PWD in *' '*) echo "The folder's path has a space in it ($PWD): SDL's build and the compiler flags here can't take one. Move or clone it to a path without spaces." >&2; exit 1 ;; esac
ROM=${1:-${ROM:-disasm}}
SDL_VERSION=3.4.18
T=x86_64-w64-mingw32
D=$PWD/build/win
WIN_CC=${WIN_CC:-$(command -v $T-gcc-posix || command -v $T-gcc || true)}
WIN_CXX=${WIN_CXX:-$(command -v $T-g++-posix || command -v $T-g++ || true)}
[ -n "$WIN_CXX" ] || { echo "No MinGW-w64: brew install mingw-w64 (Mac), apt install mingw-w64 (Debian, Ubuntu)" >&2; exit 1; }
[ -f third_party/akmw/README.md ] || git submodule update --init third_party/akmw
mkdir -p $D
tools/release/sdl_source.sh

cat > $D/toolchain.cmake <<TC
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER $WIN_CC)
set(CMAKE_CXX_COMPILER $WIN_CXX)
set(CMAKE_RC_COMPILER $T-windres)
set(CMAKE_FIND_ROOT_PATH $(dirname "$(dirname "$WIN_CC")")/$T)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
TC

if [ ! -f $D/sdl/bin/SDL3.dll ]; then
	echo "SDL $SDL_VERSION for Windows (once)"
	rm -rf $D/SDL-src $D/sdl-build
	tar xzf build/deps/SDL3.tar.gz -C $D && mv $D/SDL3-$SDL_VERSION $D/SDL-src
	cmake -S $D/SDL-src -B $D/sdl-build -G "Unix Makefiles" -DCMAKE_TOOLCHAIN_FILE=$D/toolchain.cmake -DCMAKE_BUILD_TYPE=Release \
		-DCMAKE_INSTALL_PREFIX=$D/sdl -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF -DSDL_STATIC=OFF -DSDL_TEST_LIBRARY=OFF >/dev/null
	cmake --build $D/sdl-build -j$(nproc 2>/dev/null || sysctl -n hw.ncpu) >/dev/null
	cmake --install $D/sdl-build >/dev/null
fi

sh tools/release/icon.sh $D/icon "$ROM"
VER=${AK_VERSION:-$(git describe --tags --always 2>/dev/null || echo dev)}
if echo "$VER" | grep -qE '^v?[0-9]+(\.[0-9]+)*(-(alpha|beta|rc)[0-9]*)?(-[0-9]+-g[0-9a-f]+)?$'; then
	V4=$(echo "$VER" | sed -E 's/^v//; s/-([0-9]+)-g[0-9a-f]+$/.\1/; s/-(alpha|beta|rc)[0-9]*//' | awk -F. '{ printf "%d,%d,%d,%d", $1, $2, $3, $4 }')
else
	V4=0,0,0,0
fi
cat > $D/alexkidd.rc <<RC
1 ICON "$D/icon/AlexKidd.ico"
1 24 "$PWD/tools/win/AlexKidd.manifest"
1 VERSIONINFO
FILEVERSION $V4
PRODUCTVERSION $V4
FILEOS 0x40004
FILETYPE 0x1
BEGIN
  BLOCK "StringFileInfo"
  BEGIN
    BLOCK "040904b0"
    BEGIN
      VALUE "CompanyName", "Alex Kidd in Miracle World Recomp"
      VALUE "FileDescription", "Alex Kidd in Miracle World Recomp"
      VALUE "FileVersion", "$VER"
      VALUE "InternalName", "AlexKidd"
      VALUE "LegalCopyright", "Unofficial fan-made port. Not affiliated with or endorsed by Sega."
      VALUE "OriginalFilename", "AlexKidd.exe"
      VALUE "ProductName", "Alex Kidd in Miracle World Recomp"
      VALUE "ProductVersion", "$VER"
    END
  END
  BLOCK "VarFileInfo"
  BEGIN
    VALUE "Translation", 0x409, 1200
  END
END
RC
$T-windres $D/alexkidd.rc -O coff -o $D/alexkidd_res.o

make -s ROM="$ROM" build/gen/ak_rec.cpp build/gen/shaders.cpp build/gen/z80_interp.cpp
make -j$(nproc 2>/dev/null || sysctl -n hw.ncpu) ROM="$ROM" CXX="$WIN_CXX" CC="$WIN_CC" OBJ=build/win/obj BIN=build/win/bin \
	SDL_CFLAGS="-I$D/sdl/include" SDL_LIBS="$D/sdl/lib/libSDL3.dll.a" \
	LDFLAGS="$D/alexkidd_res.o -mwindows -static -lwinmm" \
	build/win/bin/alexkidd

P=$D/AlexKidd
rm -rf $P && mkdir -p $P
cp build/win/bin/alexkidd.exe $P/AlexKidd.exe
$T-strip $P/AlexKidd.exe
cp $D/sdl/bin/SDL3.dll tools/win/README.txt tools/win/portable.txt $P/
mkdir -p $P/roms
tools/release/licenses.sh $P/LICENSES.txt --windows
if [ -n "$(find $P -iname '*.sms' -o -iname '*.pack' -o -iname '*.gg' -o -iname '*.bin')" ]; then
	echo "$P has game files in it: not packaged" >&2; exit 1
fi
DLLS=$($T-objdump -p $P/AlexKidd.exe | sed -n 's/^.*DLL Name: //p' | tr '\n' ' ')
echo "AlexKidd.exe needs: $DLLS"
if echo "$DLLS" | grep -qiE 'libstdc|libgcc|libwinpthread'; then echo "the MinGW runtime DLLs aren't linked in" >&2; exit 1; fi
rm -f $D/AlexKidd-windows.zip
(cd $D && zip -qr AlexKidd-windows.zip AlexKidd)
ls -la $P $D/AlexKidd-windows.zip
