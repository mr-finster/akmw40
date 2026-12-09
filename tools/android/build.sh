#!/bin/bash
set -e
cd "$(dirname "$0")/../.."
[ -n "${ANDROID_HOME:-${ANDROID_SDK_ROOT:-}}" ] || { echo "ANDROID_HOME isn't set (the Android SDK's folder)" >&2; exit 1; }
tools/release/sdl_source.sh
[ -f build/sdl3-src/SDL3-3.4.18/CMakeLists.txt ] || { mkdir -p build/sdl3-src && tar xzf build/deps/SDL3.tar.gz -C build/sdl3-src; }
make -s ROM=disasm build/gen/ak_rec.cpp build/gen/z80_interp.cpp build/gen/shaders.cpp build/gen/ak_syms.h build/gen/ak_cost.h
sh tools/release/icon.sh build/android/icon "${ROM:-disasm}"
python3 -I - build/android/icon/icon.png build/android/res <<'PY'
import os, sys
from PIL import Image
src, out = sys.argv[1], sys.argv[2]
im = Image.open(src).convert('RGBA')
for d, s in (('mdpi', 48), ('hdpi', 72), ('xhdpi', 96), ('xxhdpi', 144), ('xxxhdpi', 192)):
    os.makedirs(os.path.join(out, 'mipmap-' + d), exist_ok=True)
    im.resize((s, s), Image.LANCZOS).save(os.path.join(out, 'mipmap-' + d, 'ic_launcher.png'))
    f, b = s * 108 // 48, s
    fg = Image.new('RGBA', (f, f), (0, 0, 0, 0))
    fg.paste(im.resize((b, b), Image.LANCZOS), ((f - b) // 2, (f - b) // 2))
    fg.save(os.path.join(out, 'mipmap-' + d, 'ic_launcher_foreground.png'))
PY
cd android
if [ "${1:-}" = release ]; then
	./gradlew --no-daemon -q :app:assembleRelease
	APK=app/build/outputs/apk/release/app-release.apk
	[ -s "$APK" ] || { echo "no signed APK (the signing key: ~/.akmw40/android-signing.properties, docs/RELEASING.md)" >&2; exit 1; }
	mkdir -p ../build/android && cp "$APK" ../build/android/AlexKidd-android.apk
	ls -la ../build/android/AlexKidd-android.apk
else
	./gradlew --no-daemon -q :app:assembleDebug
	ls -la app/build/outputs/apk/debug/app-debug.apk
fi
