#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later

# Runs the Java tests (tests/host/*Test.java, tests/android/*Test.java) on this computer, over the app's own classes and
# without a device. A new test needs no line anywhere: each file there is compiled and its main() started.
# scripts/build-apk.sh runs only those that the package depends on.
#   scripts/test-java.sh [NAME...]      all, or the named ones (VisionStartTest)
# Those that need a running Android are named below and left out: the SDK's classes only throw. tests/host/android, where it
# is there, is a small Android of our own for UpdateTest.
# Needs a JDK 17 or newer and an Android SDK (ANDROID_HOME) with a platform and build-tools.
set -eu
cd "$(dirname "$0")/.."
SDK="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-}}"
[ -d "$SDK/platforms" ] || { echo "test-java.sh: set ANDROID_HOME to the Android SDK" >&2; exit 1; }
JAR="$(ls "$SDK"/platforms/android-*/android.jar | sort -V | tail -1)"
AAPT2="$(ls "$SDK"/build-tools/*/aapt2 | sort -V | tail -1)"
ON_ANDROID="AmbientLightTest AudioEofTest AudioVolumeReconnectTest CameraProfileTest ExitReportTest FirmwareResumeTest HapticTimingTest InstallShareTest LogTailTest"
O=build/test-java
rm -rf "$O"
mkdir -p "$O/gen" "$O/classes" "$O/hidden" "$O/tests" "$O/lib" "$O/log"

"$AAPT2" compile --dir app/res -o "$O/res.zip"
"$AAPT2" link -o "$O/base.apk" -I "$JAR" --manifest app/AndroidManifest.xml --java "$O/gen" --custom-package dev.pision.app \
  "$O/res.zip"
javac --release 8 -encoding UTF-8 -Xlint:-options -cp "$JAR" -d "$O/hidden" $(find app/hidden-api -name '*.java')
CP="$JAR:$O/hidden"
for jar in app/libs/runtime/*.jar; do
  [ ! -f "$jar" ] || CP="$CP:$jar"
done
javac --release 8 -encoding UTF-8 -Xlint:-options -nowarn -cp "$CP" -d "$O/classes" \
  $(find app/src app/xr/src "$O/gen" -name '*.java')
javac -encoding UTF-8 -Xlint:-options -nowarn -cp "$O/classes:$CP" -d "$O/tests" \
  $(ls tests/host/*Test.java tests/android/*Test.java | grep -v -e /UpdateTest -e /AirDropProviderTest)
if [ -d tests/host/android ]; then
  mkdir -p "$O/update"
  javac -encoding UTF-8 -Xlint:-options -nowarn -cp "$O/classes:$CP" -d "$O/update" $(find tests/host/android -name '*.java') \
    tests/host/UpdateTest.java
fi
# iDroid's test of what AirDrop hands on, over the two classes it is about and a small Android of its own.
mkdir -p "$O/airdrop"
javac -encoding UTF-8 -Xlint:-options -nowarn -d "$O/airdrop" $(find tests/host/airdrop-stubs -name '*.java') \
  app/src/dev/pision/app/AirDropProvider.java app/src/dev/pision/app/GuestAirDrop.java tests/host/AirDropProviderTest.java

# XrHostTest wants a library in place of the headset's.
case "$(uname)" in Darwin) SO=dylib ;; *) SO=so ;; esac
cc -shared -fPIC -o "$O/lib/libpisionxr.$SO" tests/host/xrhoststub.c
cp "$O/lib/libpisionxr.$SO" "$O/lib/libidroidpanel.$SO"
cp "$O/lib/libpisionxr.$SO" "$O/lib/libopenxr_loader.$SO"

if [ $# -eq 0 ]; then
  set -- $(ls tests/host/*Test.java tests/android/*Test.java | sed 's|.*/||; s|\.java$||' | sort)
fi
failed=0 left=0
for t in "$@"; do
  case " $ON_ANDROID " in *" $t "*) echo "left    $t (needs a running Android)"; left=$((left + 1)); continue ;; esac
  case $t in
    UpdateTest) tests=$O/update:$O/classes:$CP ;;
    AirDropProviderTest) tests=$O/airdrop ;;
    *) tests=$O/tests:$O/classes:$CP ;;
  esac
  if java -Djava.library.path="$O/lib" -cp "$tests" "dev.pision.app.$t" > "$O/log/$t.txt" 2>&1; then
    echo "ok      $t"
  else
    echo "FAILED  $t"
    sed 's/^/    /' "$O/log/$t.txt"
    failed=$((failed + 1))
  fi
done
echo "test-java.sh: $# tests, $failed failed, $left left out"
[ "$failed" = 0 ]
