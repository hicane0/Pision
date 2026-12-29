#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later

# Builds Pision's OpenXR host (app/xr/jni) into build/xr: libpisionxr.so, and beside it the
# Khronos OpenXR loader for Android (libopenxr_loader.so, Apache-2.0 OR MIT), which
# scripts/build-apk.sh packs when build/xr is there. The loader comes from Maven Central as the
# Khronos group publishes it, pinned by version and SHA-256, into work/openxr (git-ignored),
# headers included.
set -e
cd "$(dirname "$0")/.."
SDK="${ANDROID_HOME:-$HOME/dev/env/android-sdk}"
[ -d "$SDK" ] || SDK="$HOME/Library/Android/sdk"
NDK="${ANDROID_NDK:-$SDK/ndk/29.0.14206865}"
CC="$NDK/toolchains/llvm/prebuilt/$(ls "$NDK/toolchains/llvm/prebuilt" | head -1)/bin/aarch64-linux-android29-clang"
[ -x "$CC" ] || { echo "build-xr.sh: no NDK clang at $CC" >&2; exit 1; }

VERSION=1.1.65
SHA256=a298c326085b09181c85235fb04d37510939bd30938ed4322c093c09780e8643
W=work/openxr
AAR="$W/openxr_loader_for_android-$VERSION.aar"
if [ ! -f "$W/$VERSION/jni/arm64-v8a/libopenxr_loader.so" ]; then
  mkdir -p "$W"
  if [ ! -f "$AAR" ]; then
    curl -sSfL -o "$AAR.part" \
      "https://repo1.maven.org/maven2/org/khronos/openxr/openxr_loader_for_android/$VERSION/openxr_loader_for_android-$VERSION.aar"
    mv "$AAR.part" "$AAR"
  fi
  got="$(shasum -a 256 "$AAR" 2>/dev/null || sha256sum "$AAR")"
  [ "${got%% *}" = "$SHA256" ] || { echo "build-xr.sh: $AAR does not match its SHA-256" >&2; rm -f "$AAR"; exit 1; }
  rm -rf "$W/$VERSION" && mkdir -p "$W/$VERSION"
  unzip -q "$AAR" -d "$W/$VERSION"
fi
L="$W/$VERSION"
O=build/xr
rm -rf "$O" && mkdir -p "$O"
# No log line of ours tells a value of the hands, the gaze or the head (host_test looks at the printed ones).
python3 scripts/check-log-values.py
# And none is missing in the logs a user shares.
python3 tests/host/log_tags_test.py
python3 scripts/check-log-tags.py
# The host's pointing and frame waits, checked on this computer first.
# Keep each compile on its own: set -e does not catch a failure on the left of &&.
cc -O1 -Wall -o "$O/ray_test" app/xr/tests/ray_test.c -lm
"$O/ray_test"
cc -O1 -Wall -o "$O/vision_test" app/xr/tests/vision_test.c -lm
"$O/vision_test"
cc -O1 -Wall -o "$O/buttons_test" app/xr/tests/buttons_test.c -lm
"$O/buttons_test"
cc -O1 -Wall -o "$O/room_test" app/xr/tests/room_test.c -lm
"$O/room_test"
cc -O1 -Wall -o "$O/scene_test" app/xr/tests/scene_test.c -lm
"$O/scene_test"
cc -O1 -Wall -o "$O/hang_test" app/xr/tests/hang_test.c -lm
"$O/hang_test"
cc -O1 -Wall -o "$O/gaze_check_test" app/xr/tests/gaze_check_test.c -lm
"$O/gaze_check_test"
cc -O1 -Wall -o "$O/sync_test" app/xr/tests/sync_test.c -lpthread
"$O/sync_test"
cc -O1 -Wall -o "$O/wait_test" app/xr/tests/wait_test.c
"$O/wait_test"
cc -O1 -Wall -o "$O/split_test" app/xr/tests/split_test.c
"$O/split_test"
cc -O1 -Wall -o "$O/marker_test" app/xr/tests/marker_test.c
"$O/marker_test"
cc -O1 -Wall -o "$O/slow_test" app/xr/tests/slow_test.c
"$O/slow_test"
cc -O1 -Wall -o "$O/guard_test" app/xr/tests/guard_test.c -lm
"$O/guard_test"
cc -std=gnu11 -O1 -Wall -o "$O/directoffertest" tests/host/directoffertest.c
"$O/directoffertest"
cc -std=gnu11 -O1 -Wall -o "$O/displayslowtest" tests/host/displayslowtest.c
"$O/displayslowtest"
c++ -std=c++17 -O1 -Wall -o "$O/displayslowwaittest" tests/host/displayslowwaittest.cpp -lpthread
"$O/displayslowwaittest"
# The whole host, against a runtime and a visionOS that are none (Android's headers from the NDK).
cc -O1 -Wall -Wno-availability -idirafter "$NDK/toolchains/llvm/prebuilt/$(ls "$NDK/toolchains/llvm/prebuilt" | head -1)/sysroot/usr/include" \
  -I "$L/prefab/modules/headers/include" -o "$O/host_test" app/xr/tests/host_test.c -lm -lpthread
"$O/host_test"
cp "$L/jni/arm64-v8a/libopenxr_loader.so" "$O/"
"$CC" -O2 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -shared -fPIC -fvisibility=hidden \
  -I "$L/prefab/modules/headers/include" -o "$O/libpisionxr.so" app/xr/jni/xr_host.c \
  -L "$O" -lopenxr_loader -lvulkan -landroid -llog -ldl -lm \
  -Wl,-z,max-page-size=16384
# The same for tests nobody wears (PISION_UNWORN_TEST=1 of build-apk.sh): it ends as soon as the headset is moved.
mkdir -p "$O/unworn"
"$CC" -O2 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -shared -fPIC -fvisibility=hidden \
  -I "$L/prefab/modules/headers/include" -o "$O/unworn/libpisionxr.so" app/xr/tests/unworn_guard.c \
  -Wl,--wrap=xrWaitFrame -L "$O" -lopenxr_loader -lvulkan -landroid -llog -ldl -lm \
  -Wl,-z,max-page-size=16384
{
  echo "== Khronos OpenXR loader for Android $VERSION (libopenxr_loader.so)"
  cat "$L/META-INF/LICENSE"
  echo
} > "$O/LICENSES.txt"
rm -f "$O/ray_test" "$O/vision_test" "$O/buttons_test" "$O/sync_test" "$O/wait_test" "$O/split_test" "$O/room_test" "$O/scene_test" "$O/gaze_check_test" \
  "$O/directoffertest" "$O/marker_test" "$O/hang_test" "$O/slow_test" "$O/guard_test" "$O/displayslowtest" "$O/displayslowwaittest" \
  "$O/host_test"
ls -l "$O"
