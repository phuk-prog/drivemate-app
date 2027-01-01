#!/usr/bin/env bash
set -euo pipefail
out="$1"
mkdir -p "$out"
out="$(realpath "$out")"
sdk="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-}}"
[[ -n "$sdk" ]] || { echo "Android SDK root unavailable"; exit 2; }
export ANDROID_HOME="$sdk" ANDROID_SDK_ROOT="$sdk"
sdkmanager="$sdk/cmdline-tools/latest/bin/sdkmanager"
[[ -x "$sdkmanager" ]] || { echo "sdkmanager missing: $sdkmanager"; exit 2; }
# Install the production compile platform/toolchain from this revision, not
# whichever SDK happens to be present on a runner. Fail visibly if unavailable.
set +o pipefail
yes | "$sdkmanager" --licenses > "$out/sdk-licenses.log" 2>&1
set -o pipefail
"$sdkmanager" --list_installed > "$out/sdk-before.txt"
"$sdkmanager" 'platform-tools' 'platforms;android-37.2' 'ndk;30.0.16248370' 'cmake;4.1.2' 2>&1 | tee "$out/sdk-install.log"
"$sdkmanager" --list_installed > "$out/sdk-after.txt"
{ git rev-parse HEAD; java -version; bash ./gradlew --version; } > "$out/build-environment.txt" 2>&1
# One universal debug build, no legacy tests, no release-signing credentials.
bash ./gradlew :app:assembleDebug --no-daemon --stacktrace 2>&1 | tee "$out/gradle.log"
mapfile -t apks < <(find app/build/outputs/apk/debug -type f -name '*.apk')
[[ ${#apks[@]} == 1 ]] || { echo "Expected exactly one debug APK, found ${#apks[@]}"; exit 2; }
cp "${apks[0]}" "$out/drivemate-debug.apk"
cd "$out"
sha256sum drivemate-debug.apk > apk.sha256
python3 - <<'PY'
import zipfile
with zipfile.ZipFile("drivemate-debug.apk") as z:
    if not any(n.startswith("lib/x86_64/") and n.endswith(".so") for n in z.namelist()):
        raise SystemExit("No x86_64 native libraries: cannot exercise product JNI on emulator")
PY
analyzer="$sdk/cmdline-tools/latest/bin/apkanalyzer"
{
  "$analyzer" manifest application-id drivemate-debug.apk
  "$analyzer" manifest version-name drivemate-debug.apk
  "$analyzer" manifest version-code drivemate-debug.apk
  "$analyzer" manifest min-sdk drivemate-debug.apk
  "$analyzer" manifest target-sdk drivemate-debug.apk
} > apk-identity.txt
[[ "$(head -n1 apk-identity.txt)" == "com.drivemate.app" ]]
signer="$(find "$sdk/build-tools" -mindepth 2 -maxdepth 2 -name apksigner -type f | sort -V | tail -n1)"
[[ -n "$signer" ]]
"$signer" verify --print-certs drivemate-debug.apk > debug-signature.txt
