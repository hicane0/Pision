<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# Building Pision

From an empty Mac to the installed app. An Apple Silicon Mac with Xcode is needed, because some parts run inside visionOS and are
built with Apple's SDKs. The versions below are the ones Pision is built with, on macOS 27.2. `ikernel`, `fwprep`, `gpu-host`'s
library and the app also build on Linux, but an app made there lacks the parts that run inside visionOS.

Nothing here needs `sudo`. Have 15 GB free beside Xcode; visionOS itself needs 40 GB on the headset, or 34 GB in Docker. iDroid's own
guide is [building.md](building.md), unchanged; [gpu/README.md](../gpu/README.md) describes the GPU part.

## 1. Tools

| Tool | Version used | From |
| --- | --- | --- |
| Xcode with the iOS, visionOS and macOS SDKs | 27.3 | App Store |
| Xcode's Metal toolchain | 27C47 | `xcodebuild -downloadComponent MetalToolchain` (840 MB) |
| Android SDK Platform, Build-Tools | 37.0 r2, 37.0.0 | `sdkmanager` |
| Android NDK | 29.0.14206865 | `sdkmanager` |
| `adb` | 37.0.3 | Homebrew |
| CMake, Ninja | 4.5.2, 1.13.2 | Homebrew |
| OpenJDK | 21.0.13 | Homebrew; set `JAVA_HOME` |
| Go | 1.26 (`tools/fwprep/go.mod`) | Homebrew; put it on `PATH` |
| `rustup`; the toolchain is named by the GPU sources | 1.29.4 | Homebrew; put it on `PATH` |
| Meson, glslang, GNU Bison, and mako, pyyaml, packaging for Python: for the part `driver` | 1.13, 16.7, 3.8 | Homebrew, `uv` |

```sh
brew install cmake ninja go@1.26 openjdk@21 rustup uv android-platform-tools meson glslang bison
brew install --cask android-commandlinetools
export ANDROID_HOME="$HOME/Library/Android/sdk"
mkdir -p "$ANDROID_HOME"
yes | sdkmanager --sdk_root="$ANDROID_HOME" \
  "platforms;android-37.0" "build-tools;37.0.0" "ndk;29.0.14206865" "cmdline-tools;latest"
xcodebuild -downloadComponent MetalToolchain
uv venv ~/.local/share/pision-mesa-venv
uv pip install --python ~/.local/share/pision-mesa-venv mako packaging pyyaml
```

Put this into your shell's profile, or into a file you read before a build:

```sh
export JAVA_HOME=/opt/homebrew/opt/openjdk@21/libexec/openjdk.jdk/Contents/Home
export ANDROID_HOME="$HOME/Library/Android/sdk"
export ANDROID_NDK="$ANDROID_HOME/ndk/29.0.14206865"
export PATH="$JAVA_HOME/bin:/opt/homebrew/opt/go@1.26/bin:/opt/homebrew/opt/rustup/bin:$HOME/.cargo/bin:$PATH"
```

## 2. All parts, in order

```sh
git clone https://github.com/hicane0/Pision.git && cd Pision     # `main` is the last release, `dev` the work
```

The first round downloads the GPU sources and compiles them, which takes long. Later rounds only make what has changed.

```sh
set -e                                     # stop at the first part that fails (in a script, not in your shell)

# The GPU
scripts/gpu-sources.sh                     # sources at their pinned commits, with our patches -> work/src
(cd work/src/reims-vgpu && rustup target add aarch64-linux-android)
scripts/build-gpu.sh                       # library, Metal bundles, gpu-host -> build/gpu
(export PATH="$HOME/.local/share/pision-mesa-venv/bin:/opt/homebrew/opt/bison/bin:$PATH"
 PANVK=none scripts/build-gpu.sh driver)   # libidroid_vulkan.so, and Mesa's Turnip -> build/gpu/driver

# The headset's side
scripts/build.sh                           # ikernel -> build/android
scripts/build-xr.sh                        # OpenXR host -> build/xr

# Inside visionOS (these need the visionOS SDK)
scripts/build-audio.sh                     # sound -> build/guest-audio-xros
scripts/build-dns.sh                       # name lookups -> build/guest-dns
scripts/build-arkit.sh                     # tracking -> build/guest-arkit
scripts/build-vision-installer.sh          # the installer for added apps -> build/guest-installer-xros
scripts/build-vision-apps.sh               # "Pision Apps" on the Home View -> build/guest-apps-xros

# The app
scripts/build-apk.sh                       # fwprep, Java, and all of the above -> build/apk/idroid.apk
```

- **A missing part does not stop `build-apk.sh`.** It says what the app will lack and goes on. Read its output. A package for others
  (section 5) does stop.
- `build-gpu.sh` without the Metal toolchain ends with `xcrun ... metal ... exit status: 1`.
- Instead of `driver`, `scripts/build-gpu.sh shim` makes `libidroid_vulkan.so` alone and needs neither Mesa nor its tools. That is
  enough for a PICO, but not for a package for others, whose notices are checked for Mesa.
- `scripts/build-composite-shader.sh` is needed only after a change to `tools/fwprep/shaders/composite.metal`.
- `build-camera.sh`, `build-gamepad.sh`, `build-installer.sh`, `build-location.sh` and `build-airplay.sh` are for iDroid's other
  systems. visionOS uses none of them.

## 3. On the headset

Turn on USB debugging in the headset's developer options, connect it and allow the connection there.

```sh
adb install -r build/apk/idroid.apk
```

The rest is in the [README](../README.md), "Installation". What you can start and look at by `adb` is in
[vision/development.md](vision/development.md).

- This build's id is `dev.pision.panel`. The public package has another (section 5), and the two install side by side, each with its
  own visionOS. Run one at a time ([vision/what-stays.md](vision/what-stays.md), "Two packages on one headset").
  `IDROID_APP_ID` gives a build another id, and tells the scripts which package they are for. The Java package is
  `dev.pision.app` in each: `adb shell am start -n dev.pision.panel/dev.pision.app.XrActivity`.
- The key is made at the first build, in `build/debug.keystore`. **Keep that file.** With another key an update is refused, and
  uninstalling deletes visionOS and all that is in it.
- `PISION_UNWORN_TEST=1 scripts/build-apk.sh` makes a package for tests without a wearer
  ([vision/full-vr.md](vision/full-vr.md)). Do not wear it: PICO's boundary is missing.

## 4. In Docker, without a picture

visionOS's services start in a Linux container, for tests that need no display ([vision/starting.md](vision/starting.md)).

```sh
docker build --platform linux/arm64 -t pision:latest .
```

The image has no firmware and cannot download visionOS's. Give it the two parts of the IPSW, the system volume's `.dmg.aea` and
`DeviceTree.n301ap.im4p`, in a folder; how the container is started is at the top of `docker/vision.sh`. Give Docker 8 GB of memory.
visionOS's root takes 21 GB in the volume.

## 5. A package for others

`PISION_RELEASE=1` builds one into `build/apk-release`: not debuggable, no extras for tests, no way to the developer's settings
for other apps, and no path of the building computer in any file.

```sh
PISION_RELEASE=1 scripts/build.sh                  # -> build/android-release
PISION_RELEASE=1 scripts/build-gpu.sh lib host     # the GPU library, in a target directory of its own
PISION_RELEASE=1 scripts/build-apk.sh              # -> build/apk-release/pision-unsigned.apk
```

- Its id is `io.github.hicane0.pision`, from `app/release-id`, and never changes: with another, Android would take it for another app.
  `scripts/check-release.sh` refuses any other.
- It runs visionOS alone. `scripts/build-apk.sh` leaves out what is for the iPhone, the watch and the Mac (about 16 MB unpacked).
  The other parts are the usual ones.
- `scripts/check-release.sh` asks for all parts and for a tree without uncommitted changes before the build. After it
  (`scripts/check-release.sh after`) it stops at a package that lacks a part visionOS needs or has one that is not visionOS's.
  **A new part goes into both lists.**
- **The version** is in `app/VERSION`, name and code; the tag of a release is `pision-v` and that name. `app/last-release` names the
  last one published, code and name. The code has to be above that one's, or no headset takes the update, and the name another:
  `scripts/check-release.sh` asks for both before the build. With each release write it into `app/last-release`, and raise
  `app/VERSION` before the next. A developer's package adds its commit to the name; its code is the number of commits, where that is
  more. What else an update relies on: [vision/what-stays.md](vision/what-stays.md).
- The camera, the microphone, the place and Bluetooth are not among its permissions: only the developer's pages for the other
  systems ask for them.
- The key has no default. With `PISION_KEYSTORE`, `PISION_KEY_ALIAS` and `PISION_KEYSTORE_PASS` (and `PISION_KEY_PASS`, if it
  differs) the result is `pision.apk`, signed.
- **If you offer a changed Pision**, give it another application id (in `app/release-id`), name and icon, and offer its source
  ([TRADEMARKS.md](../TRADEMARKS.md), [LICENSE](../LICENSE)).
- The licences page shows `assets/NOTICES.txt`. `scripts/build-apk.sh` puts it together with `scripts/notices.py`: the texts of
  the code in the package, those of the GPU library (`scripts/build-gpu.sh lib` writes them beside it) and `app/notices/`, for
  what comes without its licence. A new part of somebody else's needs its text there.
- The GPU library in `build/gpu` is then the release's; `scripts/build-gpu.sh lib host` brings the daily one back.

## 6. Disk space

Android SDK and NDK 3.6 GB, Rust 3.2 GB, Metal toolchain 0.8 GB, `work/src` with its Rust targets 2 GB, `build/` 0.7 GB, the
Docker image 0.3 GB. Two scripts help on a small disk:

### Retention

- `scripts/pision-clean.sh` keeps the newest build. **It also removes all stopped containers, dangling images and Docker's build cache on
  this computer, not only Pision's.** `--dry-run` only lists; `--deep` also removes what makes the next build quick. It never
  touches Docker's volumes.
- `PISION_ARCHIVE_DIR=DIR scripts/pision-archive.sh` copies the packages and a list of versions and checksums to
  `DIR/builds/`, and keeps the newest five there (`PISION_KEEP_BUILDS`). `--image` saves the Docker image as well.

## 7. The checks

What [checks.yml](../.github/workflows/checks.yml) runs, by hand. None needs a headset or firmware.

On a pull request, and on a push to `dev`, only the jobs run that the changed files need: a change to documents alone gets the job
`repository`, which always runs. `scripts/checks-plan.py` decides that and says it here, too: `scripts/checks-plan.py --base
origin/dev`. A file that none of its rules knows runs everything, and so does a run started by hand. `main` runs all but
`installer`, which needs a Mac and runs only where the files it reads, or the workflow, change. The last job, `result`, is green
when all that had to run is. **A test that reads a file of another part** needs a rule there; `scripts/test_checks_plan.py` finds
most of those that are missing.

GitHub cancels a job that gets no runner within 15 minutes, and that happens with Macs. If it happens to `installer`, `result` stays
green and says that these tests did **not** run. GitHub still shows the run as failed, which no workflow can change. Start the job
again, or run the tests on a Mac.

| Command | Needs | Time on a Mac with 12 cores |
| --- | --- | --- |
| `python3 scripts/check-content.py` | | 2 s |
| `python3 scripts/check-links.py` | | under 1 s |
| `python3 scripts/check-pr-hygiene.py --base origin/dev`, `python3 scripts/check-translations.py` | | under 1 s |
| `python3 -m unittest discover -s tests/host -p 'test_*.py'` | JDK, C++ compiler, GPU sources (section 2) | 35 s |
| `python3 -m unittest discover -s scripts -p 'test_*.py'` | | 3 min, on Linux faster |
| `python3 -m unittest discover -s gpu/perf` | | 1 s |
| `scripts/test-java.sh` | JDK, Android SDK | 10 s |
| `(cd tools/fwprep && ./with-apfs.sh vet ./... && ./with-apfs.sh test ./...)` | Go | 1 min |
| `scripts/build.sh && scripts/test-host.sh build` | NDK | 35 s |
| `scripts/build-vision-installer.sh test` | a Mac | 3 s |
| `scripts/test-gpu-patches.sh series` | | 1 min, and the time to clone the sources |

The tests that `scripts/test-host.sh build` makes run on arm64 Linux: `IDROID_TARGET=local scripts/test-host.sh` there, or with
a headset connected without that word.

`check-content.py` looks for keys, home directories, private addresses, mail addresses, files of a firmware or an app, and binary files
that are not listed. It does not see what has no form of its own: a serial number, a person's name or a piece of Apple's text.
