#!/usr/bin/env bash
# SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
# SPDX-License-Identifier: GPL-3.0-or-later

# Fast native loop for Android: rebuilds libyuzu-android.so with ninja (no Gradle), pushes it to
# the device and restarts the app, which loads it in place of the APK's copy (debuggable builds
# only, see NativeLibrary.loadDevelopmentLibrary). Changes to Kotlin, resources or the manifest
# still need a Gradle build and an install, which also retires the pushed library.
#
# Needs one Gradle build of the same variant first, for the CMake build folder.
#
#   tools/android-push-native.sh            build, push, restart the app
#   tools/android-push-native.sh --no-start build and push only
#   tools/android-push-native.sh --remove   delete the pushed library (back to the APK's)
#
# Environment: ANDROID_SERIAL picks the device; EGL_PACKAGE the app id
# (default dev.eglantine.emulator.relWithDebInfo); EGL_BUILD_TYPE the CMake variant folder
# (default RelWithDebInfo).

set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
package=${EGL_PACKAGE:-dev.eglantine.emulator.relWithDebInfo}
build_type=${EGL_BUILD_TYPE:-RelWithDebInfo}
remote_dir=/sdcard/Android/data/$package/files/dev
remote=$remote_dir/libyuzu-android.so
activity=org.yuzu.yuzu_emu.ui.main.MainActivity

start=1
case "${1:-}" in
    --no-start) start=0 ;;
    --remove)
        adb shell rm -f "$remote"
        echo "Removed $remote: the app loads the APK's library again."
        exit 0
        ;;
    "") ;;
    *) sed -n '5,19p' "$0"; exit 1 ;;
esac

# The most recently configured arm64 build folder of this variant.
build_dir=$(ls -td "$root"/src/android/app/.cxx/"$build_type"/*/arm64-v8a 2>/dev/null | head -1)
if [[ -z "$build_dir" || ! -f "$build_dir/build.ninja" ]]; then
    echo "No CMake build folder under src/android/app/.cxx/$build_type: run one Gradle build first." >&2
    exit 1
fi
cache_value() { grep -m1 "^$1:" "$build_dir/CMakeCache.txt" | cut -d= -f2-; }
ninja=$(cache_value CMAKE_MAKE_PROGRAM)
strip=$(cache_value CMAKE_STRIP)
library=$(cache_value CMAKE_LIBRARY_OUTPUT_DIRECTORY)/libyuzu-android.so

log=$(mktemp -t android-push-native)
stripped=$(mktemp -t libyuzu-android)
trap 'rm -f "$log" "$stripped"' EXIT

t0=$(date +%s)
if ! "$ninja" -C "$build_dir" yuzu-android > "$log" 2>&1; then
    grep -vE '^\[[0-9]+/[0-9]+\] ' "$log" | tail -40 >&2
    exit 1
fi
t1=$(date +%s)

# Debug info is most of the file (435 of 485 MB): keep the symbols for backtraces.
"$strip" --strip-debug -o "$stripped" "$library"

adb shell mkdir -p "$remote_dir"
adb push -q "$stripped" "$remote"
# Newer than the installed APK, or the app ignores it.
adb shell touch "$remote"
t2=$(date +%s)
echo "Built in $((t1 - t0)) s, pushed $(($(wc -c < "$stripped") / 1048576)) MiB in $((t2 - t1)) s."

if [[ $start -eq 1 ]]; then
    adb shell am force-stop "$package"
    adb shell am start -n "$package/$activity" > /dev/null
    echo "Restarted $package."
fi
