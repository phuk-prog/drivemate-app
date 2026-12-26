#!/usr/bin/env bash
# The small build people put on their phones, on the emulator: goes over the test APK, opens, draws the map and shows Settings.
# What the shrinking took out by mistake shows here.
set -euo pipefail
PKG=com.drivemate.app
adb install -r app/build/outputs/apk/phone/app-x86_64-phone.apk
adb logcat -c
adb shell am start -W -n "$PKG/.MainActivity"
sleep 8
look() { adb shell uiautomator dump /sdcard/p.xml > /dev/null 2>&1 || true; adb shell cat /sdcard/p.xml > phone.xml; }
for k in $(seq 1 10); do look; grep -q 'content-desc="Settings"' phone.xml && break; sleep 4; done
adb exec-out screencap -p > phone-screen.png
python3 tools/ci/check_map_shot.py phone-screen.png
b=$(grep -o 'content-desc="Settings"[^>]*bounds="[^"]*"' phone.xml | head -1 | sed -E 's/.*bounds="\[([0-9]+),([0-9]+)\]\[([0-9]+),([0-9]+)\]"/\1 \2 \3 \4/')
[ -n "$b" ] || { echo "No Settings button"; grep -o 'text="[^"]*"' phone.xml; exit 1; }
read -r x0 y0 x1 y1 <<< "$b"
adb shell input tap $(((x0 + x1) / 2)) $(((y0 + y1) / 2))
for k in $(seq 1 10); do look; grep -q "Navigation &amp; Routing" phone.xml && break; sleep 3; done
grep -q "Navigation &amp; Routing" phone.xml || { echo "Settings not shown"; grep -o 'text="[^"]*"' phone.xml; exit 1; }
adb shell cmd package query-services -a androidx.car.app.CarAppService | grep -q "DriveMateCarService" || { echo "Android Auto service not found"; exit 1; }
adb logcat -d > phone-logcat.txt || true
if grep -E "FATAL EXCEPTION|UnsatisfiedLinkError|Fatal signal|NoSuchMethodError|ClassNotFoundException.*drivemate" phone-logcat.txt; then echo "The small build crashed"; exit 1; fi
adb shell pidof "$PKG" > /dev/null || { echo "The small build stopped"; exit 1; }
echo "Small build: installs over the test build, map drawn, Settings shown."
