#!/usr/bin/env bash
# Installs the test APK, opens the app and checks it is still running and
# showed the engine line 15 s later. Fails on any crash.
set -euo pipefail
PKG=com.drivemate.app
adb install -r app/build/outputs/apk/debug/app-debug.apk
adb logcat -c
adb shell am start -W -n "$PKG/.MainActivity"
sleep 15
adb logcat -d > logcat.txt || true
if grep -E "FATAL EXCEPTION|UnsatisfiedLinkError" logcat.txt; then
  echo "App crashed"; exit 1
fi
adb shell pidof "$PKG" > /dev/null || { echo "App is not running"; exit 1; }
adb shell uiautomator dump /sdcard/ui.xml > /dev/null
adb shell cat /sdcard/ui.xml | grep -q "running offline" || { echo "Engine line not on screen"; exit 1; }
echo "App started, engine loaded, still running."
