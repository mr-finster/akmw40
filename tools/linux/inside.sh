#!/bin/bash
set -e
case $PWD in *' '*) echo "The folder's path has a space in it ($PWD): SDL's build and the compiler flags here can't take one. Move or clone it to a path without spaces." >&2; exit 1 ;; esac
SDL_VERSION=3.4.18
ARCH=${AK_LINUX_ARCH:-x86_64}
case $ARCH in
x86_64) D=build/linux ;;
arm64) D=build/linux-arm64 ;;
*) echo "AK_LINUX_ARCH is x86_64 or arm64, not $ARCH" >&2; exit 1 ;;
esac
TAR=AlexKidd-linux-$ARCH.tar.gz
ROM=${AK_ROM:-disasm}
CC=${CC:-gcc-12} CXX=${CXX:-g++-12}
mkdir -p $D

if [ ! -f $D/sdl/lib/libSDL3.so.0 ]; then
	echo "SDL $SDL_VERSION for Linux (once)"
	rm -rf $D/SDL-src $D/sdl-build
	tar xzf build/deps/SDL3.tar.gz -C $D && mv $D/SDL3-$SDL_VERSION $D/SDL-src
	CC=$CC CXX=$CXX cmake -S $D/SDL-src -B $D/sdl-build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$PWD/$D/sdl \
		-DCMAKE_INSTALL_LIBDIR=lib -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF -DSDL_STATIC=OFF -DSDL_TEST_LIBRARY=OFF >/dev/null
	cmake --build $D/sdl-build >/dev/null
	cmake --install $D/sdl-build >/dev/null
fi

ID=(); [ -n "${AK_APP_ID:-}" ] && ID=(APP_ID="$AK_APP_ID")
make -j$(nproc) ROM="$ROM" CC="$CC" CXX="$CXX" OBJ=$D/obj BIN=$D/bin "${ID[@]}" \
	SDL_CFLAGS="-I$PWD/$D/sdl/include" SDL_LIBS="-L$PWD/$D/sdl/lib -lSDL3 "'-Wl,-rpath,\$$ORIGIN/lib' \
	LDFLAGS="-static-libstdc++ -static-libgcc" \
	$D/bin/alexkidd

P=$D/AlexKidd
rm -rf $P && mkdir -p $P/lib $P/roms
cp $D/bin/alexkidd $P/alexkidd
strip $P/alexkidd
cp -L $D/sdl/lib/libSDL3.so.0 $P/lib/
cp tools/linux/AlexKidd.sh tools/linux/portable.txt $D/LICENSES.txt $P/
if [ $ARCH = arm64 ]; then
	sed -e '1s/(x86-64)/(ARM64)/' -e '2s/^=//' \
	    -e 's/^- 64-bit x86 Linux with glibc 2.35 or later (Ubuntu 22.04 or later, Debian 12 or later, Fedora 36 or later,$/- 64-bit ARM Linux (aarch64: a Raspberry Pi 5, ARM laptops and boards) with glibc 2.35 or later (Ubuntu 22.04/' \
	    -e 's/^  SteamOS 3 on the Steam Deck, Arch...), and graphics drivers for Vulkan or OpenGL 3.3.$/  or later, Debian 12 or later, Raspberry Pi OS bookworm or later), and graphics drivers for Vulkan or OpenGL 3.3./' \
	    -e 's/AlexKidd-linux-x86_64\.tar\.gz/AlexKidd-linux-arm64.tar.gz/' -e '/^STEAM DECK$/,/^$/d' \
	    tools/linux/README.txt > $P/README.txt
	grep -q 'aarch64' $P/README.txt && ! grep -q 'STEAM DECK' $P/README.txt || { echo "tools/linux/README.txt isn't as expected" >&2; exit 1; }
else
	cp tools/linux/README.txt $P/
fi
cp $D/icon/icon.png $P/icon.png
chmod +x $P/alexkidd $P/AlexKidd.sh
if [ -n "$(find $P -iname '*.sms' -o -iname '*.pack' -o -iname '*.gg' -o -iname '*.bin')" ]; then
	echo "$P has game files in it: not packaged" >&2; exit 1
fi
tar czf $D/$TAR -C $D AlexKidd
echo "alexkidd needs glibc $(objdump -T $P/alexkidd | grep -o 'GLIBC_[0-9.]*' | sed 's/GLIBC_//' | sort -uV | tail -1)," \
	"libSDL3.so.0 glibc $(objdump -T $P/lib/libSDL3.so.0 | grep -o 'GLIBC_[0-9.]*' | sed 's/GLIBC_//' | sort -uV | tail -1)"
echo "alexkidd's libraries: $(objdump -p $P/alexkidd | sed -n 's/^ *NEEDED *//p' | tr '\n' ' ')"
file $P/alexkidd
ls -la $P $D/$TAR
