#!/usr/bin/env bash
# app_lane.sh APK CORE_DIR SEARCH_FILE BATCH.jsonl OUT.json
#
# The real app on one emulator: starts, memory, crashes, then ONE local drive with a pretend GPS.
# Each emulator is its own GitHub job, so as many run side by side as GitHub allows. Needs an image that gives root (google_apis, not google_play).
# An emulator has no phone's chip: its times and frame rates show that something got worse, not that a phone meets the target.
set -euo pipefail
apk=$1 core=$2 search=$3 batch=$4 out=$5; app=com.drivemate.app; main=$app/.MainActivity
here=$(cd "$(dirname "$0")" && pwd); repo=${REPO:?the folder of drivemate-app}
pin() { python3 -c "import json;print(json.load(open('$repo/data-versions.json'))['$1']['$2'])"; }
adb root >/dev/null; adb wait-for-device
adb install -r -g "$apk" >/dev/null
adb shell appops set $app android:mock_location allow || true
# The maps go in as if the app had fetched them itself: 2 GB once, not once for every emulator over the net.
data=/data/data/$app/files; owner=$(adb shell stat -c %U /data/data/$app | tr -d '\r')
r=$(pin routing_core release); s=$(pin search release)
adb shell mkdir -p $data/routing/$r $data/search/$s
adb push "$core/uk.dmcore" "$core/uk.dmcore.ways" $data/routing/$r/ >/dev/null
adb push "$search" $data/search/$s/uk.dmsearch >/dev/null
adb shell "printf %s $(pin routing_core manifest_sha256) > $data/routing/$r/installed.txt; printf %s $(pin search raw_sha256) > $data/search/$s/installed.txt; chown -R $owner:$owner $data; restorecon -R $data"
adb logcat -c
start() { adb shell am start -W -n $main | tr -d '\r' | sed -n 's/^TotalTime: //p'; }
cold=() warm=() hot=()
for _ in $(seq 10); do adb shell am force-stop $app; sleep 2; cold+=("$(start)"); done
for _ in $(seq 10); do adb shell input keyevent BACK; sleep 1; warm+=("$(start)"); adb shell input keyevent HOME; sleep 1; hot+=("$(start)"); done
python3 "$here/app_drives.py" "$batch" "$out" "${cold[*]}" "${warm[*]}" "${hot[*]}"
