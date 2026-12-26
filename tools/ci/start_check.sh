#!/usr/bin/env bash
# Installs the test APK, opens the app, feeds it GPS fixes and checks it is
# still running and shows the engine line and a GPS estimate. Fails on any crash.
set -euo pipefail
PKG=com.drivemate.app
# Keep the phone's log whatever happens, for the artifact.
trap 'adb logcat -d > logcat.txt 2>/dev/null || true' EXIT
adb install -r app/build/outputs/apk/debug/app-debug.apk
adb install -r app/build/outputs/apk/androidTest/debug/app-debug-androidTest.apk
adb shell am instrument -w "$PKG.test/androidx.test.runner.AndroidJUnitRunner" | tee device-tests.log
# The score of the whole-app tests, and their pictures (small, as text: there is no other way out of the emulator here).
adb exec-out run-as "$PKG" cat files/score.tsv || true
for f in $(adb shell run-as "$PKG" ls files/shots 2>/dev/null | tr -d '\r'); do
  echo "PICTURE $f $(adb exec-out run-as "$PKG" cat "files/shots/$f" | base64 -w 0)"
done
adb shell run-as "$PKG" rm -rf files/score.tsv files/shots
grep -Eq 'OK \([1-9][0-9]* tests?\)' device-tests.log
# An update of the app over itself: settings and the sealed key are still there.
keep() { adb shell am instrument -w -e class com.drivemate.app.KeepTest -e step "$1" "$PKG.test/androidx.test.runner.AndroidJUnitRunner" | tee keep.log; grep -q 'OK (1 test)' keep.log; }
keep write
adb install -r app/build/outputs/apk/debug/app-debug.apk
keep read
adb shell pm grant "$PKG" android.permission.ACCESS_FINE_LOCATION
adb shell pm grant "$PKG" android.permission.ACCESS_COARSE_LOCATION
adb shell pm grant "$PKG" android.permission.POST_NOTIFICATIONS || true
adb logcat -c
adb shell am start -W -n "$PKG/.MainActivity"
sleep 5
# Looks until the words are on the screen: a slow machine takes its time. Says what was there instead when they never come.
see() { # file, words, tries
  local k
  for k in $(seq 1 "$3"); do
    adb shell uiautomator dump /sdcard/see.xml > /dev/null 2>&1 || true
    adb shell cat /sdcard/see.xml > "$1" 2>/dev/null || true
    grep -q "$2" "$1" && return 0
    sleep 4
  done
  echo "Not on the screen: $2. There was:"; grep -o 'package="[^"]*"' "$1" | sort | uniq -c; grep -o 'text="[^"]\+"' "$1" | head -30
  return 1
}
tap() { # tap the centre of the element whose content-desc or text is $1
  local b
  b=$(grep -o "content-desc=\"$1\"[^>]*bounds=\"[^\"]*\"\|text=\"$1\"[^>]*bounds=\"[^\"]*\"" "$2" | head -1 | sed -E 's/.*bounds="\[([0-9]+),([0-9]+)\]\[([0-9]+),([0-9]+)\]"/\1 \2 \3 \4/')
  [ -n "$b" ] || { echo "No \"$1\" to tap"; return 1; }
  read -r x0 y0 x1 y1 <<< "$b"
  adb shell input tap $(((x0 + x1) / 2)) $(((y0 + y1) / 2))
}
see setup.xml "Set up DriveMate" 10
tap "Continue" setup.xml
sleep 2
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
see ui.xml "Offline routing and search" 5
# Home: the map, "Where to?" (waiting for the offline data here) and the download card.
grep -q "Download first\|Where to?" ui.xml || { echo "Search bar not on screen"; grep -o 'text="[^"]*"' ui.xml; exit 1; }
grep -q "Offline routing and search" ui.xml || { echo "Offline data card not on screen"; grep -o 'text="[^"]*"' ui.xml; exit 1; }
# Settings, Advanced: the GPS check shows a live estimate (speed in mph) further down.
# Fixes keep coming while it looks: on a slow machine 8 of them ran out before the page was read.
(while true; do adb emu geo fix "$(awk -v r="$RANDOM" 'BEGIN { printf "%.5f", -2.5826 - r % 5 * 0.00001 }')" 51.4494 > /dev/null 2>&1 || true; sleep 1; done) &
FIXES=$!
trap 'kill $FIXES 2>/dev/null || true; adb logcat -d > logcat.txt 2>/dev/null || true' EXIT
tap "Settings" ui.xml
sleep 2
read -r W H < <(adb shell wm size | sed -E 's/.* ([0-9]+)x([0-9]+).*/\1 \2/')
# Scrolls down until the words are there; what is on the screen then is in the file.
bring() { # file, words
  local k
  for k in $(seq 1 24); do
    adb shell uiautomator dump /sdcard/bring.xml > /dev/null 2>&1 || true
    adb shell cat /sdcard/bring.xml > "$1" 2>/dev/null || true
    grep -q "$2" "$1" && return 0
    adb shell input swipe $((W / 2)) $((H * 75 / 100)) $((W / 2)) $((H * 40 / 100)) 1000
    sleep 1
  done
  echo "Not found by scrolling: $2. There was:"; grep -o 'text="[^"]\+"' "$1" | tail -30
  return 1
}
# Five parts, each a page of its own. (uiautomator writes & as &amp;.)
bring ui1.xml "Navigation &amp; Routing"
tap "Navigation &amp; Routing" ui1.xml
sleep 2
bring ui1.xml "Avoid motorways"
grep -q "Avoid motorways" ui1.xml || { echo "Settings not shown"; grep -o 'text="[^"]\+"' ui1.xml | tail -30; exit 1; }
adb shell input keyevent 4
# The GPS check is a rare one, folded away under Advanced on the last part.
sleep 2
bring ui1one.xml "Offline Maps &amp; System"
tap "Offline Maps &amp; System" ui1one.xml
sleep 2
bring ui1one.xml 'text="Advanced"'
grep -q 'text="Advanced"' ui1one.xml || { echo "No Advanced in Settings"; grep -o 'text="[^"]\+"' ui1one.xml | tail -30; exit 1; }
tap "Advanced" ui1one.xml
sleep 2
: > ui2.xml
# Small slow steps: a long swipe flies past the line it is looking for once Settings is a long page.
for k in $(seq 1 24); do
  adb shell uiautomator dump /sdcard/ui2.xml > /dev/null
  adb shell cat /sdcard/ui2.xml >> ui2.xml
  grep -q "mph" ui2.xml && break
  adb shell input swipe $((W / 2)) $((H * 75 / 100)) $((W / 2)) $((H * 40 / 100)) 1000
  sleep 1
done
grep -q "mph" ui2.xml || { echo "No GPS estimate in Settings"; grep -o 'text="[^"]*"' ui2.xml | tail -30; exit 1; }
adb shell pidof "$PKG" > /dev/null || { echo "App stopped"; exit 1; }
# Android Auto: the car service is there for the car to find.
adb shell cmd package query-services -a androidx.car.app.CarAppService | grep -q "DriveMateCarService" \
  || { echo "Android Auto service not found"; exit 1; }
echo "App started: map drawn, Home and Settings shown, GPS filter running, still running."
