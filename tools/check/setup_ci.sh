#!/usr/bin/env bash
# What the checks need on GitHub's machine: Android's parts, a build tool, and OpenStreetMap's.
set -euo pipefail
yes | "$ANDROID_HOME/cmdline-tools/latest/bin/sdkmanager" --licenses > /dev/null || true
"$ANDROID_HOME/cmdline-tools/latest/bin/sdkmanager" "platforms;android-37.2" "ndk;30.0.16248370" "cmake;4.1.2" > /dev/null
sudo apt-get update -q && sudo apt-get install -y -q ninja-build zlib1g-dev osmium-tool > /dev/null
python3 -m pip install --quiet --break-system-packages "osmium>=4"
