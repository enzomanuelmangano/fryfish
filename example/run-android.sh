#!/bin/bash
# Installs the example app on the running emulator and waits for its checks.
set -euo pipefail
cd "$(dirname "$0")"
adb install -r android/app/build/outputs/apk/release/app-release.apk
adb reverse tcp:8199 tcp:8199
node listen.mjs &
listener=$!
sleep 2
adb shell am start -n com.fryfish.example/.MainActivity
wait $listener || { adb logcat -d | grep -E "ReactNativeJS|AndroidRuntime|fryfish|Fryfish" | tail -60; exit 1; }
