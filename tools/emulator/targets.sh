#!/usr/bin/env bash
# targets.sh PART: one part of the measuring of the real app on an emulator (each part has a machine to itself). Prints lines beginning with T.
set -u
PART=$1
PKG=com.drivemate.app
fix() { adb emu geo fix "$1" "$2" > /dev/null 2>&1 || true; }
adb install -r app/build/outputs/apk/debug/app-debug.apk
adb install -r app/build/outputs/apk/androidTest/debug/app-debug-androidTest.apk
adb shell getprop ro.product.cpu.abi; adb shell nproc; adb shell cat /proc/meminfo | head -1
(while true; do fix "$(awk -v r=$RANDOM 'BEGIN{printf "%.5f",-2.105-r%5*0.00001}')" 53.517; sleep 1; done) & FIXES=$!
measure() {
for t in "$@"; do
  echo "== $t"; adb logcat -c || true
  timeout 900 adb shell am instrument -w -e class "$PKG.TargetsTest#$t" "$PKG.test/androidx.test.runner.AndroidJUnitRunner" | tail -25
  adb logcat -d | grep -E "FATAL EXCEPTION|Fatal signal|ANR in com.drivemate" && echo "T	1G.1	CRASH or freeze in $t" && { adb logcat -d | grep TARGETS | tail -5; adb logcat -b crash -d | grep -E "DEBUG|signal|backtrace|#[0-9][0-9]" | head -50; }
done
adb exec-out run-as $PKG cat files/targets.tsv; adb shell run-as $PKG rm -f files/targets.tsv
echo "PICTURE drive $(adb exec-out run-as $PKG cat files/shot.jpg | base64 -w 0)"
}
whole() {
echo "== the app's own whole-app tests"
timeout 900 adb shell am instrument -w -e notClass "$PKG.TargetsTest" "$PKG.test/androidx.test.runner.AndroidJUnitRunner" | tail -30
adb exec-out run-as $PKG cat files/score.tsv
}
recovery() {
echo "== closed in the middle of a drive"
timeout 300 adb shell am instrument -w -e class "$PKG.TargetsTest#j_leave_a_drive" "$PKG.test/androidx.test.runner.AndroidJUnitRunner" | tail -5
adb exec-out run-as $PKG cat files/targets.tsv
kill $FIXES 2>/dev/null
(while true; do fix -2.10360 53.51760; sleep 1; done) & FIXES=$!
# The small build people install, over the same data.
adb install -r app/build/outputs/apk/phone/app-x86_64-phone.apk
adb shell am force-stop $PKG; sleep 2
echo "T	1G.10	closed, opened again, until the drive is under way: $(adb shell 'a=$(date +%s%N); am start -n com.drivemate.app/.MainActivity > /dev/null; n=0; while ! dumpsys activity services com.drivemate.app | grep -q "isForeground=true"; do n=$((n+1)); [ $n -gt 400 ] && echo never && break; sleep 0.02; done; b=$(date +%s%N); echo $(( (b-a)/1000000 )) ms')"
sleep 3; adb shell uiautomator dump /sdcard/r.xml > /dev/null 2>&1; echo "T	1G.10	on the screen then: $(adb shell cat /sdcard/r.xml | grep -o 'content-desc="End drive"\|text="Where to?"' | head -1)"
adb shell am force-stop $PKG
# Only the test build lets the kept drive be taken away.
adb install -r app/build/outputs/apk/debug/app-debug.apk; adb shell run-as $PKG rm -f files/trip.json files/trip.json.bak; adb shell run-as $PKG ls files
adb install -r app/build/outputs/apk/phone/app-x86_64-phone.apk
sleep 2
starts() { # name, how
  local all=""
  for k in 1 2 3 4 5 6 7 8 9 10; do
    case $2 in cold) adb shell am force-stop $PKG; sleep 2;; warm) adb shell input keyevent 4; adb shell input keyevent 4; sleep 2;; hot) adb shell input keyevent 3; sleep 2;; esac
    all="$all $(adb shell am start -W -a android.intent.action.MAIN -c android.intent.category.LAUNCHER -n $PKG/.MainActivity | sed -n 's/^TotalTime: \([0-9]*\).*/\1/p')"
  done
  echo "T	$1	$2, $3:$all ms"
  adb logcat -d | grep -E "am_proc_died|am_kill|Displayed com.drivemate|Killing.*drivemate|GC freed|Skipped .* frames" | tail -4
  case $2 in cold) adb shell am force-stop $PKG; sleep 2;; warm) adb shell input keyevent 4; adb shell input keyevent 4; sleep 2;; hot) adb shell input keyevent 3; sleep 2;; esac
  adb shell pidof $PKG; adb shell am start -W -a android.intent.action.MAIN -c android.intent.category.LAUNCHER -n $PKG/.MainActivity
}
starts 1A.1 cold "as installed"
adb shell cmd package compile -m speed-profile -f $PKG | tail -1; starts 1A.1 cold "after Android has made it ready overnight"
starts 1A.2 warm "same"; starts 1A.2 hot "same"
sleep 20
echo "T	1G.6	Home, map standing still: $(adb shell dumpsys meminfo $PKG | grep -E 'TOTAL PSS' | head -1)"
adb shell dumpsys activity services $PKG | grep -c "isForeground=true"
adb shell input keyevent 3; sleep 45
echo "T	1H.7	away from the app for 45 s with no drive, GPS asked for by it: $(adb shell dumpsys location | sed -n '/gps provider:/,/^  [a-z]* provider:/p' | grep -c "$PKG.*@\|$PKG.*Request") lines"
adb shell dumpsys location | sed -n '/gps provider/,/fused provider/p' | grep -i "drivemate\|registrations\|listeners\|service:" | head -12
}
taps() {
adb install -r app/build/outputs/apk/phone/app-x86_64-phone.apk
for p in ACCESS_FINE_LOCATION ACCESS_COARSE_LOCATION POST_NOTIFICATIONS; do adb shell pm grant $PKG android.permission.$p; done
adb shell am start -W -a android.intent.action.MAIN -c android.intent.category.LAUNCHER -n $PKG/.MainActivity | grep TotalTime; sleep 5
echo "== random taps"
adb logcat -c || true
adb shell monkey -p $PKG --pct-syskeys 0 --pct-appswitch 2 --throttle 60 --ignore-crashes --ignore-timeouts --ignore-security-exceptions -s 42 5000 > monkey.log 2>&1
echo "T	1G.1	5,000 random taps and swipes: $(grep -c '// CRASH' monkey.log) crashes, $(grep -c 'NOT RESPONDING' monkey.log) freezes; $(tail -1 monkey.log)"
adb logcat -d | grep -E -A12 "FATAL EXCEPTION|Fatal signal|ANR in com.drivemate" | head -60
}
heap() {
measure k_memory_parts
adb root; sleep 5; adb wait-for-device
adb shell "setprop wrap.$PKG 'LIBC_DEBUG_MALLOC_OPTIONS=backtrace=24'"
adb shell am force-stop $PKG
timeout 600 adb shell am instrument -w -e class "$PKG.TargetsTest#l_heap_dumps" "$PKG.test/androidx.test.runner.AndroidJUnitRunner" | tail -5
adb shell ls -la /data/local/tmp/; adb pull /data/local/tmp/h1.txt; adb pull /data/local/tmp/h2.txt
SO=$(find apks -path '*x86_64*' -name libdrivemate_jni.so | head -1); python3 tools/emulator/heap.py h1.txt h2.txt app/build/outputs/apk/debug/app-debug.apk "$SO"
}
crash() {
for k in 1 2 3 4 5 6 7 8; do adb shell pm clear $PKG > /dev/null; echo "try $k"; measure a_search; done
}
case $PART in
  heap) heap ;;
  crash) crash ;;
  search) measure a_search ;;
  drive) measure b_routes_and_no_signal c_drive_once_a_second e_heat ;;
  map) measure f_map_offscreen g_car_screen i_first_fix ;;
  voice) measure d_voice_and_music ;;
  long) measure h_long_drive; adb logcat -d -s GLCOUNT | head -60 ;;
  whole) whole ;;
  recovery) recovery ;;
  taps) taps ;;
esac
kill $FIXES 2>/dev/null
echo "== done"
exit 0
