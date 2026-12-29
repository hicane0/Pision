#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later

# Builds ikernel for Android arm64 into build/android. PISION_RELEASE=1 builds it once more for a package for
# others (scripts/build-apk.sh), into build/android-release: the same, but no path of this machine is in it.
set -e
cd "$(dirname "$0")/.."
SDK="${ANDROID_HOME:-$HOME/dev/env/android-sdk}"
NDK="${ANDROID_NDK:-$SDK/ndk/29.0.14206865}"
O=build/android
FLAGS=
if [ "$PISION_RELEASE" = 1 ]; then
  O=build/android-release
  . scripts/release-paths.sh
  FLAGS="$(release_c_flags "$PWD=/pision" "$NDK=/ndk") -DPISION_RELEASE"  # TEMPORARY: no --gpu-one-lane (kernel/gpu.h)
fi
cmake -S . -B $O -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo ${FLAGS:+"-DCMAKE_CXX_FLAGS=$FLAGS" "-DCMAKE_ASM_FLAGS=$FLAGS"} \
  -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-33 >/dev/null
cmake --build $O
