<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# Starting visionOS

**[M]** was measured on the headset, **[R]** read in the firmware or a log, **[I]** inferred.

## The way of a start

1. PICO's guardian holds `XrActivity` until the headset is worn, tracked and has a boundary. Until then nothing of Pision runs.
2. The app brings the root up to its own version: `GuestFiles.install` runs `fwprep job` (patches, the list of jobs, preferences) and
   `fwprep registry`. A root that is current is not written to.
   The app also sets visionOS's time zone to the headset's.
3. `gpu-host` starts, then `libikernel.so` with `launchd` as process 1.
4. `backboardd` makes RealityKit's render server, `SurfBoard`, the shell, waits for it, and `RealityLauncher` draws the Home View.
5. ikernel sees the first picture that shows something and writes `/private/var/idroid/home-ready` (`kernel/vision_picture.cpp`).

| | Time |
| --- | --- |
| A later start, from `backboardd` to the Home View | 17 to 32 s **[M]**. About 200 other programs start in the same seconds |
| **The first start** | 85 to 229 s, so up to about 4 minutes **[M]**. The driver makes the GPU's pipelines while visionOS draws ([gpu.md](gpu.md)) |
| The first start after an update of Pision | 29 to 40 s; the list of pipelines is kept, and they are made again **[M]** |
| With the display asleep | about twice as long: Android gives the app two cores |

**No list of pipelines is shipped** to shorten the first start: a line of it holds a whole message of Metal's, with names of Apple's
functions and values of constants, and nothing taken from the firmware goes into the package.

## The jobs that are taken out

`launchd` reads its jobs from one cache, `/System/Library/xpc/launchd.plist`. fwprep writes it anew from the original without those of
`visionDisabledLabels` (`tools/fwprep/vision.go`), each with its reason there. They need hardware that is missing and would end and start
again for ever, as `realitycamerad` and `watchdogd`, or keep others waiting, as `fairplayd.H2`. Services that only cost memory:
[memory.md](memory.md), "Programs".

The registry has no `bora` node, the R1 chip's: `launchd` itself runs that chip's loader early, and waited 20 s for it.

Jobs that look useless and stay:

- `cvcalibrationd`: backboardd asks it for the lenses, and ends without an answer ([firmware.md](firmware.md)).
- `polarisd`: a patch lets it live without its watchdog in hardware; the user experience manager needs it.

## The Home View without a press

Two things would keep the first picture black until somebody presses Home:

- **The head's origin.** visionOS places the Home View for a head at the origin, and closes it when the wearer has moved about half a metre
  from there. The first pose it gets must therefore be the origin. ikernel makes it so ([tracking.md](tracking.md), "The head").
- **Siri's orb.** `assistantd` prepares it at each start, and its scene could take the place of the Home View. fwprep sets
  `Prewarm Orb Enabled` to false. Siri itself stays on.

**A safety net** presses Home if no picture comes (`kernel/vision_home.h`), after 40 s at the earliest, and only while the GPU makes
nothing. It leaves a line for each start in `/private/var/idroid/home-net.log`. It is for the rare start that stays black without these two
causes.

**wakeboardd's patience.** By default it ends backboardd after 2 s without a picture, but one pipeline can take the driver 23 s with an empty
cache. So fwprep sets `hmd.late-frame.kill-age` to 60 s. The price: a backboardd that hangs is restarted after a minute.

## When a start fails

`VisionFailure` tells the cases apart, and `VisionFailedActivity` shows a page with "Try again", "Logs" and "Settings":

- Android's limit on child processes, too little storage, too little memory;
- a step before the start that failed, or took more than 120 s ("Steps that must not fail" below);
- `gpu-host` or `ikernel` that ended;
- a display link that cannot listen. Its name has the app's user id in it, so that two copies of Pision do not meet;
- a start that takes more than 10 minutes with Pision in front (`SlowStart`).

**What the wearer reads meanwhile.** A first start says that it takes about four minutes and, minute by minute, how long it has run in
front of them. There is no bar, as visionOS does not say how far it is. It counts as the first until the Home View has been up once since the
installation or the update (`vision-home-seen`), also when it is left and opened again in the middle: that goes on with the same start.

A visionOS that hangs later: [full-vr.md](full-vr.md), "A visionOS that hangs". The logs of the last five starts are kept in
`files/vision/starts`.

**Two systems at once** share the TCP ports that `launchd` opens on the loopback (1080, 1083, 8021, 62078). The second one does not get
them, and runs without **[M]** (in a container); Pision uses none of them. Every other socket, pipe and file is in the app's own folder
(`tests/host/test_shared_names.py`). Two packages of Pision are not made to run at the same time: shut one down first
([what-stays.md](what-stays.md), "Two packages on one headset").

### Steps that must not fail

Before each start the app brings the root up to its own version. visionOS does not start with half of it: when a needed step fails,
`gpu-host` is ended and the page says that visionOS could not be made ready. "Try again" does the step again, and an interrupted patch
of the shared cache goes on where it stopped (`vision_pending.go`).

| Step | Needed | Why |
| --- | --- | --- |
| `PisionARKit.bundle` into the root | yes | head, eyes and hands come through it alone, in the form that this `ikernel` writes |
| `fwprep job`: the list of jobs; the patches of the shared cache, `wakeboardd` and `cvcalibrationd`; our functions in `wakeboardd`'s Metal library | yes | without them programs look for hardware that is missing, and end, or the picture is wrong |
| `fwprep registry` | yes | says to visionOS which hardware there is, and goes with this `ikernel` |
| `fwprep job`: the lists of apps, and the settings of sound, Home View, assistant, text and frame rate | no | visionOS runs with its own, or those of the last start |
| The speaker driver, the DNS bridge, the installer of apps | no | visionOS runs without sound, names or new apps |

What is not needed and fails is a line in the log ("fwprep: cannot …"). `tools/fwprep/vision_required_test.go` and
`tests/host/VisionPrepTest.java` hold this table. A developer's own program (`ikernel.run`) starts all the same.

## Before the first start

**The guide keeps no note of how far somebody came.** At each opening `VisionGuide` looks at what is there and shows the first step that is
open: Android's limit of child processes, then the download, then the installation. So it goes on at the right page after Pision was closed
or the headset restarted. The limit comes before everything, also when visionOS is installed: switching the developer options off brings
it back, and visionOS is not started under it, whether by the icon, by its own restart or after a hang. `XrActivity` asks for the eyes
and the hands at each opening for as long as they are missing. `tests/host/VisionGuideTest.java` holds the cases.

`HeadsetCheck` looks at the headset before 12.5 GB are downloaded: no OpenXR runtime, a headset that is not PICO's, or under 13 GiB of
memory as Android counts it stop the guide. Another PICO, or an older system than PICO OS 6.3.3, is only named. After a refused
permission for hands or eyes, `VisionAllowActivity` says what will not work.

**The limit of child processes** can also be lifted from a computer; the guide shows the command where the switch does not help. The second
one puts the headset back as it was, for whoever deletes Pision:

```sh
adb shell settings put global settings_enable_monitor_phantom_procs false
adb shell settings delete global settings_enable_monitor_phantom_procs
```

The whole way of a new user is tested with `scripts/clean-install-test.sh` ([development.md](development.md), "The clean-install test").

## Tried, and not used

- **The three programs in front at a higher priority:** no measurable gain, in Docker or on the headset.
- **XNU's "adaptive" jobs in the background:** ikernel gives threads no priority by the kind of job. Pushing these jobs back makes
  backboardd slower, because it waits for some of them, and nothing here lifts a job that somebody waits for.
- **visionOS before the activity:** it would save up to 12 s when PICO asks for a boundary, but visionOS takes the eyes' distance at its
  start, and only the activity can ask for it.

## Without a headset: Docker

The Linux container boots visionOS to its shell on an arm64 computer, without a GPU and so without a picture. `backboardd` and
`wakeboardd` end for want of a Metal device; everything that does not draw can be looked at.

```sh
docker build --platform linux/arm64 -t pision:latest .
FW=/path/to/the/members/of/the/IPSW          # with their SHA256SUMS
docker volume create pision-vision-root
docker run -d --name pision-vision --platform linux/arm64 --security-opt seccomp=unconfined \
  -e IDROID_DEVICE=RealityDevice14,1 -e IDROID_FIRMWARE_DIR=/fw -e 'IDROID_ARGS=--log missing' \
  -v pision-vision-root:/data -v "$FW:/fw:ro" pision:latest
docker logs -f pision-vision

# After a change of fwprep, for a root that is there:
docker run --rm -v pision-vision-root:/data --entrypoint fwprep pision:latest job -root /data/root
docker run --rm -v pision-vision-root:/data --entrypoint fwprep pision:latest registry -root /data/root
```

Making the root takes about two minutes and 34 GB for a moment, 21 GB afterwards. `launchd` runs after less than a second; about 180
processes stay. `scripts/triage-log.sh LOG` sorts what failed.
