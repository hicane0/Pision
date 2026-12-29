<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# Development and measuring with visionOS

What Pision adds to iDroid's [development.md](../development.md), which describes `ikernel`'s options, the scripts and
`tools/panel.py`. Where iDroid's text says `dev.idroid.panel`, the Java package here is `dev.pision.app`, and the application
id is `IDROID_APP_ID` (default `dev.pision.panel`; the public package is `io.github.hicane0.pision`, [dev-setup.md](../dev-setup.md)).

## Pision's pages

The app's icon opens visionOS all around the wearer ([full-vr.md](full-vr.md)). By `adb`:

```sh
A=dev.pision.panel/dev.pision.app
adb shell am start -n $A.XrActivity                    # as the icon does; with visionOS running it only shows it
adb shell am start -n $A.XrActivity --es worn yes      # the same without a wearer
adb shell am start -n $A.XrActivity --ez check_gaze true   # visionOS shows: the check of the eye tracking, nine points twice
adb shell am start -n $A.MainActivity --ez settings true   # the settings
adb shell am start -n $A.VisionAppsActivity           # the page "Pision Apps", as the small app in visionOS opens it (apps.md)
```

A package for others ([dev-setup.md](../dev-setup.md), "5. A package for others") takes none of the extras above, and its `MainActivity` is
closed to `adb` and to other apps.

The check's result goes to the log (`PisionXR`) and to `files/vision/gaze-check.log`: it is the wearer's own, keep it on the
headset.

The settings are a developer's page. The wearer has one page of their own (`wearers` in `SettingsActivity`), reached from "Pision Apps", the
guide, and the page that says why visionOS did not start ([starting.md](starting.md)): logs, language, about and licenses, deleting
visionOS, and two switches. These are the room behind visionOS and 90 frames per second ([frames.md](frames.md), "Why 60 and not 90"), where
the better value depends on the wearer. What has one best value gets no switch.

## Texts and languages

How texts and translations work is in iDroid's [settings-and-translations.md](../settings-and-translations.md). Different here: the
package and the page **Language** offer only the languages in `AppLanguage.OFFERED`, English and Chinese. Android takes a text that a
language lacks from English, and Pision's own texts are in these two only, so any other language would show a page in two.

- **A new text needs its Chinese in the same commit.** `scripts/package-res.py`, which `scripts/build-apk.sh` runs, puts the offered
  languages into the package and no other, and stops the build where one lacks a text. Its test: `python3 tests/host/package_res_test.py`.
- A headset set to Traditional Chinese gets the Simplified texts until `values-b+zh+Hant` has every one. Any other language gets English.
- iDroid's other translations stay in `app/res`. One that has every text (`python3 scripts/check-translations.py --require-complete
  values-es`) is offered by an entry in `AppLanguage.OFFERED`. `TAGS` and `NATIVE_NAMES` are the guest's languages, and have each
  offered one too.

## Which tests count

Pision keeps visionOS alone. For a change run what it touches of these: `scripts/build.sh`, `scripts/build-xr.sh`, `tests/host`,
`tools/fwprep`'s tests, and the Java tests that `scripts/build-apk.sh` runs (`scripts/vision-app-tests.sh` lists them). The
guest programs of `scripts/test-guest.sh` and `scripts/test-abi.sh`, `test-audio.sh`, `test-ftvc.sh` and `demo.sh` are for
iDroid's other systems. `scripts/install-ipa.sh` and its inbox are for iOS too; for visionOS use **Add app** on the page
**Pision Apps**.

Our own tests in `tests/host` have their names and the lines that build them in `scripts/vision-host-tests.sh`.
`scripts/test-host.sh`, which is iDroid's, reads that file after its own lists. Each group follows the test named by
`vision_after`, so the order stays the same.

`scripts/test-host.sh` stops at the first failure. Run the remaining tests by name with `build/host/NAME`. Some need a
limit of more than 2000 open files (`ulimit -n`).

GitHub's runners read the memory of new processes from outside, and each hole in shared memory that is read gets a page. So a
test must not take the number of resident pages (`mincore`) for what `ikernel` did.

## Options and switches

All that Pision added. A package for others takes no switch from an intent (`AppId.RELEASE`). Prefer a fixed value to a new switch,
and once a way is measured as the better one, delete the other together with its switch. `ikernel` and `gpu-host` end at an option
they do not know.

**`ikernel`**, one a line in `files/vision/ikernel.args`, read at the next start:

| Option | What it does |
| --- | --- |
| `--vision-eyes default\|L;R` | The eyes visionOS draws for; the app gives them. A picture for each eye, side by side on the panel, so the panel is twice as wide as one (`--panel 2880x1440`). `L` and `R` are 11 numbers each, with commas: the tangents of the field of view to the left, right, up and down (positive), then the eye from the head, position in metres and quaternion x, y, z, w. `default`, also without the option, is 90 degrees each way and eyes 63 mm apart ([display.md](display.md), "A picture for each eye") |
| `--no-memory-notes` | No memory warnings to guest programs; the level itself is still kept ([memory.md](memory.md)) |
| `--early-swap PCT[,SECONDS]` | In the first minute services that have been idle for `SECONDS` put their own memory into the host's swap while less than `PCT` % is available (default `50,3`; `0`: never) ([memory.md](memory.md)) |
| `--idle-exit N`, `--idle-early PCT[,PER_SECOND[,STAY]]` | How many idle services are ended a second while memory is critical (default `8`; `0`: never, before that neither), and before that, below `PCT` % available (default `25,2,300`; `0`: only when critical) ([memory.md](memory.md)) |
| `--idroid-policy pause,idle,swap` | iDroid's ways to need less in the background in place of ours, each by its name; without the option none of them (`none`). For measurements only: the way that does worse goes ([memory.md](memory.md), "iDroid's ways") |
| `--services-log` | Writes a table of all processes, their memory and whether they have something to do to `/private/var/idroid/services.tsv` every 5 s |
| `--trace-waits PROGRAMS` | For the named programs (as `--p-cores` names them), each thread that calls `mach_wait_until` ten times a second or more gets a `waits:` line about every second: how many calls, how many after their moment, and the least, the middle and the most in ms of `left` (from the call to the moment), `apart` (from one moment to the next), `busy` (from the end of one wait to the next call) and `ran` (the thread's CPU time in that). `--trace-waits backboardd` shows what visionOS's render loop has left before each frame ([frames.md](frames.md)) |

Two of iDroid's options behave differently with visionOS:

- `--log frames` also says for which room each picture was drawn (`frame view:`) and, while `arkitd` asks for the gaze, how old
  the newest gaze in its memory was (`gaze age:`, [frames.md](frames.md)). No log shows the bytes of visionOS's messages
  (`trap`), of IOKit calls or of a swap (`missing`): they carry the head, the hands and the gaze.
- `--probe` is armed in every process unless `--only` names some. Always name them: a breakpoint in the shared cache gives each
  process its own copy of the whole cache, and a full boot runs out of memory (8 GB were not enough).

**`gpu-host`**, one a line in `files/vision/gpu-host.args`, each `--env` and its value on two lines:

| Option | What it does | Default |
| --- | --- | --- |
| `--direct`, `--window-images` | draw into PICO's images; pictures of the window ([frames.md](frames.md), [memory.md](memory.md)) | the app gives them |
| `--surface-read-wait-ms`, `--no-uniforms` | a limit; a trace without the uniforms | 500 ms; off |
| `--env M2V_IDLE_LONG_MIB` | how much idle memory the Metal runtime keeps | 64 from the app |
| `--env M2V_PIPELINE_FILES` | the driver's pipeline data in small files (1) or whole in memory (0) | 1 from the app |
| `--env M2V_WATCH_PASSES` | names a command buffer that the GPU does not finish, with the pass it is in ([gpu.md](gpu.md), "Hangs") | 1 from the app |
| `--env REIMS_VGPU_LATE_PIPELINES` | a picture is shown without the layers whose pipelines are still being made ([gpu.md](gpu.md)) | 1 from the app |
| `--env M2V_TRACE_RUNS`, `M2V_TRACE_MAKES`, `M2V_TRACE_PASSES`, `RVG_DUMP_TEXTURES`, `PISION_GPU_TRACE`, `PISION_GPU_VA` | traces | off |

**Empty files** in the app's data, read at each start:

| File | What it does |
| --- | --- |
| `files/vision/vision-90hz` | visionOS's compositor at 90 pictures a second instead of 60. The switch in the settings makes and deletes it, and it goes when visionOS is deleted. The app gives `fwprep job` the option `-vision-90hz`, which sets or takes out the preference in the root. On the shell path give the option yourself ([frames.md](frames.md), "What sets the pace") |
| `files/vision/vision-keep-apps` | visionOS opens the apps of its last run again, if that ended properly: Power Off or Restart, not the app closed by hand. Without the file it starts with its Home View alone ([memory.md](memory.md), "Safari's windows") |

**Extras** of `am start -n APP/dev.pision.app.XrActivity`: `worn` and `check_gaze` as above; `test_tap`, a tap for tests; `marker_test`,
with a file `files/xr-marker`, shows who waits for an unfinished picture ([frames.md](frames.md)).

## Numbers on the host links

Pision's records and calls use the private ranges that iDroid leaves to forks ([numbers.toml](../contracts/numbers.toml);
`tests/host/test_link_numbers.py` compares it with the code).
A record starts with four ASCII bytes beginning with `IX`, read as a little-endian word. A private GPU operation is in `0x1000` through
`0x1fff`.

| Link | Direction | Numbers in use |
| --- | --- | --- |
| Panel | App or tool to `ikernel` | `IXNI` natural input, `IXHP` head pose, `IXTR` tracking frame, `IXHN` head now, `IXVW` test of wear |
| Panel | Both ways | `IXTW` offers tracking and tells the sender which kinds to send |
| Display | `gpu-host` to app | `IXRT` retire buffer, `IXVP` view position, `IXVQ` view orientation, `IXMK` time making pipelines, `IXXF` frame in an app image |
| Display | App to `gpu-host` | `IXXU` device UUID, `IXXV` driver UUID, `IXXB` image set, `IXXO` offered image, `IXSW` slower pace |
| Display | Both ways | `IXGH` handoff and its answer |
| GPU | `ikernel` to `gpu-host` | `0x1000` wait for any event, `0x1001` forget a texture name, `0x1002` purge a surface |

The formats are in `kernel/hostlink.h`, `kernel/display_link.h` and `kernel/gpu_link.h`. Both ends come from one build, and none of these
numbers is in a file that an update finds.

## An installation or update that stopped midway

What `fwprep` does when it runs again:

- **The disk image** `/dev/disk0s1` is checked for the APFS superblock (`checkDiskHeader`). `fwprep install` and `fwprep data` keep one that
  has it and make any other anew. The image holds no files of visionOS, those lie in the root. The app's `fwprep job` leaves it alone.
- **The patches of the shared cache:** before a place of several words is changed, a digest goes into
  `.pision-patch-<address>` beside the cache. Run the same update again after an interruption. It goes on only from a beginning that
  was written in order, for the same cache UUID, file, place, old and new words. The record is deleted once the change is on
  the disk. Without a record the usual check of the whole place applies. If an update interrupts a previous release's
  transition, the new job first completes the recorded replacement, then applies its own.
  For a checksum site, `fwprep` first saves the verified original bytes in `firmware/` beside the root, or beside the cache
  for a standalone directory. Keep these copies with the installation. They are checked again on recovery and stay available
  for a later release that restores the site ([what-stays.md](what-stays.md)).
  `fwprep job` marks the patches current only after checking the pinned cache UUID and finding every site across the cache files.
  The job also rechecks stamps that predate the coverage check. If a site is missing, restore the missing subcache from the same
  build before retrying. The standalone `cache -patch-only` command can still work on a subset of files.

## Looks, pinches and keys from a computer

visionOS takes a look and a pinch: `look`, `pinch` and `drag` of `tools/panel.py` send them, and `tap` and `swipe` become them. `head 20`
turns the head 20 degrees left. They enter through `arkitd`, as the wearer's own do ([tracking.md](tracking.md), "Controllers and tests").
Without a wearer visionOS shows no Home View, so say `worn yes` first, or start the app with it: `am start -n
APP/dev.pision.app.XrActivity --es worn yes` ([tracking.md](tracking.md), "Worn").

`type "text\n"` and `press cmd+l` plug in a hardware keyboard until the command ends, and type on it.

`listen` records visionOS's sound, stereo Float32 at the rate of the speaker ([sound.md](sound.md)).

## Measuring a frame

These run on the computer and read a log or a trace. How to get one: [frames.md](frames.md), "How to measure".

- `python3 gpu/perf/frame_chain.py GPU_HOST_LOG [--from S --seconds N] [--hz 60] [--timeline]`:
  visionOS in full VR, from the log of a `gpu-host` started with `-v --trace-frames --env
  M2V_TRACE_PASSES=1`: pictures a second (main passes, composites, swaps, pictures for the app), the swaps'
  intervals in ticks, the time of wakeboardd's round and of backboardd's main pass part by part, backboardd's
  frames by ticks (how many came on every tick in a row, how many took longer than one, and what those
  have that the others have not: a slow recording, a GPU that took longer, a long line), how busy the GPU
  was, the CPU locks of surfaces, and with `--timeline` a typical and a slow round event by event.
- `python3 gpu/perf/pace_rule.py GPU_HOST_LOG [--from S --seconds N] [--hz 60] [--answer MS] [--waits IKERNEL_LOG]`:
  visionOS's own choice between a frame on every tick and one on every second tick
  ([frames.md](frames.md), "What sets the pace"), replayed over the main passes
  of the same `gpu-host` log: the GPU time as the render loop takes it (from the host's recording of a pass to
  its end on the GPU, and `--answer` for the completion's way back to the guest, 0.5 ms unless given), its
  filtered upper bound second by second against one display interval, and whether that alone gave the loop a
  reason to leave full rate or to stay at half rate. With `--waits`, the `waits:` lines of an ikernel started with
  `--trace-waits backboardd` are read against the same rule.
- `python3 gpu/perf/gpu_account.py TRACE [--users FILE] [--stretch FROM SECONDS]...`: who
  had the GPU and at which clock, from a perfetto trace of `power/gpu_work_period` and
  `power/gpu_frequency` (both come to `adb shell perfetto` on a retail device): for each stretch of the boot
  clock, each Android user's share of the GPU's time (names from `pm list packages -U` in FILE) and the
  share of the time at each clock level. It tells another user's work on the GPU, such as the headset's own
  compositor, from the app's.

## Traps of a test without a wearer

- **PICO lets the display sleep** about a minute after a wake, and the tracking with it. visionOS then drops an open environment.
- **Keep the display awake for the whole start.** If `ikernel.log` does not begin within 10 s, PICO's guardian holds the activity back: put
  the display to sleep, wake it, start again. A time from the press contains the guardian's; one from `backboardd` does not.
- **The Home View moves after a wake.** Look, check the place in a fresh picture, then pinch; or open an app by its name.
- **The test package ends as soon as the headset is moved**, and says `guard: moved`.
- Only the package with PICO's MR safety starts without a confirmed boundary ([full-vr.md](full-vr.md), "The boundary").

## The clean-install test

The way of a new user, on a headset that has Pision already. It needs 45 GB free, about two hours and somebody who wears the headset.
It uses the package for others ([dev-setup.md](../dev-setup.md), "5. A package for others") under its own id, with the name "Pision Clean".
`begin` stops where that id is installed already, for `end` deletes it with its visionOS.

The computer:

1. `PISION_RELEASE=1 scripts/build.sh`, `PISION_RELEASE=1 scripts/build-gpu.sh lib host`, then `scripts/clean-install-test.sh build` with a
   key.
2. Shut the other visionOS down in its Settings. Then `scripts/clean-install-test.sh begin`.
3. `scripts/clean-install-test.sh logs` runs beside the test, `look` after each part.
4. `scripts/clean-install-test.sh end` removes the package and gives the child-process setting its former value back.

Do not open the other Pision from `begin` to `end`: the setting is the whole headset's, and Android would end its visionOS.

The wearer notes the time and what the page says at each step:

1. Open **Pision Clean**. Does the guide come, and can every word be read?
2. The page on child processes: does each of its two buttons lead anywhere? If not, the computer runs the command that the page shows.
3. Start the download. Once each: pause, Wi-Fi off for two minutes, close the app, take the headset off for five minutes. Does it go on from
   where it was?
4. Install, then **Start visionOS**. Allow eyes and hands, confirm PICO's boundary. How long until the Home View?
5. Ten minutes of use: Safari, Settings, the immersion, sleep and wake. Shut visionOS down and start it again.
6. **Pision Apps**: add an unencrypted `.ipa`, open it, remove it. Then **Settings** at the end of the page: share the logs.
7. Take the hands' permission away in PICO's settings and open Pision Clean. Is there a way out? Give it back.
8. Last: Settings, **delete visionOS**. Does the guide come at the next opening, and is the space back?

## After a test on the headset

`tools/vision_tour.py off` puts the display to sleep, waits for the end of
PICO's tracking and says whether the headset charges. The tracking goes on for up to three minutes with the display
off (`close 6dof by sleep done` from `PvrTrackingService`) and draws more than the cable gives, so
`c=` in `healthd`'s battery line is negative until then. Every wake begins that time anew: do not wake it to look.
