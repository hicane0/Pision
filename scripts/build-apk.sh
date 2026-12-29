#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later

# Builds the Android app (app/) into build/apk/idroid.apk with the SDK's command line
# tools (no Gradle). The app carries ikernel (build/android/ikernel, scripts/build.sh) as
# a native library: the one place in a package an app may execute a file from.
# Debuggable, so that run-as can put the firmware into its data directory.
#
# PISION_RELEASE=1 (Pision) builds a package for others, into build/apk-release: not debuggable, no extras for tests
# and no way to the developer's settings for other apps, no path of this machine, every part of visionOS's there, from
# a clean tree. It needs the parts of the same name: PISION_RELEASE=1 scripts/build.sh, and scripts/build-gpu.sh lib host.
# The key is an input, and there is no default: PISION_KEYSTORE (a file), PISION_KEY_ALIAS and the password in
# PISION_KEYSTORE_PASS (and PISION_KEY_PASS, where the key has another). Without them the package stays unsigned.
# PISION_LABEL gives the app another name in the headset, for a test beside the one that is installed.
set -e
cd "$(dirname "$0")/.."
if [ "$PISION_RELEASE" = 1 ]; then
  scripts/check-release.sh before
fi
SDK="${ANDROID_HOME:-$HOME/dev/env/android-sdk}"
JAR="$SDK/platforms/android-37.0/android.jar"
[ -f "$JAR" ] || JAR="$SDK/platforms/android-37/android.jar"
[ -f "$JAR" ] || { echo "Install Android SDK Platform 37" >&2; exit 1; }
BT_VERSION=
if [ -d "$SDK/build-tools" ]; then
  BT_VERSION="$(ls "$SDK/build-tools" | sort -V | tail -1)"
fi
[ -n "$BT_VERSION" ] || { echo "build-apk.sh: install Android SDK Build-Tools under $SDK/build-tools" >&2; exit 1; }
BT="$SDK/build-tools/$BT_VERSION"
# The Windows SDK ships Java wrappers as .bat and native tools as .exe.
tool() {
  for cand in "$BT/$1" "$BT/$1.bat" "$BT/$1.exe"; do
    if [ -f "$cand" ]; then printf '%s\n' "$cand"; return 0; fi
  done
  echo "build-apk.sh: missing $1 in $BT; install or repair Android SDK Build-Tools" >&2
  return 1
}
AAPT2="$(tool aapt2)"
D8="$(tool d8)"
ZIPALIGN="$(tool zipalign)"
APKSIGNER="$(tool apksigner)"
O=build/apk
IKERNEL=build/android/ikernel
RELEASE=false
DEBUG=--debug-mode
if [ "$PISION_RELEASE" = 1 ]; then
  O=build/apk-release
  IKERNEL=build/android-release/ikernel
  RELEASE=true
  DEBUG=
fi
# The application id the package installs under: IDROID_APP_ID, by default dev.pision.panel, and for others the public one.
# The Java package stays dev.pision.app whatever the id: aapt2 renames the manifest's package
# (its classes keep their full names), and the provider authorities, the settings' task
# affinity, the launcher shortcut's target and the app's own copy of AppId follow the id, so
# that packages built with different ids install side by side.
APP_ID=dev.pision.panel
[ $RELEASE = false ] || APP_ID="$(cat app/release-id)"
APP_ID="${IDROID_APP_ID:-$APP_ID}"
echo "$APP_ID" | grep -qE '^[A-Za-z][A-Za-z0-9_]*([.][A-Za-z][A-Za-z0-9_]*)+$' ||
  { echo "build-apk.sh: IDROID_APP_ID=$APP_ID is not an application id" >&2; exit 1; }
# The version is the one in app/VERSION; VERSION_NAME and VERSION_CODE in the environment
# replace it. A package for others has just these two. The developer's says which commit it is
# ("0.1.0-dev-gabc1234", "-dirty" with uncommitted changes), and its code is the number
# of commits where that is more, so that a build is never below an earlier one: Android takes the
# same code again, but no lower one. A repository that begins anew has few commits, and app/VERSION's
# code instead. The file is not at the top: there a Mac takes it for C++'s <version>.
version_of() { sed -n "s/^$1=//p" app/VERSION; }
if [ -z "$VERSION_NAME" ]; then
  VERSION_NAME="$(version_of name)"
  [ -n "$VERSION_NAME" ] || { echo "build-apk.sh: app/VERSION has no name" >&2; exit 1; }
  if [ $RELEASE = false ] && COMMIT="$(git rev-parse --short HEAD 2>/dev/null)"; then
    VERSION_NAME="$VERSION_NAME-dev-g$COMMIT"
    [ -z "$(git status --porcelain --untracked-files=no 2>/dev/null)" ] || VERSION_NAME="$VERSION_NAME-dirty"
  fi
fi
if [ -z "$VERSION_CODE" ]; then
  VERSION_CODE="$(version_of code)"
  echo "$VERSION_CODE" | grep -qE '^[1-9][0-9]*$' || { echo "build-apk.sh: app/VERSION has no code" >&2; exit 1; }
  if [ $RELEASE = false ] && COMMITS="$(git rev-list --count HEAD 2>/dev/null)"; then
    [ "$COMMITS" -le "$VERSION_CODE" ] || VERSION_CODE=$COMMITS
  fi
fi
# The zip of the APK's entries; without it nothing can be added to base.apk.
command -v zip >/dev/null || { echo "build-apk.sh: no zip: it packs the APK (install zip, or zip.exe on Windows)"; exit 1; }
rm -rf "$O" && mkdir -p "$O/classes" "$O/hidden-classes" "$O/dex" "$O/gen"
sed -e "s|android:authorities=\"dev[.]pision[.]app[.]|android:authorities=\"$APP_ID.|" \
    -e "s|android:taskAffinity=\"dev[.]pision[.]app[.]|android:taskAffinity=\"$APP_ID.|" \
    app/AndroidManifest.xml > "$O/AndroidManifest.xml"
# Pision: the package has PICO's VR boundary, which a person confirms in the headset. PISION_UNWORN_TEST=1
# makes one for tests nobody wears, with PICO's MR safety in its place (docs/vision/full-vr.md).
SAFETY="PICO's VR boundary"
if [ "$PISION_UNWORN_TEST" = 1 ]; then
  SAFETY="TEST PACKAGE, not for wearing: PICO's MR safety"
  sed 's|<meta-data android:name="handtracking" android:value="1" />|&<meta-data android:name="enable_mr_safeguard" android:value="1" />|' \
    "$O/AndroidManifest.xml" > "$O/AndroidManifest.test.xml"
  mv "$O/AndroidManifest.test.xml" "$O/AndroidManifest.xml"
  grep -q '<meta-data android:name="enable_mr_safeguard"' "$O/AndroidManifest.xml" ||
    { echo "build-apk.sh: PISION_UNWORN_TEST found no place in the manifest" >&2; exit 1; }
fi
if [ -n "$PISION_LABEL" ]; then
  echo "$PISION_LABEL" | grep -qE '^[A-Za-z0-9 ]+$' || { echo "build-apk.sh: PISION_LABEL takes letters, digits and spaces" >&2; exit 1; }
  sed -e "s|android:label=\"Pision\"|android:label=\"$PISION_LABEL\"|" \
      -e "s|android:label=\"@string/apps_title\"|android:label=\"$PISION_LABEL Apps\"|" \
      "$O/AndroidManifest.xml" > "$O/AndroidManifest.label.xml"
  mv "$O/AndroidManifest.label.xml" "$O/AndroidManifest.xml"
fi
if [ $RELEASE = true ]; then
  # MainActivity only leads on: to visionOS, and with an extra to the developer's settings (XrActivity.takes).
  # And only what is closed there asks for the camera, the microphone, the place and Bluetooth, for the iPhone and the
  # Mac: a package for others does not name them, so that Android and PICO list no permission it never uses.
  sed '/android:name="[.]MainActivity"/,/>/s|android:exported="true"|android:exported="false"|' "$O/AndroidManifest.xml" |
    python3 -c 'import re, sys
names = "CAMERA|RECORD_AUDIO|ACCESS_COARSE_LOCATION|ACCESS_FINE_LOCATION|BLUETOOTH_SCAN|BLUETOOTH_CONNECT|BLUETOOTH_ADVERTISE|READ_PHONE_STATE|CHANGE_WIFI_MULTICAST_STATE"
sys.stdout.write(re.sub(r"\s*<uses-permission\s+android:name=\"android\.permission\.(?:" + names + r")\"[^>]*/>", "", sys.stdin.read()))' \
    > "$O/AndroidManifest.release.xml"
  mv "$O/AndroidManifest.release.xml" "$O/AndroidManifest.xml"
fi
mkdir -p "$O/res-id/xml" "$O/res-id-flat"
sed "s|android:targetPackage=\"dev[.]pision[.]app\"|android:targetPackage=\"$APP_ID\"|" \
  app/res/xml/shortcuts.xml > "$O/res-id/xml/shortcuts.xml"
mkdir -p "$O/gen/dev/pision/app"
cat > "$O/gen/dev/pision/app/AppId.java" <<APPID
package dev.pision.app;

final class AppId {
    static final String ID = "$APP_ID";
    static final boolean RELEASE = $RELEASE;

    private AppId() {}
}
APPID
# Pision: only the languages the app offers, each of them whole.
python3 scripts/package-res.py "$O/res"
"$AAPT2" compile --dir "$O/res" -o "$O/res.zip"
"$AAPT2" compile -o "$O/res-id-flat" "$O/res-id/xml/shortcuts.xml"
"$AAPT2" link $DEBUG -o "$O/base.apk" -I "$JAR" --manifest "$O/AndroidManifest.xml" --java "$O/gen" \
  --rename-manifest-package "$APP_ID" --custom-package dev.pision.app \
  --version-code "$VERSION_CODE" --version-name "$VERSION_NAME" "$O/res.zip" -R "$O/res-id-flat"/*.flat
if [ -d app/hidden-api ]; then
  javac --release 8 -Xlint:-options -cp "$JAR" -d "$O/hidden-classes" $(find app/hidden-api -name '*.java')
fi
JAVAC_CP="$JAR:$O/hidden-classes"
# A runtime jar's name may hold a space: the glob is a list of paths, while `for rj in $RUNTIME_JARS`
# would split such a name in two.
for rj in app/libs/runtime/*.jar; do
  [ -f "$rj" ] || continue
  JAVAC_CP="$JAVAC_CP:$rj"
done
# The build's own AppId (above) in place of the default one in app/src.
javac --release 8 -Xlint:-options -cp "$JAVAC_CP" -d "$O/classes" \
  $(find app/src app/xr/src "$O/gen" -name '*.java' ! -path app/src/dev/pision/app/AppId.java)
# d8 reads a file of its own arguments, which keeps the command line short: where the SDK's
# wrapper is a batch file, the shell hands it to cmd.exe, which limits what a command line
# may carry, and the app's classes are more than that.
find "$O/classes" -name '*.class' > "$O/dex-args.txt"
for rj in app/libs/runtime/*.jar; do
  [ -f "$rj" ] || continue
  printf '%s\n' "$rj" >> "$O/dex-args.txt"
done
"$D8" --lib "$JAR" --min-api 26 --output "$O/dex" "@$O/dex-args.txt"
. scripts/vision-app-tests.sh  # Pision: our tests that take the app's own classes, $O/classes
# The SDK's dexdump reads the dex back; Windows ships it as dexdump.exe, which `-x` does not
# accept, so the leak check below would silently not run there.
DEXDUMP=
for cand in "$BT/dexdump" "$BT/dexdump.exe"; do
  if [ -f "$cand" ]; then DEXDUMP="$cand"; break; fi
done
# D8 can split a large app across classes.dex, classes2.dex, ... (native since API 21).
for dex in "$O"/dex/classes*.dex; do
  if [ -n "$DEXDUMP" ] && "$DEXDUMP" "$dex" | grep -qE "Class descriptor.*Landroid/(net/wifi/IWifiManager|bluetooth/IBluetoothManager|app/IActivityManager)"; then
    echo "build-apk.sh: compile-only hidden-api stub leaked into ${dex##*/}" >&2
    exit 1
  fi
done
(cd "$O/dex" && zip -q -j ../base.apk classes*.dex)
mkdir -p "$O/lib/arm64-v8a"
cp "$IKERNEL" "$O/lib/arm64-v8a/libikernel.so"
# The display link's two native pieces: the app's library and the relay a host of another user
# runs as the app's (tools/display-relay.c), a program named as a library so that it is unpacked.
NDK="${ANDROID_NDK:-$SDK/ndk/29.0.14206865}"
CC="$NDK/toolchains/llvm/prebuilt/$(ls "$NDK/toolchains/llvm/prebuilt" | head -1)/bin/aarch64-linux-android29-clang"
"$CC" -O2 -Wall -Wextra -shared -fPIC -o "$O/lib/arm64-v8a/libidroidpanel.so" app/jni/display.c app/jni/video.c \
  -landroid -lnativewindow -llog -ldl
"$CC" -O2 -Wall -Wextra -fPIE -pie -o "$O/lib/arm64-v8a/libidroidrelay.so" tools/display-relay.c
# The keyboard's taker (app/jni/keygrab.c), run as the shell user or root (KeyboardCapture.java).
"$CC" -O2 -Wall -Wextra -fPIE -pie -o "$O/lib/arm64-v8a/libidroidkeygrab.so" app/jni/keygrab.c
(cd "$O" && zip -q base.apk lib/arm64-v8a/libikernel.so lib/arm64-v8a/libidroidpanel.so lib/arm64-v8a/libidroidrelay.so \
  lib/arm64-v8a/libidroidkeygrab.so)
# Hardware rendering, where it is built (scripts/build-gpu.sh; gpu/README.md): the GPU's
# host, its library and the library's compile helper, programs named as libraries like
# ikernel, without their debug information; and iOS's side, the Metal bundle, as assets
# the app puts into the root (app/src/.../Gpu.java).
if [ -f build/gpu/host/bin/gpu-host ] && { [ -d build/gpu/bundle/reims-graphics.bundle ] || [ -d build/gpu/bundle-mac/reims-graphics.bundle ] ||
    [ -d build/gpu/bundle-xros/reims-graphics.bundle ]; }; then
  STRIP="$(dirname "$CC")/llvm-strip"
  "$STRIP" -o "$O/lib/arm64-v8a/libgpuhost.so" build/gpu/host/bin/gpu-host
  "$STRIP" -o "$O/lib/arm64-v8a/libreims_vgpu.so" build/gpu/host/lib/libreims_vgpu.so
  "$STRIP" -o "$O/lib/arm64-v8a/libreims_vgpu_compile.so" build/gpu/host/bin/reims-vgpu-compile
  GPU_ASSETS=""
  if [ -d build/gpu/bundle/reims-graphics.bundle ]; then
    mkdir -p "$O/assets/gpu"
    cp -R build/gpu/bundle/reims-graphics.bundle "$O/assets/gpu/"
    GPU_ASSETS="$GPU_ASSETS assets/gpu"
  fi
  # The watch's (build-gpu.sh bundle), where it is built.
  if [ -d build/gpu/bundle-watch/reims-graphics.bundle ]; then
    mkdir -p "$O/assets/gpu-watch"
    cp -R build/gpu/bundle-watch/reims-graphics.bundle "$O/assets/gpu-watch/"
    GPU_ASSETS="$GPU_ASSETS assets/gpu-watch"
  fi
  # visionOS's (Pision; build-gpu.sh bundle), where it is built.
  if [ -d build/gpu/bundle-xros/reims-graphics.bundle ]; then
    mkdir -p "$O/assets/gpu-xros"
    cp -R build/gpu/bundle-xros/reims-graphics.bundle "$O/assets/gpu-xros/"
    GPU_ASSETS="$GPU_ASSETS assets/gpu-xros"
    # The pipelines it makes at its first start, by name (tools/fwprep/pipelines.go).
    if [ -f gpu/pipelines/vision.txt ]; then
      mkdir -p "$O/assets/pipelines"
      cp gpu/pipelines/vision.txt "$O/assets/pipelines/"
      GPU_ASSETS="$GPU_ASSETS assets/pipelines"
    fi
  fi
  # macOS Metal bundle (Contents/MacOS layout), where it is built.
  if [ -d build/gpu/bundle-mac/reims-graphics.bundle ]; then
    mkdir -p "$O/assets/gpu-mac"
    cp -R build/gpu/bundle-mac/reims-graphics.bundle "$O/assets/gpu-mac/"
    GPU_ASSETS="$GPU_ASSETS assets/gpu-mac"
  fi
  (cd "$O" && zip -q -r base.apk lib/arm64-v8a/libgpuhost.so lib/arm64-v8a/libreims_vgpu.so \
    lib/arm64-v8a/libreims_vgpu_compile.so $GPU_ASSETS)
  # The Vulkan adapter works with the system driver even in builds without Mesa.
  if [ -f build/gpu/driver/libidroid_vulkan.so ]; then
    cp build/gpu/driver/*.so "$O/lib/arm64-v8a/"
    DRIVER_LIBS="$(cd build/gpu/driver && ls *.so | sed 's|^|lib/arm64-v8a/|')"
    (cd "$O" && zip -q base.apk $DRIVER_LIBS)
  else
    echo "build-apk.sh: no build/gpu/driver: no Vulkan adapter or bundled Mesa driver"
  fi
else
  echo "build-apk.sh: no build/gpu: the app will draw on the CPU, where that is chosen"
fi
# Pision's OpenXR host (scripts/build-xr.sh): visionOS all around the wearer, with the Khronos
# loader. Without it the app has nothing to show visionOS with (XrActivity).
if [ -f build/xr/libpisionxr.so ] && [ -f build/xr/libopenxr_loader.so ]; then
  cp build/xr/libpisionxr.so build/xr/libopenxr_loader.so "$O/lib/arm64-v8a/"
  # Pision: a test nobody wears ends as soon as the headset is moved (app/xr/tests/unworn_guard.c).
  [ "$PISION_UNWORN_TEST" != 1 ] || cp build/xr/unworn/libpisionxr.so "$O/lib/arm64-v8a/"
  (cd "$O" && zip -q base.apk lib/arm64-v8a/libpisionxr.so lib/arm64-v8a/libopenxr_loader.so)
  # All of the app's native code is there now: does each method find its function?
  scripts/check-jni-names.py "$O/classes" "$O/lib/arm64-v8a" "$(dirname "$CC")/llvm-nm"
else
  echo "build-apk.sh: no build/xr: this app cannot show visionOS (scripts/build-xr.sh)"
fi
# The firmware's preparation on the device (tools/fwprep, Go with cgo for LZFSE): what the
# app's first-run guide runs after the download (app/src/.../FirmwareInstall.java).
if command -v go >/dev/null; then
  scripts/build-fwprep.sh android
  cp build/android/fwprep "$O/lib/arm64-v8a/libfwprep.so"
  (cd "$O" && zip -q base.apk lib/arm64-v8a/libfwprep.so)
  # The licenses of what it links, Go's and the modules' (the module cache writes a capital
  # as "!" and the small letter), for the settings' license page (SettingsActivity).
  MODS="$(go env GOMODCACHE)"
  mkdir -p "$O/assets"
  {
    echo "== Go $(go env GOVERSION)"
    go_lic=""
    for cand in "$(go env GOROOT)/LICENSE" /usr/share/licenses/golang/LICENSE /usr/share/doc/golang/copyright; do
      if [ -f "$cand" ]; then go_lic="$cand"; break; fi
    done
    if [ -n "$go_lic" ]; then cat "$go_lic"; else echo "(Go BSD-3-Clause license: https://go.dev/LICENSE)"; fi
    echo
    go version -m build/android/fwprep | awk '$1 == "dep" { print $2, $3 }' | while read -r mod ver; do
      dir="$MODS/$(echo "$mod" | sed 's/[A-Z]/!&/g' | tr 'A-Z' 'a-z')@$ver"
      lic="$(ls "$dir"/LICENSE* "$dir"/LICENCE* "$dir"/COPYING* "$dir"/UNLICENSE* 2>/dev/null | head -1)"
      echo "== $mod $ver"
      if [ -n "$lic" ]; then cat "$lic"; else echo "(no license file: https://pkg.go.dev/$mod@$ver)"; fi
      echo
    done
  } > "$O/assets/NOTICES.txt"
  (cd "$O" && zip -q base.apk assets/NOTICES.txt)
else
  echo "build-apk.sh: no Go: the app cannot prepare a downloaded firmware"
fi
# The GPU host library statically links third-party components (jemalloc).
if [ -f "$O/lib/arm64-v8a/libreims_vgpu.so" ]; then
  if [ ! -s build/gpu/host/LICENSES.txt ]; then
    echo "build-apk.sh: missing build/gpu/host/LICENSES.txt (rebuild with scripts/build-gpu.sh lib host)" >&2
    exit 1
  fi
  mkdir -p "$O/assets"
  cat build/gpu/host/LICENSES.txt >> "$O/assets/NOTICES.txt"
  (cd "$O" && zip -q base.apk assets/NOTICES.txt)
fi
# Both the standalone shim and a full driver build carry license notices.
if [ -f "$O/lib/arm64-v8a/libidroid_vulkan.so" ]; then
  mkdir -p "$O/assets"
  cat build/gpu/driver/LICENSES.txt >> "$O/assets/NOTICES.txt"
  (cd "$O" && zip -q base.apk assets/NOTICES.txt)
fi
if [ -f "$O/lib/arm64-v8a/libopenxr_loader.so" ]; then
  mkdir -p "$O/assets"
  cat build/xr/LICENSES.txt >> "$O/assets/NOTICES.txt"
  (cd "$O" && zip -q base.apk assets/NOTICES.txt)
fi
if [ -f app/libs/LICENSES.txt ]; then
  mkdir -p "$O/assets"
  cat app/libs/LICENSES.txt >> "$O/assets/NOTICES.txt"
  (cd "$O" && zip -q base.apk assets/NOTICES.txt)
fi
if [ -f build/camera/ISP.mediacapture ]; then
  mkdir -p "$O/assets/camera"
  cp build/camera/ISP.mediacapture "$O/assets/camera/"
  (cd "$O" && zip -q base.apk assets/camera/ISP.mediacapture)
else
  echo "build-apk.sh: no build/camera/ISP.mediacapture: guest camera unavailable"
fi
# The screen mirroring encoder (scripts/build-airplay.sh), put into the root at every boot as well.
if [ -f build/guest-airplay/H264H7.videoencoder ]; then
  mkdir -p "$O/assets/airplay"
  cp build/guest-airplay/H264H7.videoencoder "$O/assets/airplay/"
  (cd "$O" && zip -q base.apk assets/airplay/H264H7.videoencoder)
else
  echo "build-apk.sh: no build/guest-airplay: iOS cannot mirror its screen to an AirPlay receiver"
fi
# The speaker's driver (scripts/build-audio.sh), which the app puts into the root at every boot
# (app/src/.../GuestFiles.java).
if [ -f build/guest-audio/iDroidAudio.driver/iDroidAudio ]; then
  mkdir -p "$O/assets/audio"
  cp -R build/guest-audio/iDroidAudio.driver "$O/assets/audio/"
  (cd "$O" && zip -q -r base.apk assets/audio)
else
  echo "build-apk.sh: no build/guest-audio: iOS will have no sound device"
fi
if [ -f build/guest-gamepad/GamepadOutput.plugin/GamepadOutput ] &&
   [ -f build/guest-gamepad/GamepadOutput.plugin/Info.plist ]; then
  mkdir -p "$O/assets/gamepad"
  cp -R build/guest-gamepad/GamepadOutput.plugin "$O/assets/gamepad/"
  (cd "$O" && zip -q -r base.apk assets/gamepad)

else
  # The release workflow treats this prefix as an error; local partial builds may continue.
  echo "build-apk.sh: no complete gamepad plug-in; run scripts/build-gamepad.sh for controller feedback"
fi
if [ -f build/guest-audio-mac/iDroidAudio.driver/Contents/MacOS/iDroidAudio ]; then
  mkdir -p "$O/assets/audio-mac"
  cp -R build/guest-audio-mac/iDroidAudio.driver "$O/assets/audio-mac/"
  (cd "$O" && zip -q -r base.apk assets/audio-mac)
else
  echo "build-apk.sh: no build/guest-audio-mac: macOS will have no sound device"
fi
# visionOS's speaker driver (Pision; build-audio.sh), where it is built.
if [ -f build/guest-audio-xros/iDroidAudio.driver/iDroidAudio ]; then
  mkdir -p "$O/assets/audio-xros"
  cp -R build/guest-audio-xros/iDroidAudio.driver "$O/assets/audio-xros/"
  (cd "$O" && zip -q -r base.apk assets/audio-xros)
else
  echo "build-apk.sh: no build/guest-audio-xros: visionOS will have no sound device"
fi
# Our algorithms for visionOS's arkitd (Pision; build-arkit.sh), where they are built.
if [ -f build/guest-arkit/PisionARKit.bundle/PisionARKit ]; then
  mkdir -p "$O/assets/arkit"
  cp -R build/guest-arkit/PisionARKit.bundle "$O/assets/arkit/"
  (cd "$O" && zip -q -r base.apk assets/arkit)
else
  echo "build-apk.sh: no build/guest-arkit: visionOS's arkitd gets no tracking"
fi
# GuestFiles installs the unified daemon, helper dylibs in /usr/libexec, and hooks in /usr/lib.
mkdir -p "$O/assets/daemons"
for daemon in build/guest-daemon/idroid-daemon \
              build/camera/idroid-camera-zoom.dylib \
              build/guest-installer/idroid-map-snapshot.dylib build/guest-installer/idroid-sensors.dylib \
              build/guest-installer/idroid-airdrop.dylib \
              build/guest-installer/idroid-status-bar.dylib; do
  if [ -f "$daemon" ]; then
    cp "$daemon" "$O/assets/daemons/"
  else
    echo "build-apk.sh: no $daemon"
  fi
done
(cd "$O" && zip -q -r base.apk assets/daemons)
if [ -f build/guest-daemon/idroid-daemon-tvos ]; then
  mkdir -p "$O/assets/daemons-tv"
  cp build/guest-daemon/idroid-daemon-tvos "$O/assets/daemons-tv/idroid-daemon"
  (cd "$O" && zip -q -r base.apk assets/daemons-tv)
else
  echo "build-apk.sh: no build/guest-daemon/idroid-daemon-tvos"
fi
for platform in ios tvos; do
  if [ -f "build/guest-hooks/$platform/launchdhook-idroid.dylib" ] &&
     [ -f "build/guest-hooks/$platform/SystemHook-idroid.dylib" ]; then
    mkdir -p "$O/assets/hooks-$platform"
    cp "build/guest-hooks/$platform/launchdhook-idroid.dylib" \
       "build/guest-hooks/$platform/SystemHook-idroid.dylib" "$O/assets/hooks-$platform/"
    (cd "$O" && zip -q -r base.apk "assets/hooks-$platform")
  else
    echo "build-apk.sh: no build/guest-hooks/$platform"
  fi
done
clock=build/guest-stopwatch
if [ -s "$clock/native-clock-phone/idroid-stopwatch.dylib" ] &&
   [ -s "$clock/native-clock-watch/idroid-stopwatch.dylib" ]; then
  for side in phone watch; do
    mkdir -p "$O/assets/native-clock-$side"
    cp "$clock/native-clock-$side/idroid-stopwatch.dylib" "$O/assets/native-clock-$side/"
  done
  (cd "$O" && zip -q base.apk assets/native-clock-phone/idroid-stopwatch.dylib assets/native-clock-watch/idroid-stopwatch.dylib)
else
  echo "build-apk.sh: no complete stopwatch pair; run scripts/build-installer.sh for companion sync"
fi
mkdir -p "$O/assets/daemons-mac"
if [ -f build/guest-dns/idroid-dns-mac ]; then
  cp build/guest-dns/idroid-dns-mac "$O/assets/daemons-mac/idroid-dns"
else
  echo "build-apk.sh: no build/guest-dns/idroid-dns-mac"
fi
if [ -f build/guest-installer/idroid-mac-input ]; then
  cp build/guest-installer/idroid-mac-input "$O/assets/daemons-mac/"
else
  echo "build-apk.sh: no build/guest-installer/idroid-mac-input"
fi
if [ -f build/guest-location/idroid-location-mac ]; then
  cp build/guest-location/idroid-location-mac "$O/assets/daemons-mac/idroid-location"
else
  echo "build-apk.sh: no build/guest-location/idroid-location-mac"
fi
(cd "$O" && zip -q -r base.apk assets/daemons-mac)
if [ -d build/guest-installer/share ]; then
  mkdir -p "$O/assets/share"
  cp -R build/guest-installer/share/Payload "$O/assets/share/"
  (cd "$O" && zip -q -r base.apk assets/share)
fi
# visionOS's DNS bridge (Pision; build-dns.sh), where it is built.
if [ -f build/guest-dns/idroid-dns-xros ]; then
  mkdir -p "$O/assets/daemons-xros"
  cp build/guest-dns/idroid-dns-xros "$O/assets/daemons-xros/idroid-dns"
  (cd "$O" && zip -q -r base.apk assets/daemons-xros)
else
  echo "build-apk.sh: no build/guest-dns/idroid-dns-xros: visionOS will resolve no names"
fi
# visionOS's app installer (Pision; build-vision-installer.sh), where it is built.
if [ -f build/guest-installer-xros/pision-installd ]; then
  mkdir -p "$O/assets/daemons-xros"
  cp build/guest-installer-xros/pision-installd "$O/assets/daemons-xros/"
  (cd "$O" && zip -q -r base.apk assets/daemons-xros)
else
  echo "build-apk.sh: no build/guest-installer-xros/pision-installd: visionOS will take no apps from outside"
fi
# Pision's entry on visionOS's Home View (Pision; build-vision-apps.sh), where it is built.
if [ -f build/guest-apps-xros/PisionApps.ipa ]; then
  mkdir -p "$O/assets/apps-xros"
  cp build/guest-apps-xros/PisionApps.ipa build/guest-apps-xros/version "$O/assets/apps-xros/"
  (cd "$O" && zip -q -r base.apk assets/apps-xros)
else
  echo "build-apk.sh: no build/guest-apps-xros/PisionApps.ipa: visionOS's Home View will have no entry for apps from outside"
fi
# Pision: who made this and what it is based on, and the notices no step above collects (the NDK's, and app/notices).
mkdir -p "$O/assets" && touch "$O/assets/NOTICES.txt"
python3 scripts/notices.py apk "$O/assets/NOTICES.txt" "${ANDROID_NDK:-$SDK/ndk/29.0.14206865}"
(cd "$O" && zip -q base.apk assets/NOTICES.txt)
# The app's own license, for the settings' license page.
mkdir -p "$O/assets" && cp LICENSE "$O/assets/LICENSE"
(cd "$O" && zip -q base.apk assets/LICENSE)
# Tag names and overridden version names can hide the packaging revision.
# Exclude all tags so even an exact tag gives the full object ID. An unpacked
# archive inside another checkout must not pick up its parent's revision.
if [ -e .git ] && revision=$(git describe --always --exclude='*' --abbrev=64 --dirty 2>/dev/null); then
  printf '%s\n' "$revision" > "$O/assets/revision.txt"
  (cd "$O" && zip -q base.apk assets/revision.txt)
fi
if [ $RELEASE = true ]; then
  # A package for others runs visionOS alone: what the steps above packed for the iPhone, the watch and the Mac goes.
  # scripts/check-release.sh has the same list, and what of it has to be there.
  for part in $(ls "$O/assets"); do
    case "$part" in
    gpu-xros|audio-xros|daemons-xros|arkit|apps-xros|LICENSE|NOTICES.txt|revision.txt) ;;
    *)
      echo "build-apk.sh: not visionOS's, left out: assets/$part"
      rm -rf "$O/assets/$part"
      zip -q -d "$O/base.apk" "assets/$part/*"
      ;;
    esac
  done
  # The guest's programs are the daily build's, and their debug symbols name the directory they were made in.
  (cd "$O" && find assets -type f) | while read -r part; do
    LC_ALL=C grep -qaF -e "$HOME" -e "$PWD" "$O/$part" && nm -a "$O/$part" 2>/dev/null | grep -q ' OSO ' || continue
    strip -S "$O/$part" 2>/dev/null
    codesign -f -s - --preserve-metadata=identifier,entitlements,flags "$O/$part" 2>/dev/null
    (cd "$O" && zip -q base.apk "$part")
  done
fi
"$ZIPALIGN" -f 4 "$O/base.apk" "$O/aligned.apk"
if [ $RELEASE = true ]; then
  APK="$O/pision-unsigned.apk"
  if [ -n "$PISION_KEYSTORE" ]; then
    APK="$O/pision.apk"
    : "${PISION_KEY_ALIAS:?build-apk.sh: which key of PISION_KEYSTORE}" "${PISION_KEYSTORE_PASS:?build-apk.sh: its password}"
    export PISION_KEYSTORE_PASS PISION_KEY_PASS="${PISION_KEY_PASS:-$PISION_KEYSTORE_PASS}"
    "$APKSIGNER" sign --ks "$PISION_KEYSTORE" --ks-key-alias "$PISION_KEY_ALIAS" --ks-pass env:PISION_KEYSTORE_PASS \
      --key-pass env:PISION_KEY_PASS --out "$APK" "$O/aligned.apk"
  else
    cp "$O/aligned.apk" "$APK"
    echo "build-apk.sh: no PISION_KEYSTORE: the package is not signed, and Android installs none such"
  fi
  scripts/check-release.sh after "$APK" "$AAPT2"
  ls -l "$APK"
  echo "build-apk.sh: a package for others: $APP_ID, version $VERSION_NAME ($VERSION_CODE), $SAFETY"
  exit 0
fi
# One signing key for every build, so a new build installs over the last one.
KS=build/debug.keystore
[ -f "$KS" ] || keytool -genkeypair -keystore "$KS" -storepass android -keypass android -alias debug -keyalg RSA \
  -keysize 2048 -validity 10000 -dname "CN=iDroid debug" >/dev/null 2>&1
"$APKSIGNER" sign --ks "$KS" --ks-pass pass:android --key-pass pass:android --out "$O/idroid.apk" "$O/aligned.apk"
ls -l "$O/idroid.apk"
echo "build-apk.sh: $APP_ID, version $VERSION_NAME ($VERSION_CODE), $SAFETY"
