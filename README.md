<p align="center">
  <img src="assets/pision-logo.svg" alt="Pision" width="96" height="96">
</p>

<h1 align="center">Pision</h1>

<p align="center">
  Runs visionOS natively on the PICO Space Pro.<br>
  No root, no flashing, no CPU emulation.
</p>

<p align="center">
  <a href="https://github.com/hicane0/Pision/releases/latest">Download</a> ·
  <a href="#roadmap">Roadmap</a> ·
  <a href="docs/dev-setup.md">Building</a> ·
  <a href="README.zh.md">中文</a>
</p>

---

Pision is an Android app based on [iDroid](https://github.com/tiann/iDroid) that runs visionOS 27.3 natively on the PICO Space Pro.
visionOS's system programs and apps are executed directly by the headset's arm64 processor. Everything runs on the headset itself, without
streaming and without a virtual machine.

> **In development.** The current version is 0.1.0. Pision contains no Apple software. Users download the visionOS firmware from
> Apple's servers themselves.

## Features

- Runs the Home View and built-in apps such as Safari, Settings, Photos and Notes, and supports immersive environments.
- Look and pinch, as on a Vision Pro. The head, eye and hand data come from PICO's tracking.
- Stereo picture, rendered by the headset's GPU, 60 frames a second by default and 90 as an option in the settings. 90 is more work for
  the GPU: three windows on the Home View reach the full rate, three windows in the White Sands environment get 38 to 48 frames, fewer than
  in the 60 mode.
- Installs unencrypted visionOS, iPhone and iPad apps (`.ipa`) without a certificate or an Apple Account.
- Supports sound, networking and a Pinyin keyboard.

The App Store, iCloud, push notifications, the microphone, external keyboards and game controllers are not supported.
The TV app opens, but it [cannot play films protected by FairPlay](docs/vision/apps.md#apples-apps).

## Requirements

| | |
| --- | --- |
| Headset | PICO Space Pro; other devices are not supported |
| System | PICO OS 6.3.3 or later |
| Storage | 40 GB free; about 21 GB in use after installation |
| Firmware | visionOS 27.3 (24N311), a download of about 12.5 GB |

## Installation

1. Download `pision-*.apk` from [Releases](https://github.com/hicane0/Pision/releases/latest). Copy it to the headset and install it there,
   or use `adb install`.
2. Open Pision and follow the guide:
   - **Lift the child process limit**: by default Android allows an app 32 child processes, and visionOS needs several hundred. Turn on
     "Disable child process restrictions" in Developer options.
   - **Get the firmware**: it is downloaded from Apple, and the download can be paused and resumed. If you already have
     `Apple_Vision_Pro_27.3_24N311_Restore.ipsw`, tap "I have the firmware file" and choose it.
   - **Install**: takes about one to two minutes.
3. Start visionOS and allow eye tracking and hand tracking. The first start takes up to about 4 minutes; keep the headset on. Later starts
   take less than a minute.

To update, install the new version over the old one. Uninstalling Pision also deletes visionOS and all data in it.

## Usage

| Action | How |
| --- | --- |
| Select | Look at the target and pinch thumb and index finger |
| Scroll, drag | Hold the pinch and move the hand |
| Go to the Home View | Look down and choose "Home View"; hold it to bring the windows in front of you |
| Set the immersion | Look down, pinch and hold "Immersion", and move the hand left or right |
| Quit | Settings → General → Shut Down in visionOS |

## Installing .ipa files

Open "Pision Apps" on the visionOS Home View, choose "Open → Add app (.ipa)", then choose the file. An `.ipa` can also be opened with
Pision from PICO's file manager.

The [release page](https://github.com/hicane0/Pision/releases/latest) has a sample app, `PisionTest-*.ipa`; its source is in
[guest/vision/test-app](guest/vision/test-app).

An `.ipa` downloaded from the App Store is encrypted and cannot be installed. Pision does not offer decryption.

> [!WARNING]
> Apps are currently not isolated from each other. An installed `.ipa` may read data of Safari, Photos and other apps. Install only
> apps you trust, and do not sign in with an important Apple Account.

## Known issues

- The first start takes up to about 4 minutes, during which the headset compiles shaders.
- When used for the first time after installation, some content pauses briefly the first time it is shown.
- The microphone, external keyboards and game controllers are not supported.

Report other problems as an [issue](https://github.com/hicane0/Pision/issues) and attach the logs: "Pision Apps → Open → Settings → Logs →
Share logs". Logs contain file names, app names and web addresses; check them before publishing. Report security vulnerabilities
[in private](SECURITY.md).

## Roadmap

| Stage | Content | Status |
| --- | --- | --- |
| **Stage 0: System start** | Downloading, unpacking and installing the firmware on the headset; `ikernel` runs visionOS's system services; the Home View; shutdown and restart | ✅ Done |
| **Stage 1: Picture and sound** | Metal to Vulkan; shader translation, compilation and caching; glass, RealityKit's materials and lighting; sound of the system and of apps | ✅ Done |
| **Stage 2: Spatial display** | OpenXR stereo picture; head tracking with six degrees of freedom; the headset's real eye distance and field of view; passthrough background; recentering; 60 / 90 frames | ✅ Done |
| **Stage 3: Input and apps** | Head, eye and hand data fed into `arkitd`; look and pinch, two-handed zoom; virtual keyboard and Pinyin; wear detection and sleep; built-in apps, volumes, immersive environments; networking; installing, updating and removing `.ipa` files | ✅ Done |
| **Stage 4: Deep integration** | Apps use the real hands and room; the picture is optimized for where the wearer looks | 🚧 In progress |
| **Stage 5: External devices** | Keyboards, game controllers and the microphone | ⬜ Not started |
| **Stage 6: Final version** | App isolation and permission management | ⬜ Not started |

### Stage 4: Deep integration

- [x] [Apps use both hands through ARKit](docs/vision/tracking.md#the-hands)
- [ ] [A new way to set the immersion](docs/vision/full-vr.md#the-crown)
- [ ] [Foveated rendering that follows the gaze](docs/vision/picture.md#foveated-rendering)
- [ ] [Planes and meshes of the room](docs/vision/tracking.md#the-world-for-apps)
- [ ] [Virtual objects lit by the light of the room](docs/vision/picture.md#light-for-objects)

### Stage 5: External devices

- [ ] [External keyboards](docs/vision/apps.md#external-keyboards)
- [ ] [Game controllers](docs/vision/apps.md#game-controllers)
- [ ] [Microphone](docs/vision/sound.md#the-microphone)

### Stage 6: Final version

- [ ] [Isolation of apps from each other](docs/vision/apps.md#added-apps-are-not-confined)
- [ ] [Permission management for apps](docs/vision/tracking.md#privacy)

### Not planned

- Decrypting App Store apps
- Supplying Apple's firmware
- Supporting systems other than visionOS

## How it works

The PICO Space Pro and the Vision Pro both have arm64 processors, so visionOS's programs run directly. What has to be replaced is Apple's
kernel and special hardware.

**Kernel.** Each visionOS process is an ordinary Linux process on the headset. Its system calls are caught by `seccomp`, and `ikernel`
returns the results as XNU would.

**Graphics.** visionOS uses Metal and PICO's GPU uses Vulkan. [reims-vgpu](https://github.com/steelbrain/reims-vgpu) and `metal2vulkan`
translate between them, and the stereo picture is shown through OpenXR.

**Tracking.** The positions of the head, eyes and hands are read from OpenXR and written into `arkitd`, visionOS's tracking service. The
system and apps use these data through Apple's own interfaces.

**Special hardware.** Hardware such as the R1 chip and the cameras is answered by `ikernel`, or handled by patches when the firmware is
installed.

Technical details are in [docs/vision](docs/vision/README.md).

## Contributing

Issues and pull requests are welcome; please discuss larger changes in an issue first. Building is described in
[docs/dev-setup.md](docs/dev-setup.md), the rules for contributions in [CONTRIBUTING.md](CONTRIBUTING.md).

## Credits

- [iDroid](https://github.com/tiann/iDroid): Pision's kernel, firmware processing and Android app come from it. 0.1.0 is based on
  iDroid 0.12.0 and the 67 commits after it.
- [reims-vgpu](https://github.com/steelbrain/reims-vgpu), metal2vulkan, Mesa, libadrenotools, LZFSE, liblzraven-rs, the OpenXR loader,
  and blacktop's firmware tools.

## License

Copyright (C) 2026 the iDroid and Pision authors (see the git history).

Pision is free software: you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the
Free Software Foundation, either version 3 of the License, or (at your option) any later version. The full text is in [LICENSE](LICENSE).

Pision is distributed in the hope that it will be useful, but **WITHOUT ANY WARRANTY**; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

Some directories contain code from other projects; its license is stated at the top of the file or in the license file of the directory.
The licenses of the other open source components in the package are shown on the app's "About and licenses" page.

## Legal

Pision is an unofficial project. It is not affiliated with or endorsed by Apple, PICO or the iDroid project. visionOS is Apple's software
and must be used in accordance with Apple's license agreement. Trademarks belong to their respective owners. The name and icon of iDroid are
not covered by the GPL's grant; see [TRADEMARKS.md](TRADEMARKS.md).
