#!/usr/bin/env bash
# run.sh APK TEST_APK CORE_DIR SEARCH_FILE MAP.pmtiles MAP_ID OUT_DIR
# On an emulator that gives root: puts the app and its maps in, times its starts, then the one short drive (OneDrive.kt), in two halves with the
# app killed in between. It judges nothing. No -e: what can still be learnt after a part has failed is learnt.
set -uo pipefail
apk=$1 test=$2 core=$3 search=$4 map=$5 mapid=$6 out=$7; app=com.drivemate.app; main=$app/.MainActivity
repo=$(cd "$(dirname "$0")/.." && pwd); mkdir -p "$out"
pin() { python3 -c "import json;print(json.load(open('$repo/data-versions.json'))['$1']['$2'])"; }
adb root >/dev/null; adb wait-for-device; sleep 2
adb install -r -g "$apk" && adb install -r -g "$test" || exit 1
adb shell appops set $app android:mock_location allow
data=/data/data/$app/files; owner=$(adb shell stat -c %U /data/data/$app | tr -d '\r'); r=$(pin routing_core release); s=$(pin search release)
adb shell mkdir -p $data/routing/$r $data/search/$s $data/maps $data/lab
for f in "$core"/uk.dm*; do adb push "$f" $data/routing/$r/ >/dev/null; done
adb push "$search" $data/search/$s/uk.dmsearch >/dev/null
adb push "$map" $data/maps/$mapid.pmtiles >/dev/null
adb push "$repo/lab/queries.tsv" $data/lab/ >/dev/null
adb shell "printf %s $(pin routing_core manifest_sha256) > $data/routing/$r/installed.txt; printf %s $(pin search raw_sha256) > $data/search/$s/installed.txt; chown -R $owner:$owner $data; restorecon -R $data"
adb shell cmd package compile -m speed -f $app | tail -1   # as the phone does by itself after a few nights
adb shell svc power stayon true; adb shell wm dismiss-keyguard; adb shell settings put global hide_error_dialogs 0
adb logcat -G 16M; adb logcat -c
go() { echo "== $1"; timeout "$2" adb shell am instrument -w -r -e class "$app.OneDrive#$1" $app.test/androidx.test.runner.AndroidJUnitRunner > "$out/$1.txt" 2>&1; tail -c 300 "$out/$1.txt"; adb pull $data/lab/log.jsonl "$out/log.jsonl" >/dev/null; }
go a_ready 120
start() { adb shell am start -W -n $main | tr -d '\r' | sed -n 's/^TotalTime: //p'; }
for _ in $(seq ${STARTS:-8}); do adb shell am force-stop $app; sleep 2; echo "cold $(start)"; sleep 5; done | tee "$out/starts.txt"
for _ in $(seq ${STARTS:-8}); do adb shell input keyevent BACK; sleep 1.5; echo "warm $(start)"; sleep 1; adb shell input keyevent HOME; sleep 1.5; echo "hot $(start)"; sleep 1; done | tee -a "$out/starts.txt"
adb logcat -d -s LAB:I | tr -d '\r' | sed -n 's/.*ready \([0-9]*\)$/ready \1/p' | tee -a "$out/starts.txt"
case "${ONLY:-all}" in *still*|all) go b_still 900;; esac
case "${ONLY:-all}" in *drive*|all)
  adb shell dumpsys gfxinfo $app reset >/dev/null
  ( sleep ${SHOT:-200}; adb exec-out screencap -p > "$out/screen1.png"; adb shell dumpsys gfxinfo $app > "$out/gfx.txt"; sleep 200; adb exec-out screencap -p > "$out/screen2.png"; adb shell dumpsys gfxinfo $app > "$out/gfx2.txt" ) &
  go c_drive 2000; sleep 1; go d_again 900; adb exec-out screencap -p > "$out/screen3.png"; wait;;
esac
adb shell sha256sum $data/routing/$r/uk.dmcore $data/search/$s/uk.dmsearch | tr -d '\r' > "$out/after.sha"; (cd "$core" && sha256sum uk.dmcore) > "$out/before.sha"; sha256sum "$search" >> "$out/before.sha"
adb logcat -d -b crash | tr -d '\r' > "$out/crash.txt"; adb logcat -d -v time | grep -E "AndroidRuntime|ANR in|LAB|DriveMate|TextToSpeech|libc.*Fatal" | tail -400 > "$out/logcat.txt"
adb shell dumpsys activity exit-info $app > "$out/exits.txt"
adb shell pm list packages | grep -i tts >> "$out/logcat.txt"; exit 0
