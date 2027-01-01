#!/usr/bin/env bash
set -euo pipefail
api="$1"
out="$2"
mkdir -p "$out"
sdk="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-}}"
[[ -n "$sdk" ]]
export ANDROID_HOME="$sdk" ANDROID_SDK_ROOT="$sdk"
export PATH="$sdk/platform-tools:$sdk/emulator:$sdk/cmdline-tools/latest/bin:$PATH"
image="system-images;android-${api};google_apis;x86_64"
set +o pipefail
yes | sdkmanager --licenses > "$out/sdk-licenses.log" 2>&1
set -o pipefail
sdkmanager --install "platform-tools" "emulator" "$image" 2>&1 | tee "$out/sdk-install.log"
sdkmanager --list_installed > "$out/sdk-installed.txt"
[[ -e /dev/kvm ]] || { echo "KVM missing, no unbounded software fallback"; exit 2; }
# Standard GitHub runner grants access using udev/KVM group; confirm rather than assume.
if [[ ! -r /dev/kvm || ! -w /dev/kvm ]]; then
  sudo chmod 0666 /dev/kvm
fi
emulator -accel-check > "$out/accel-check.txt"
printf 'no\n' | avdmanager create avd --force -n dm_cleanroom -k "$image" --device pixel_6
# Distinct fresh VM per shard; never restore an app-state snapshot.
emulator -avd dm_cleanroom -port 5554 -no-window -no-audio -no-boot-anim \
  -no-snapshot -gpu swiftshader -accel on -memory 3072 -cores 2 > "$out/emulator.log" 2>&1 &
pid=$!
echo "$pid" > "$out/emulator.pid"
export ANDROID_SERIAL=emulator-5554
# Clean up runner process even on a failed or timed-out check.
trap 'adb -s emulator-5554 emu kill >/dev/null 2>&1 || true; kill "$pid" 2>/dev/null || true' EXIT
deadline=$((SECONDS+300))
until [[ "$(adb -s emulator-5554 shell getprop sys.boot_completed 2>/dev/null | tr -d '\r')" == 1 ]]; do
  if (( SECONDS >= deadline )) || ! kill -0 "$pid" 2>/dev/null; then
    echo "Emulator failed to boot within 300 seconds" >&2; exit 2
  fi
  sleep 5
done
adb -s emulator-5554 shell input keyevent 82
adb -s emulator-5554 shell settings put global window_animation_scale 0
adb -s emulator-5554 shell settings put global transition_animation_scale 0
adb -s emulator-5554 shell settings put global animator_duration_scale 0
shift 2
"$@"
