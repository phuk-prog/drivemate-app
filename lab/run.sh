#!/usr/bin/env bash
# run.sh APK TEST_APK CORE_DIR SEARCH_FILE MAP.pmtiles MAP_ID OUT_DIR
# On an emulator that gives root: puts the app and its maps in, then the one category of lab/plan.tsv that CATEGORY says
# (OneDrive.kt). A drive is in two halves, with the app killed in between. It judges nothing. No -e: what can still be learnt after a part has failed is learnt.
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
adb shell "wm size; wm density; getprop ro.build.version.release; dumpsys display | grep -m3 -oE '(fps|refreshRate|vsyncRate)[ =][0-9.]+'" | tee "$out/phone.txt"   # is it a Pixel 11: 1080x2424, 420, 17, 120
adb logcat -G 16M; adb logcat -c
go() { echo "== $1"; timeout "$2" adb shell am instrument -w -r -e faults "${3:-yes}" -e class "$app.OneDrive#$1" $app.test/androidx.test.runner.AndroidJUnitRunner > "$out/$1.txt" 2>&1; tail -c 300 "$out/$1.txt"; adb pull $data/lab/log.jsonl "$out/log.jsonl" >/dev/null; }
go a_ready 120
start() { adb shell am start -W -n $main | tr -d '\r' | sed -n 's/^TotalTime: //p'; }
starts() {
  for _ in $(seq 20); do adb shell am force-stop $app; sleep 2; echo "cold $(start)"; sleep 5; done | tee "$out/starts.txt"
  for _ in $(seq 20); do adb shell input keyevent BACK; sleep 1.5; echo "warm $(start)"; sleep 1; adb shell input keyevent HOME; sleep 1.5; echo "hot $(start)"; sleep 1; done | tee -a "$out/starts.txt"
  adb logcat -d -s LAB:I | tr -d '\r' | sed -n 's/.*ready \([0-9]*\)$/ready \1/p' | tee -a "$out/starts.txt"
}
drive() { # faults: yes or no
  adb shell dumpsys gfxinfo $app reset >/dev/null
  ( sleep 200; adb exec-out screencap -p > "$out/screen1.png"; adb shell dumpsys gfxinfo $app > "$out/gfx.txt" ) &
  go c_drive 2000 "$1"; sleep 1; go d_again 900 "$1"; adb exec-out screencap -p > "$out/screen2.png"; wait
}
case "${CATEGORY:?a number of lab/plan.tsv, 7 to 9, or 11}" in
  7) starts; go b_opening 900;;
  8) adb shell dumpsys gfxinfo $app reset >/dev/null; go b_map 900; go b_moving 300; adb shell dumpsys gfxinfo $app > "$out/gfx.txt"; adb exec-out screencap -p > "$out/screen1.png";;
  9) go b_faults 900; drive yes;;
  11) go b_times 900; drive no;;
  *) echo "Not for an emulator: $CATEGORY"; exit 2;;
esac
adb shell sha256sum $data/routing/$r/uk.dmcore $data/search/$s/uk.dmsearch | tr -d '\r' > "$out/after.sha"; (cd "$core" && sha256sum uk.dmcore) > "$out/before.sha"; sha256sum "$search" >> "$out/before.sha"
adb logcat -d -b crash | tr -d '\r' > "$out/crash.txt"; adb logcat -d -v time | grep -E "AndroidRuntime|ANR in|LAB|DriveMate|TextToSpeech|libc.*Fatal" | tail -400 > "$out/logcat.txt"
adb shell dumpsys activity exit-info $app > "$out/exits.txt"
adb shell pm list packages | grep -i tts >> "$out/logcat.txt"; exit 0
