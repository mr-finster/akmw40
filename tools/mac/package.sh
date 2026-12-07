#!/bin/sh
set -e
cd "$(dirname "$0")/../.."
ROM=${ROM:-disasm}
tools/mac/build_release.sh "$ROM"
NAME="Alex Kidd"
APP="build/release/$NAME.app"
rm -rf build/release && mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cp build/rel/alexkidd "$APP/Contents/MacOS/$NAME"
sh tools/release/icon.sh build/release/icon "$ROM"
mv build/release/icon/AlexKidd.icns "$APP/Contents/Resources/"
rm -rf build/release/icon
strip -S -x "$APP/Contents/MacOS/$NAME"
if [ -n "$WITH_ROM" ]; then
	R=$( [ "$ROM" = disasm ] && echo build/disasm/rev1.sms || echo "$ROM" )
	mkdir -p "$APP/Contents/Resources/roms" && cp "$R" "$APP/Contents/Resources/roms/"
	make -s akrun ROM=disasm
	if [ ! -f build/pack/alexkidd16.pack ] || [ -n "$(find build/bin/akrun tools/pack src/pack -newer build/pack/alexkidd16.pack | head -1)" ]; then
		sh tools/pack/make16.sh build/pack
	fi
	cp build/pack/alexkidd16.pack "$APP/Contents/Resources/"
	if [ -f build/pack/alexkidd16hd.pack ]; then
		if [ build/pack/alexkidd16hd.pack -nt build/pack/alexkidd16.pack ]; then cp build/pack/alexkidd16hd.pack "$APP/Contents/Resources/"
		else echo "package: build/pack/alexkidd16hd.pack is older than alexkidd16.pack: left out"; fi
	fi
fi
VERSION=${AK_VERSION:-$(git describe --tags --always 2>/dev/null || echo dev)}
cat > "$APP/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>CFBundleName</key><string>$NAME</string>
	<key>CFBundleDisplayName</key><string>$NAME</string>
	<key>CFBundleExecutable</key><string>$NAME</string>
	<key>CFBundleIdentifier</key><string>recomp.alexkidd.unofficial</string>
	<key>CFBundlePackageType</key><string>APPL</string>
	<key>CFBundleIconFile</key><string>AlexKidd</string>
	<key>CFBundleShortVersionString</key><string>${VERSION#v}</string>
	<key>CFBundleVersion</key><string>${VERSION#v}</string>
	<key>LSMinimumSystemVersion</key><string>$(cat tools/mac/min.txt)</string>
	<key>NSHighResolutionCapable</key><true/>
	<key>LSApplicationCategoryType</key><string>public.app-category.arcade-games</string>
	<key>GCSupportsControllerUserInteraction</key><true/>
</dict>
</plist>
PLIST
codesign --force --deep -s - "$APP"
mkdir -p build/release/AlexKidd/roms
mv "$APP" build/release/AlexKidd/
cp tools/mac/portable.txt tools/mac/README.txt build/release/AlexKidd/
tools/release/licenses.sh build/release/AlexKidd/LICENSES.txt
[ -s build/release/AlexKidd/LICENSES.txt ] && [ -s "build/release/AlexKidd/$NAME.app/Contents/Resources/AlexKidd.icns" ] ||
	{ echo "package: no LICENSES.txt or no icon in the app" >&2; exit 1; }
ZIP=AlexKidd-mac.zip; [ -z "$WITH_ROM" ] || ZIP=AlexKidd-mac-test.zip
(cd build/release && ditto -c -k --norsrc --keepParent AlexKidd $ZIP)
ls -la build/release
