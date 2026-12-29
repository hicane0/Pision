<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# Full VR: the app's part

Pision shows visionOS in one way: all around the wearer, with a picture for each eye. `XrActivity` is an immersive OpenXR activity,
and `app/xr/jni/xr_host.c` is its host. How visionOS makes the two pictures and says from where they were drawn is in
[display.md](display.md); how the head, the eyes and the hands get into visionOS is in [tracking.md](tracking.md).

**[M]** was measured on the headset, **[R]** read in code or in a log, **[C]** checked on a computer against a made-up runtime.
What has no mark is how our own code works.

## How Pision opens

| The wearer | Happens |
| --- | --- |
| opens Pision, visionOS installed | Pision's sign and one line stand in the room while visionOS starts, then the Home View fades in |
| opens Pision, nothing installed | one plain page, the installation (`SetupActivity`) |
| presses the PICO button | PICO's menu is in front, visionOS runs on. Its work for the GPU rests for 450 ms ([gpu.md](gpu.md)) |
| goes to PICO's home | the session ends, visionOS runs on (`BackgroundService`). Opened again, it is there without a start |
| takes the headset off | the display sleeps, visionOS is told that it is not worn, and runs on |
| shuts visionOS down in visionOS | Pision closes |
| restarts visionOS in visionOS | the sign again, then the Home View |

Fixed are 2016 x 1712 pixels for each eye ([picture.md](picture.md)), gaze and pinch as the input, and PICO's sustained high performance
level. The wearer has two switches: whether the room shows behind visionOS, and 90 frames a second ([frames.md](frames.md)). A
developer's settings are reached through `adb` ([development.md](development.md)).

**gpu-host starts before ikernel**, and both have to know the picture's size: `--mode` and `--panel`. Both come from one
`VisionStart`, with `ikernel.args` already in it. If they differ, gpu-host scales every picture and the log has the error
`visionOS draws WxH but its pictures arrive in buffers of WxH`.

## The eyes

Field of view, place and direction of each eye come from `xrLocateViews`. visionOS takes them at its start only.

- A start waits up to 3 s for this session's eyes, and up to 8 s where none are known yet. Without an answer it takes the last ones
  known, else PICO's own field of view (47.5 degrees to each side, 43 up and down) and 63 mm.
- If they change while visionOS runs, the picture stays right as it is: visionOS goes on drawing for the eyes it was started with,
  and the host submits with the same ones. Only the depth is the former wearer's, until the next start of visionOS.
- Under 0.25 mm for an eye, or 0.005 in a tangent, is no change: the runtime's own answers differ by about 0.2 mm between sessions.
- visionOS's calibration service is told the same distance ([firmware.md](firmware.md)).
- The log says that eyes were taken and from where, never the numbers: they are the wearer's own.

## A frame

- Each XR frame sends the head's pose for the time at which the frame is seen, with both velocities.
- visionOS's picture goes to the runtime as one projection layer in LOCAL, with the pose **that picture was drawn for**. Without a
  new picture the last one is submitted again with its old pose, and PICO's compositor makes good what the head has turned since.
- During visionOS's first seconds its picture is head-locked, and so is the layer (VIEW).
- Axes: metres, x right, y up, -z ahead. The app never speaks of visionOS's own world; ikernel alone converts.
- The copy into the swapchain, and drawing without a copy: [frames.md](frames.md).

**Rules of the swapchain** that the host must keep (`xr_sync.h`, `app/xr/tests/sync_test.c`): an image whose wait timed out is
still acquired, and waited for again, never acquired twice; no image is destroyed while a copy uses it; a picture whose fence has
not signalled is not copied early.

**Which pose a picture gets.** One flat picture can carry one pose, while wakeboardd's layers each name their own. The host's side
takes the first layer that adds to the picture, stands in the room and has a valid anchor. If no pose is certain, the last picture
stays. Many pictures in a row with one pose come from visionOS's own choice of anchor, not from this step **[M]**.

**The strip at the edge.** In a quick turn an empty strip shows on the side the head turns to, since the last picture is turned to
where the head is now. Every five seconds the log says how far the head had turned. A field of view wider by 5 to 8 degrees on the
outer sides would hide it and cost 11 to 17 % of the sharpness.

### Nothing in view

visionOS does not clear a picture in which it draws nothing, because it tells Vision Pro's compositor which
part was drawn. Here the old icons would go along with the head. fwprep switches that off with a managed preference,
`LimitRenderingToFrameBounds` (`tools/fwprep/vision_render.go`). An empty frame then costs the GPU 5.4 ms, one with the Home View
10.7 ms **[M]**.

## Recentre

visionOS does it itself: on a Vision Pro the crown is held, here the host holds the Home key for 1.2 s (`xr_recentre.h`). PICO's own
recentre leads to it, and so does the board's **Home View**, held for 0.6 s; that one waits until the head is up again.

- The head's poses go on without a jump. The runtime says how far LOCAL moves, and the host takes that out.
- PICO recentres by itself each time the display comes on. The first picture of a session therefore waits until the key is up,
  about 1.2 s and 3 s at most. Otherwise the wearer sees the Home View jump.
- After a wake visionOS may move the Home View twice more, 2 and 4 s later. The cause is open.

visionOS fades the windows out, asks ARKit's world tracking for a new origin, and fades them in again. Our algorithm in `arkitd` answers
that ([tracking.md](tracking.md), "The world for apps"). Without an answer the picture stays empty for good.

**A head pose that is exactly the identity means "no pose yet"** to visionOS (`rcp::ComputedAnchorManager::update_computed_anchors`)
**[R]**, and a recentre then waits. A worn headset never gives it. A test must not either: use `tools/panel.py head 0.5`, not
`head 0`.

## What the wearer sees

| When | Sees |
| --- | --- |
| visionOS starts | the room, or black with the switch off, with Pision's sign and a quiet line |
| its first picture is there | it fades in, in 0.25 s, and the sound begins with it |
| visionOS shows | the room where it draws nothing, or black |
| the wearer looks down by more than 35 degrees | a board with Home View and Immersion |
| no picture for 0.4 to 0.5 s | visionOS's picture goes; after 1.5 s more the board says why |
| the headset does not know where the head is | the picture goes and the room shows, also with the switch off |
| visionOS starts, hangs or does not answer | below the sign a button, **Leave Pision**, which is held |

**Leave is held, not pressed** (`xbtn_leave` in `xr_buttons.h`), as it stands right before the wearer while visionOS starts and a short
pinch easily hits it. A pinch, or a controller's trigger, has to stay on it for 1.5 s while it fills from the left. A pinch that began
before the button came, or in its first 2 s, is nothing, also when the display slept in between. A short one ends nothing; the button then
says for 4 s that it wants to be held. Leaving does not end visionOS: opened again, Pision goes on with the same start.

**The room** is a passthrough layer (`XR_FB_passthrough`), else the alpha blend mode, else black.

**Black has to be said to PICO.** Making the passthrough object is enough to switch the see-through on, and pausing it does not
switch it off **[M]**. So with the switch off no such object is made before it is needed, and an opaque black layer lies under
everything in every frame.

## A visionOS that hangs

`xr_hang.h` and `VisionHang` end it and start it again. A `gpu-host` that ends is another case: iDroid's `Kernel.watchDisplay` sees that at
once and starts visionOS anew, without waiting for missing pictures.

- **A sign of life** is a picture drawn for another pose of the head than the one before.
- **The verdict:** 10 s without any picture, or 30 s of pictures without a sign. Only time counts in which the headset is worn,
  Pision has the focus and the head's pose is known. In the first minute after a start it is 30 s.
- **A still head** is no hang: where pictures come, the head must have moved by 3 degrees or 5 cm.
- **The driver's work does not count.** One pipeline can take the driver 23 s ([gpu.md](gpu.md)), so gpu-host says when it makes them.
- It is not done twice within five minutes. The log has the reason: `visionOS hangs: ...`.
- It does not see a start that never gets to the Home View. The Leave button is there for that.
- `app/xr/tests/hang_test.c` and `tests/host/VisionHangTest.java` hold the cases.

## The boundary

Pision has PICO's own VR boundary, as an OpenXR app has that asks for nothing. The wearer confirms it in the headset, and again
after the display has slept.

PICO also offers "MR safety", by the entry `enable_mr_safeguard` in the manifest: no boundary, but a warning of obstacles. Pision does
not use it **[M]**: PICO draws the warning only while the see-through is on, so with the room switched off there is none, and each
warning takes 225 MiB that do not come back while Pision is in front.

**A test package has that entry**, since a boundary can only be confirmed by a wearer:
`PISION_UNWORN_TEST=1 scripts/build-apk.sh`. **Do not wear it.** The log of each start says which package it is.

**The guard of a test nobody wears.** Such a package ends itself, with visionOS and `gpu-host`, as soon as somebody moves the headset. Its
host is `app/xr/tests/unworn_guard.c`, from `scripts/build-xr.sh`. A cloth over PICO's two wear sensors makes both say "worn", so they do
not tell a person.

- It looks at the head's direction at the start of every XR frame, from the first one on, also while visionOS starts or stands still. More
  than 10 degrees a second, or 3 degrees of tilt, in five of nine frames ends it. A headset that lay still was below 10 degrees a second in
  every frame its log counted **[M]**; a person who puts it on is not.
- Without a direction for 5 s it ends too.
- Each second it logs `guard: it lies still`. A script that starts such a test ends the package when that line stays away: before
  the session runs, and when the XR loop itself hangs, nothing else guards.
- `app/xr/tests/guard_test.c` holds the cases. A real lift on the headset was not tried.

## The crown

PICO keeps the turns of the headset's own crown for itself; an app does not get them. So the board has a field **Immersion**: look at
it, pinch, hold, and move the hand to the right for more or left for less, or along an arc. The whole range is 25 cm (`xr_crown.h`).

How visionOS takes it:

- SurfBoard listens to a HID service with usage page `0xff0b`, usage 1. fwprep publishes one (`crownServices`), and ikernel sends
  scroll events (`kernel/vision_input.h`).
- A turn opens two dials, for the immersion and the volume. The one looked at takes the turn. They close half a second after the
  last turn; one unit up and one down, four times a second, keeps them open **[M]**.
- A dial stands still for the first 70 units and then moves by 0.003 of its range for each **[R]**. A notch is sent as 20 units.
- With no environment open, a turn up brings one in **[M]**.

`tools/panel.py crown -5` turns it by five notches. The dials want to be looked at, so a script has to go on sending the gaze.

**For a new way to set the immersion.**

- **What is there.** The board's field, and the way of a turn into visionOS, above.
- **What is missing.** A way without the board, which the wearer has to look down to.
- **Where to begin.** `xr_crown.h` makes units of a hand's way and is tested by `app/xr/tests/buttons_test.c`; `xr_buttons.h` and `xr_scene.h`
  have the board. `PanelLink.crown` sends the units, wherever they come from, and visionOS shows its own dial for them.

## Performance level

The host asks PICO for sustained high for the CPU and the GPU (`xr_perf.h`) in every session. If the runtime warns of heat, it asks
for the level below until visionOS is entered again. OpenXR names this level as the one an app gets that asks for nothing.

## Checks

`scripts/build-xr.sh` runs the tests of `app/xr/tests/`. `host_test.c` drives the whole native host against a made-up OpenXR
runtime, Vulkan driver and visionOS (`fake_runtime.h`). What needs the headset, with and without a wearer:
[development.md](development.md).

`app/xr/tests/unworn_turn.c` is a host in which the head turns by itself, for comparisons without a wearer. It is built in place of
`build/xr/unworn/libpisionxr.so`, with the same guard. Do not wear it:

```sh
L=work/openxr/1.1.65
CC="$ANDROID_NDK/toolchains/llvm/prebuilt/darwin-x86_64/bin/aarch64-linux-android29-clang"
"$CC" -O2 -shared -fPIC -fvisibility=hidden -I "$L/prefab/modules/headers/include" \
  app/xr/tests/unworn_turn.c -Wl,--wrap=xrLocateSpace,--wrap=xrWaitFrame -L build/xr -lopenxr_loader \
  -lvulkan -landroid -llog -ldl -lm -Wl,-z,max-page-size=16384 -o build/xr/unworn/libpisionxr.so
PISION_UNWORN_TEST=1 scripts/build-apk.sh
```

What `adb logcat -s PisionXR` says in a good start, in this order: `the room can be shown`, `the eyes, from the runtime's views`,
`visionOS draws for each eye: its head follows from now on`, `visionOS's picture shows`, `visionOS's picture stands in the room`.
