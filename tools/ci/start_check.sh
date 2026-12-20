#!/usr/bin/env bash
# Installs the test APK, opens the app, feeds it GPS fixes and checks it is
# still running and shows the engine line and a GPS estimate. Fails on any crash.
set -euo pipefail
PKG=com.drivemate.app
adb install -r app/build/outputs/apk/debug/app-debug.apk
adb shell pm grant "$PKG" android.permission.ACCESS_FINE_LOCATION
adb shell pm grant "$PKG" android.permission.ACCESS_COARSE_LOCATION
adb logcat -c
adb shell am start -W -n "$PKG/.MainActivity"
sleep 5
# Drive west along a Bristol street: 8 fixes, one a second.
for i in 0 1 2 3 4 5 6 7; do
  adb emu geo fix "$(awk -v i="$i" 'BEGIN { printf "%.4f", -2.5810 - i * 0.0002 }')" 51.4494
  sleep 1
done
sleep 3
# The map (DriveMate's own GL renderer) should be drawing Bristol by now.
adb exec-out screencap -p > map-screen.png
python3 tools/ci/check_map_shot.py map-screen.png
adb logcat -d > logcat.txt || true
if grep -E "FATAL EXCEPTION|UnsatisfiedLinkError|Fatal signal" logcat.txt; then
  echo "App crashed"; exit 1
fi
adb shell pidof "$PKG" > /dev/null || { echo "App is not running"; exit 1; }
adb shell uiautomator dump /sdcard/ui.xml > /dev/null
adb shell cat /sdcard/ui.xml > ui.xml
grep -q "running offline" ui.xml || { echo "Engine line not on screen"; exit 1; }
# The routing card may be below the fold: scroll down and look again.
# Swipe up by most of the screen height (the emulator's screen is small).
read -r W H < <(adb shell wm size | sed -E 's/.* ([0-9]+)x([0-9]+).*/\1 \2/')
adb shell input swipe $((W / 2)) $((H * 85 / 100)) $((W / 2)) $((H * 15 / 100)) 400
sleep 2
adb shell uiautomator dump /sdcard/ui2.xml > /dev/null
adb shell cat /sdcard/ui2.xml > ui2.xml
adb shell input swipe $((W / 2)) $((H * 85 / 100)) $((W / 2)) $((H * 15 / 100)) 400
sleep 2
adb shell uiautomator dump /sdcard/ui3.xml > /dev/null
adb shell cat /sdcard/ui3.xml >> ui2.xml
# The map sits above the GPS card, so the estimate may be below the fold too.
grep -q "mph" ui.xml ui2.xml || { echo "No GPS estimate on screen"; grep -o 'text="[^"]*"' ui2.xml; exit 1; }
grep -q "UK routing" ui.xml ui2.xml || { echo "Routing card not on screen"; grep -o 'text="[^"]*"' ui2.xml; exit 1; }
echo "App started, engine loaded, GPS filter running, map drawn, routing card shown, still running."
