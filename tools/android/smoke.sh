#!/bin/bash
set -u
APK=${1:?the APK}; ROM=${2:?your ROM (.sms or .zip)}
PKG=com.akmw40.alexkidd
ACT=$PKG/org.libsdl.app.SDLActivity
OUT=$HOME/Downloads/akmw-android-smoke
command -v adb >/dev/null || { echo "no adb: brew install --cask android-platform-tools" >&2; exit 1; }
[ "$(adb get-state 2>/dev/null)" = device ] || { echo "no device: start the emulator (or plug the phone in), then adb devices" >&2; exit 1; }
rm -rf "$OUT" && mkdir -p "$OUT"
pass=0; fail=0
check() { if [ "$2" = 0 ]; then echo "PASS $1"; pass=$((pass + 1)); else echo "FAIL $1"; fail=$((fail + 1)); fi; }
log() { adb logcat -d -s SDL/APP AndroidRuntime DEBUG 2>/dev/null; }
shot() { adb exec-out screencap -p > "$OUT/$1.png"; }
wait_for() {
	for _ in $(seq 1 "$2"); do log | grep -q "$1" && return 0; sleep 1; done
	return 1
}

echo "== installing"
adb install -r "$APK" >/dev/null; check "installed" $?
adb shell pm clear $PKG >/dev/null
adb logcat -c
adb shell am start -n $ACT >/dev/null
wait_for "data folder" 30; check "started (its data folder in the log)" $?
DATA=$(log | grep -o "data folder [^ ]*" | head -1 | cut -d' ' -f3)
echo "   data folder: $DATA"
adb shell am force-stop $PKG
echo "== the ROM into the app's folder"
adb push "$ROM" /data/local/tmp/akmw-rom >/dev/null
EXT=sms; case "$ROM" in *.zip|*.ZIP) EXT=zip ;; esac
adb shell run-as $PKG sh -c "'mkdir -p ${DATA}roms && cp /data/local/tmp/akmw-rom ${DATA}roms/rom.$EXT'"
adb shell rm /data/local/tmp/akmw-rom
adb shell run-as $PKG ls "${DATA}roms" | grep -q "rom.$EXT"; check "ROM copied" $?
adb logcat -c
adb shell am start -n $ACT >/dev/null
echo "== the 40 Year art (half a minute to a few minutes in an emulator)"
wait_for "16-bit art: made\|16-bit art: /" 300; check "40 Year art made or found" $?
log | grep "16-bit art" | tail -1
sleep 6

SIZE=$(adb shell wm size | tail -1 | sed 's/.*: //')
W=${SIZE%x*} H=${SIZE#*x}
[ "$W" -lt "$H" ] && { t=$W; W=$H; H=$t; }
calc() { awk "BEGIN { printf \"%d\", $1 }"; }
U=$(calc "$H * 0.13"); B=$(calc "$U * 1.25"); R=$(calc "$U * 1.45")
PX=$(calc "$W - $U * 0.35 - $B * 2.2 + $B / 2"); PY=$(calc "$H - $U * 0.35 - $B / 2")
JX=$(calc "$W - $U * 0.35 - $B / 2"); JY=$(calc "$H - $U * 0.35 - $B * 1.9 + $B / 2")
MX=$(calc "$W / 2 - $U * 1.9 + $U * 0.8"); MY=$(calc "$H - $U * 0.75 + $U * 0.27")
SX=$(calc "$W / 2 + $U * 0.3 + $U * 0.8"); SY=$MY
DX=$(calc "$U * 0.35 + $R"); DY=$(calc "$H - $U * 0.35 - $R"); DR=$(calc "$DX + $R * 0.8")
tap() { adb shell input tap "$1" "$2"; sleep "${3:-1}"; }
hold() { adb shell input swipe "$1" "$2" "$1" "$2" "$3"; sleep 1; }

echo "== the title"
shot 1-title
echo "== Classic: OK, OK"
tap "$PX" "$PY" 2; tap "$PX" "$PY" 20
shot 2-level-start
echo "== play: right, punch, jump"
hold "$DR" "$DY" 3000; tap "$PX" "$PY"; tap "$JX" "$JY"
shot 3-play
echo "== the pause screen: Start, then Start again"
tap "$SX" "$SY" 3; shot 4-pause; tap "$SX" "$SY" 2
echo "== the menu: Menu, then Back"
tap "$MX" "$MY" 2; shot 5-menu
log | grep -q "menu opened: the key Escape"; check "Menu button opens the menu" $?
tap "$JX" "$JY" 2
sleep 6

log > "$OUT/log.txt"
! grep -q "FATAL\|AndroidRuntime: FATAL\|signal 11\|SIGSEGV\|Abort message" "$OUT/log.txt"; check "no crash" $?
adb shell pidof $PKG >/dev/null; check "still running" $?
grep -q "5 s in short: the game at" "$OUT/log.txt"; check "the game ran" $?
echo; grep "graphics:\|display:\|window:" "$OUT/log.txt" | head -3
grep "5 s in short: the game at" "$OUT/log.txt" | tail -3 | sed 's/.*5 s in short: //' | cut -c1-110
grep "sound:" "$OUT/log.txt" | tail -2 | sed 's/.*sound: /sound: /'
echo; echo "$pass passed, $fail failed. Screenshots and the log: $OUT (send me the folder zipped)"
