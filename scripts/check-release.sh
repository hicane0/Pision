#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later

# Pision: what a package for others must be, asked by scripts/build-apk.sh with PISION_RELEASE=1 before it builds and
# of the package it has built.
#   scripts/check-release.sh before
#   scripts/check-release.sh after APK AAPT2
set -eu
cd "$(dirname "$0")/.."
bad=0
read -r last last_name < app/last-release  # code and name of the last one published
read -r id < app/release-id  # the application id of the public package, for ever (docs/vision/what-stays.md)
no() { echo "check-release.sh: $*" >&2; bad=1; }
case "${1:-}" in
before)
  [ "${IDROID_APP_ID:-$id}" = "$id" ] || no "IDROID_APP_ID is $IDROID_APP_ID: a package for others is $id (app/release-id)"
  # Its version, as build-apk.sh will give it: above the last one published, or Android puts it over no package of ours.
  code=${VERSION_CODE:-$(sed -n 's/^code=//p' app/VERSION)} name=${VERSION_NAME:-$(sed -n 's/^name=//p' app/VERSION)}
  [ "${code:-0}" -gt "$last" ] || no "the version code is $code, not above $last, that of $last_name: raise it in app/VERSION"
  [ "$name" != "$last_name" ] || no "$name is published already: app/VERSION needs a new name"
  for tag in $(git tag --points-at HEAD 'pision-v*'); do
    [ "$tag" = "pision-v$name" ] || no "the commit's tag is $tag, the version is $name"
  done
  [ "${PISION_UNWORN_TEST:-0}" != 1 ] || no "PISION_UNWORN_TEST is for tests nobody wears"
  [ -z "$(git status --porcelain 2>&1)" ] || no "the tree has changes that are in no commit (git status)"
  # Without one of these build-apk.sh would go on, and visionOS would lack something.
  for part in android-release/ikernel gpu/host/bin/gpu-host gpu/host/lib/libreims_vgpu.so gpu/host/bin/reims-vgpu-compile \
      gpu/bundle-xros/reims-graphics.bundle/reims-graphics gpu/driver/libidroid_vulkan.so xr/libpisionxr.so \
      xr/libopenxr_loader.so guest-audio-xros/iDroidAudio.driver/iDroidAudio guest-arkit/PisionARKit.bundle/PisionARKit \
      guest-dns/idroid-dns-xros guest-installer-xros/pision-installd guest-apps-xros/PisionApps.ipa; do
    [ -s "build/$part" ] || no "build/$part is missing"
  done
  command -v go >/dev/null || no "no Go: the app could not prepare the firmware"
  ;;
after)
  apk=$2 aapt2=$3
  dir=$(mktemp -d)
  trap 'rm -rf "$dir"' EXIT
  "$aapt2" dump badging "$apk" > "$dir/badging"
  # Under another id Android puts it beside the one people have, and their visionOS stays behind in that.
  name=$(sed -n "s/^package: name='\([^']*\)'.*/\1/p" "$dir/badging")
  [ "$name" = "$id" ] || no "its application id is $name, not $id"
  ! grep -q '^application-debuggable' "$dir/badging" || no "it is debuggable"
  icons=$(sed -n "s/^launchable-activity: name='\([^']*\)'.*/\1/p" "$dir/badging")
  case "$icons" in *[!A-Za-z.]*|"") no "it has not one icon but: $icons" ;; *.XrActivity) ;; *) no "its icon opens $icons" ;; esac
  # Again of the package itself: Android puts none over one with a higher version code.
  code=$(sed -n "s/^package: .* versionCode='\([0-9]*\)'.*/\1/p" "$dir/badging")
  [ "${code:-0}" -gt "$last" ] || no "its version code $code is not above $last, that of $last_name: Android would refuse the update"
  # English, and the languages that have every text (scripts/package-res.py).
  grep -q "^locales: '--_--' 'zh' 'zh-Hant'\$" "$dir/badging" || no "its languages are $(sed -n 's/^locales: //p' "$dir/badging")"
  # What only the iPhone and the Mac use is not asked for, and what visionOS needs is.
  for name in CAMERA RECORD_AUDIO ACCESS_COARSE_LOCATION ACCESS_FINE_LOCATION BLUETOOTH_SCAN BLUETOOTH_CONNECT BLUETOOTH_ADVERTISE \
      READ_PHONE_STATE CHANGE_WIFI_MULTICAST_STATE; do
    ! grep -q "^uses-permission: name='android.permission.$name'" "$dir/badging" || no "it names a permission visionOS does not use: $name"
  done
  for name in android.permission.INTERNET android.permission.FOREGROUND_SERVICE android.permission.POST_NOTIFICATIONS \
      org.khronos.openxr.permission.OPENXR com.picovr.permission.EYE_TRACKING com.picovr.permission.HAND_TRACKING; do
    grep -q "^uses-permission: name='$name'" "$dir/badging" || no "it lacks the permission $name"
  done
  "$aapt2" dump xmltree --file AndroidManifest.xml "$apk" > "$dir/manifest"
  # A provider's name belongs to one package: with another's, one of the two is not installed.
  other=$(sed -n 's/.*:authorities([^)]*)="\([^"]*\)".*/\1/p' "$dir/manifest" | grep -vF "$id." | grep -v '^org[.]khronos[.]' || true)
  [ -z "$other" ] || no "a provider has not the package's name: $other"
  ! grep -q enable_mr_safeguard "$dir/manifest" || no "it has PICO's MR safety, for tests nobody wears"
  # The activities other apps may start, but for those that are off: visionOS, and the page for apps from outside.
  python3 - "$dir/manifest" <<'PY' || bad=1
import re
import sys

parts = []
for line in open(sys.argv[1]):
    element = re.match(r'\s*E: ([a-z-]+)', line)
    if element:
        if element[1] in ('activity', 'activity-alias', 'service', 'receiver', 'provider'):
            parts.append({'kind': element[1]})
        elif element[1] == 'application':
            parts = []
        inside = element[1]
    elif parts and inside == parts[-1]['kind']:
        value = re.search(r'android:(name|exported|enabled|permission)\(0x[0-9a-f]+\)=(?:"([^"]*)"|(\w+))', line)
        if value:
            parts[-1].setdefault(value[1], value[2] if value[2] is not None else value[3])
open_ones = {p['name'].rsplit('.', 1)[-1] for p in parts
             if p.get('exported') == 'true' and p.get('enabled') != 'false' and 'permission' not in p}
expected = {'XrActivity', 'VisionAppsActivity'}
if open_ones != expected:
    sys.exit(f'check-release.sh: other apps can start {sorted(open_ones)}, not {sorted(expected)}')
PY
  mkdir "$dir/apk"
  unzip -q "$apk" -d "$dir/apk"
  # What visionOS needs, in the package itself: a step of build-apk.sh that finds its part missing goes on without it.
  while read -r part; do
    [ -s "$dir/apk/$part" ] || no "the package lacks $part"
  done <<'PARTS'
classes.dex
lib/arm64-v8a/libikernel.so
lib/arm64-v8a/libfwprep.so
lib/arm64-v8a/libgpuhost.so
lib/arm64-v8a/libreims_vgpu.so
lib/arm64-v8a/libreims_vgpu_compile.so
lib/arm64-v8a/libidroid_vulkan.so
lib/arm64-v8a/libidroidpanel.so
lib/arm64-v8a/libidroidrelay.so
lib/arm64-v8a/libpisionxr.so
lib/arm64-v8a/libopenxr_loader.so
assets/gpu-xros/reims-graphics.bundle/reims-graphics
assets/audio-xros/iDroidAudio.driver/iDroidAudio
assets/arkit/PisionARKit.bundle/PisionARKit
assets/daemons-xros/idroid-dns
assets/daemons-xros/pision-installd
assets/apps-xros/PisionApps.ipa
assets/apps-xros/version
assets/LICENSE
assets/NOTICES.txt
assets/revision.txt
PARTS
  # And nothing beside it: the parts for the iPhone, the watch and the Mac are for the developer's package.
  # Nor the list of pipelines: its lines hold names and values from the firmware (docs/vision/starting.md, "The way of a start").
  for part in $(ls "$dir/apk/assets"); do
    case "$part" in
    gpu-xros|audio-xros|daemons-xros|arkit|apps-xros|LICENSE|NOTICES.txt|revision.txt) ;;
    *) no "assets/$part is not visionOS's" ;;
    esac
  done
  # One of each source of notices: scripts/notices.py and the build scripts stop at a part that has none.
  while read -r part; do
    grep -q "^== .*$part" "$dir/apk/assets/NOTICES.txt" || no "the notices lack $part"
  done <<'PARTS'
iDroid
reims-vgpu and metal2vulkan
jemalloc
ash 0
Rust's standard library
Go go
go-apfs
blacktop's AEA code
liblzraven-rs
LZFSE
libzbitmap
Mesa
libadrenotools
OpenXR loader
JsonCpp
Shizuku
Android's C library
LLVM
PARTS
  find "$dir/apk" -name '*.ipa' | while read -r ipa; do mkdir "$ipa.d" && unzip -q "$ipa" -d "$ipa.d"; done
  # The home directory has the user's name, the checkout may lie elsewhere.
  for path in "$HOME" "$PWD"; do
    if (cd "$dir/apk" && LC_ALL=C grep -rlaF -- "$path" .) > "$dir/found"; then
      no "a path of this machine is in: $(tr '\n' ' ' < "$dir/found")"
    fi
  done
  ;;
*) sed -n 's/^#   //p' "$0" >&2; exit 2 ;;
esac
[ $bad = 0 ] || exit 1
echo "check-release.sh: $1: ok"
