#!/usr/bin/env bash
set -euo pipefail
api="$1"
out="$2"
mkdir -p "$out"
sdk="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-}}"
[[ -n "$sdk" ]]
export ANDROID_HOME="$sdk" ANDROID_SDK_ROOT="$sdk"
export PATH="$sdk/platform-tools:$sdk/emulator:$sdk/cmdline-tools/latest/bin:$PATH"
# avdmanager and emulator must agree on the user/AVD registry. CI runners
# can carry different Android-home variables; use an explicit fresh one.
avd_root="$(mktemp -d "${RUNNER_TEMP:-/tmp}/dm-avd.XXXXXX")"
export ANDROID_USER_HOME="$avd_root/user"
export ANDROID_EMULATOR_HOME="$ANDROID_USER_HOME"
export ANDROID_AVD_HOME="$avd_root/avd"
unset ANDROID_SDK_HOME
mkdir -p "$ANDROID_USER_HOME" "$ANDROID_AVD_HOME"
printf 'ANDROID_USER_HOME=%s\nANDROID_EMULATOR_HOME=%s\nANDROID_AVD_HOME=%s\n'   "$ANDROID_USER_HOME" "$ANDROID_EMULATOR_HOME" "$ANDROID_AVD_HOME" > "$out/avd-paths.txt"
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
printf 'no\n' | avdmanager create avd --force -n dm_cleanroom -k "$image"   --device pixel_6 --path "$ANDROID_AVD_HOME/dm_cleanroom.avd" 2>&1 | tee "$out/avd-create.txt"
# Fail fast with diagnosis instead of hiding immediate emulator startup exit.
find "$avd_root" -maxdepth 3 -type f -print > "$out/avd-files.txt"
if [[ ! -f "$ANDROID_AVD_HOME/dm_cleanroom.ini" && -f "$ANDROID_AVD_HOME/dm_cleanroom.avd/config.ini" ]]; then
  # Register the explicitly created AVD when avdmanager chose another
  # registry. Do not fabricate a device if its config was not created.
  printf 'avd.ini.encoding=UTF-8\npath=%s\ntarget=android-%s\n'     "$ANDROID_AVD_HOME/dm_cleanroom.avd" "$api" > "$ANDROID_AVD_HOME/dm_cleanroom.ini"
fi
[[ -s "$ANDROID_AVD_HOME/dm_cleanroom.avd/config.ini" && -s "$ANDROID_AVD_HOME/dm_cleanroom.ini" ]] || {
  echo "AVD config/registration absent after avdmanager"; cat "$out/avd-files.txt"; exit 2; }
cat "$ANDROID_AVD_HOME/dm_cleanroom.ini" > "$out/avd-registry.txt"
emulator -list-avds | tee "$out/avd-list.txt"
grep -Fxq dm_cleanroom "$out/avd-list.txt" || { echo "emulator still cannot resolve AVD"; exit 2; }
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
    if ! kill -0 "$pid" 2>/dev/null; then
      echo "Emulator process exited before boot" >&2
    else echo "Emulator boot deadline exceeded (300 seconds)" >&2; fi
    adb devices -l > "$out/adb-devices.txt" 2>&1 || true
    tail -n 80 "$out/emulator.log" >&2 || true
    exit 2
  fi
  sleep 5
done
adb -s emulator-5554 shell input keyevent 82
adb -s emulator-5554 shell settings put global window_animation_scale 0
adb -s emulator-5554 shell settings put global transition_animation_scale 0
adb -s emulator-5554 shell settings put global animator_duration_scale 0
shift 2
"$@"
