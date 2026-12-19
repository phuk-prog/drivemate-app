#!/usr/bin/env bash
# Same installed APK as start_check, with a small real Bristol tile in private debug-app storage.
set -euo pipefail
PKG=com.drivemate.app
size=$(adb shell wm size | tr -d '\r' | awk '/Physical size/{print $3}')
width=${size%x*}; height=${size#*x}
mkdir -p map-evidence
adb push engine/tests/data/map/bristol.pmtiles /data/local/tmp/map-ci.pmtiles
adb shell run-as "$PKG" sh -c '"cat /data/local/tmp/map-ci.pmtiles > files/map-ci.pmtiles"'
adb shell svc wifi disable
adb shell svc data disable
trap 'adb shell svc wifi enable; adb shell svc data enable; adb shell cmd uimode night auto' EXIT
for mode in no yes; do
  adb shell cmd uimode night "$mode"
  adb shell am force-stop "$PKG"
  adb logcat -c
  adb shell am start -W -n "$PKG/.MainActivity"
  for i in 1 2 3; do adb emu geo fix -2.5813 51.4491; sleep 1; done
  found=0
  for scroll in 0 1 2 3 4 5 6; do
    adb shell uiautomator dump /sdcard/map.xml > /dev/null
    adb shell cat /sdcard/map.xml > map-evidence/map-"$mode".xml
    if grep -Eq 'content-desc="[^"]*; [1-9][0-9]* road shapes; (Day|Night) map' map-evidence/map-"$mode".xml; then
      found=1; break
    fi
    adb shell input swipe "$((width/40))" "$((height*4/5))" "$((width/40))" "$((height/4))" 400
    sleep 1
  done
  test "$found" = 1 || { echo "No real map roads rendered"; cat map-evidence/map-"$mode".xml; exit 1; }
  if [ "$mode" = no ]; then expected=Day; else expected=Night; fi
  grep -q "$expected map" map-evidence/map-"$mode".xml
  adb exec-out screencap -p > map-evidence/map-"$mode".png
  adb logcat -d > map-evidence/logcat-"$mode".txt
  if grep -E 'FATAL EXCEPTION|Fatal signal|UnsatisfiedLinkError|NoSuchMethodError' map-evidence/logcat-"$mode".txt; then exit 1; fi
  adb shell pidof "$PKG" > /dev/null
  adb shell am start -W -n "$PKG/.MapCheckActivity"
  sleep 3
  adb shell uiautomator dump /sdcard/perspective.xml > /dev/null
  adb shell cat /sdcard/perspective.xml > map-evidence/perspective-"$mode".xml
  grep -Eq 'content-desc="[^"]*; [1-9][0-9]* road shapes; ' map-evidence/perspective-"$mode".xml
  adb exec-out screencap -p > map-evidence/perspective-"$mode".png
  point=$(python3 tools/maps/ui_point.py map-evidence/perspective-"$mode".xml 'Zoom in')
  adb shell input tap $point
  sleep 1
  adb shell uiautomator dump /sdcard/zoom.xml > /dev/null
  adb shell cat /sdcard/zoom.xml > map-evidence/zoom-"$mode".xml
  point=$(python3 tools/maps/ui_point.py map-evidence/zoom-"$mode".xml 'Re-centre')
  adb shell input tap $point
  sleep 1
  adb shell uiautomator dump /sdcard/follow.xml > /dev/null
  adb shell cat /sdcard/follow.xml > map-evidence/follow-"$mode".xml
  if grep -q 'text="Re-centre"' map-evidence/follow-"$mode".xml; then echo 'Follow camera did not resume'; exit 1; fi
done
adb shell cmd uimode night auto
echo "Real Bristol tile loaded on Android in Day and Night themes"
