#!/bin/sh
set -e
cd "$(dirname "$0")/../.."
tools/release/sdl_source.sh
cd build/deps
tar xzf SDL3.tar.gz
P=$PWD/mac
cmake -S SDL3-3.4.18 -B sdl-build -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" -DCMAKE_OSX_DEPLOYMENT_TARGET=$(cat ../../tools/mac/min.txt) \
	-DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$P" -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF
cmake --build sdl-build -j10 && cmake --install sdl-build
