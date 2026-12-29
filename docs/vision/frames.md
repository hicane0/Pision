<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# A frame in full VR

How a picture gets from visionOS to PICO's display, what sets its pace, how long it takes, and what was tried to make it better.
visionOS 27.3 (24N311) on a PICO Space Pro (Adreno 840). Marks: **[M]** measured, **[C]** follows from code, the
firmware's included, **[I]** inferred.

Unless a line says "with a wearer", the numbers were measured without one, with a made-up head. A worn headset has more to do.

## The chain

1. `backboardd` (the shell's render loop, RealitySimulation) asks for the head's pose, takes a drawable, and records its picture:
   **the main pass**. The GPU draws it.
2. `wakeboardd` (the compositor) records its composite of the newest finished picture on its next tick, waits for the GPU and swaps.
3. `ikernel` passes the swap to `gpu-host`. This draws the picture **straight into an image of PICO's swapchain**.
4. The OpenXR host in the app releases that image with the pose it was drawn from. PICO's runtime turns it for the newest head at
   each refresh, 90 a second.

A typical round with the clock at 60, **[M]** in ms after the tick: the composite recorded 0 to 0.3, drawn 1.3 to 1.8; the main
pass recorded 0.3 to 2, drawn 2.2 to 5.6; the swap at 4.5; the app's picture drawn at 5.8. Then everything waits for the next tick at 16.7.

## What sets the pace

**visionOS's clock** is 60 a second, which `wakeboardd` takes by itself for the display it believes it has.
PICO's display has 90 refreshes, so a picture stands for one refresh and the next for two. **90 frames per second** in Pision's settings,
off by default, brings 90 at the next start. The switch is an empty file, `files/vision/vision-90hz`: with it `fwprep job` sets
`hmd.compositor.fps`, without it the job takes that out again. It is for that clock alone.
The same with either **[C]**: the panel's rate that `ikernel` tells visionOS and Core Animation (`--refresh`, the display's 90), the
rate the app asks of OpenXR (the highest offered, 90), and the pace without the focus (30, [gpu.md](gpu.md)).

How often there is a *new* picture is for the render loop, by two rules of its own.

**1. When nothing moves it leaves ticks out [C].** A frame is skipped only if no render data changed, nobody asked for a frame, the head is
within 1 mm and small angles of the last frame's pose, and at most two frames in a row were skipped (`RedundantFrameSkipAllowance`). So a
scene at rest has about 20 to 25 new pictures a second at 60, 30 at 90 **[C]**, and that is right. A window that is dragged and a page that
scrolls get one on every tick. **[M]** A window carried at 60: 59.5 pictures a second, 713 of 720 swaps with exactly one new picture.

**2. When a frame takes too long it goes to half rate [C].** The loop measures two times and filters each (a Kalman filter, plus
or minus two standard deviations):

- *the GPU time*, from the end of its own encoding to the command buffer's `GPUEndTime`. Everything of ours after the guest's
  commit is in it;
- *the wait* that is left when it asks to sleep before the next frame. A loop that asks late has the lateness added to the GPU time.

If the GPU time is over one interval and the wait does not cover the excess, it draws every second tick, holds that for 225
frames, then tests full rate for 23. **[M]** This can be seen in the logs: 249 frames two ticks apart, 21 one tick apart, and
again. `gpu/perf/pace_rule.py` replays the rule over a log.

- **One late pass costs a whole test.** The compositor looks for a finished picture once a tick. A pass that ends just after the
  look is found a tick later, the loop has no free drawable until then (there are three, as on a Vision Pro), so it asks late from
  then on.

### Why 60 and not 90

**[M]** Pictures a second, the same movements at both rates, one start for each:

| Scene | At 90 | At 60 | GPU busy, 90 / 60 |
| --- | --- | --- | --- |
| Three windows, one carried | 89, 91 % of them for exactly one refresh | 60, one refresh and two in turn | 60 / 58 % |
| A page scrolled | 86.5 | 59.5 | 65 / 63 % |
| White Sands, one window carried | 69 | 60 | 88 / 74 % |
| White Sands, three windows and a volume, at rest | **47.5** | **59.4** | **98 / 81 %** |
| the same, one window carried | **37.9** | **43.8** | **96 / 87 %** |

Without an environment 90 is steady and the better picture. In an environment with several windows it gives fewer pictures than 60,
less evenly (at rest 29 % stood for one refresh, 47 % for two, 21 % for three), and holds the GPU at its limit and its highest
clock, 902 MHz. So 60 is the default, and 90 is the wearer's choice.

**What a picture may cost [C].** By the second rule visionOS never goes from 90 to 60: it draws on every tick or on every second
one. At 90 a picture has 11.1 ms, and what takes longer comes 45 times a second; at 60 it has 16.7 ms, and else 30.

- **[I]** White Sands with windows takes 13.5 to 16 ms. For 90 it has to lose 2.5 to 5 ms.
- Two values are left as they are: `FrameTimingBias`, visionOS's own preference (2), which goes to half rate sooner and changes less often
  when it is higher; and the display's 90, where PICO also offers 72 (13.9 ms, each picture for one refresh).

What 90 costs besides:

- **At rest [C]:** half as many main passes again (30 a second for 20) and half as many composites again (90 for 60).
- **Heat [M]:** in White Sands with three windows the skin had 40.0 degrees at 90 and 39.5 at 60 after some minutes.
- **Memory [C]:** nothing by itself. The number of drawables, of PICO's images and of the window's pictures is the same. **[M]** The
  three pictures of the window are enough at 90 too: of some 1060 reports in `gpu-host.log` one had a wait.

## Who else has the GPU

PICO's compositor runs at the highest priority, 1.1 ms of work in each refresh, about 10 % of the GPU. A pass of ours that is on
the GPU at that moment stops for it and loses about 1.5 ms. Its beat is PICO's and drifts against ours, so no fixed place in a
tick avoids it. **[M]**

**With a wearer the GPU has more to do.** With pictures that are copied, a dragged window fills it to 84 to 97 %; without a wearer the
same drag leaves it 38 % idle **[M]**.

A carried window costs about twice a frame at rest (6.0 against 4.3 ms), 1.85 ms of it for its shadow, which visionOS draws with
tile functions.

## How long it takes

Medians, clock at 60, two layers of 2016x1712. At 90 the waits for a tick are a third shorter **[C]**:

| From | To | |
| --- | --- | --- |
| The loop's wake | the GPU begins the main pass | 4.4 ms **[M]** |
| The question for the pose | the swap | 21.5 ms on time; 38 when the pass ends after the tick **[M]** |
| The swap | the app's picture drawn | 4 to 5 ms **[M]** |
| The picture in the app | the display | 26 to 29 ms, 35 with a wearer and pictures that are copied **[M]** |
| **Together** | | **about 60 ms on time [C]** |

- Turning the head shows little of it, as PICO turns the picture at the last moment. What a wearer sees is the empty strip at the
  edge, near things that lag when the head moves sideways, and a window that lags behind the hand.
- With the clock at 60, pictures stay for 1, 2, 1, 2 refreshes. The app cannot make that more even. At 90 they stay for one, or at half
  rate for two.
- A video keeps its own rate: 30 pictures a second are three refreshes each, 24 are three or four, 60 are one or two **[C]**.
- The gaze is read when the loop takes its drawable. Reading it later would gain only 3 to 5 ms.
- `ikernel --log frames` writes `gaze age:` lines for the part from the app to `arkitd`. PICO does not say how old its gaze is
  ([tracking.md](tracking.md), "The record").

## What costs time without need

**A lock that copied the whole picture.** `wakeboardd` takes a CPU lock on the finished picture around each swap. On Apple's
hardware that is free. Here a lock means that somebody wants to read, and `gpu-host` would copy 27.6 MB off the GPU and back: 12 ms a
swap, 44 pictures a second. Between the lock and the unlock no pixel is touched, so `fwprep` leaves the two calls out
(`tools/fwprep/vision_swap.go`). **[M]** 59.9 swaps a second without them. `gpu-host -v` writes `surface locks:` lines that would show
another program doing the same.

**A memoryless target for each frame.** visionOS makes its 4-sample colour target anew for every frame. Qualcomm's
driver gives it its pages when a descriptor names it as an input attachment, 106 MiB and 7.6 ms each time. The runtime keeps
such a target for the next frame of the same form (at most 256 MiB idle), and names only the colours a draw reads. **[M]** Turning
a command buffer into Vulkan work fell from 14 to 2.6 ms.

**General pipelines at every opening.** CoreRE draws a new kind of layer with a general pipeline until the exact one is compiled.
On an Adreno 840 that one takes 50 to 100 times as long, 100 to 300 ms a frame. CoreRE's own setting `fallbackRenderingMode` = 2
leaves the layer out until its pipeline is there; `fwprep` sets it for `backboardd` (`tools/fwprep/vision_render.go`). **[M]**
Slow GPU work in the same steps fell from 6.5 s to 0.2 s. The price: some layers are missing for about 0.4 s as an app opens.
Waiting for the compile instead made standstills of 1.7 s.

**The GPU's end.** The moment at which the guest's thread takes the answer is 0.5 ms late as a `GPUEndTime`, and the loop would count
that as GPU time. `gpu-host` hands its clock and the CPU's counter over with each answer, and the bundle places the end by them, never
before the truth (`gpu/bundle/gpu_end_clock.h`).

**The XR frame does not wait for a picture.** If it waited for a free image, the head that visionOS is told would be late too. The
picture waits instead (`app/xr/jni/xr_wait.h`).

## Drawn into PICO's images

`--direct`, always on in full VR. The app finds the memory of the runtime's swapchain images and passes the files to `gpu-host`,
which draws visionOS's picture there. Only the image's number and a fence come back.

- The runtime does not say which files are its images. The app paints through the runtime's own image, looks for the pattern
  through each new file of the right size, and then tests the ones it found by writing. If anything differs, one line in the log
  says why and pictures are copied.
- `gpu-host` draws only into an image that the app offers, one at a time (`gpu/host/direct_offer.h`). Without an offer it sends a
  buffer, which the app copies.
- **Pose and picture go together.** A picture is released and its pose set in one step. A direct picture that a copied one
  overtakes is never shown. One buffer that follows a waiting direct picture within 8 ms *with the same pose* is dropped instead.
- The layout: the renderer ends in `PRESENT_SRC_KHR`, the host changes it to `COLOR_ATTACHMENT_OPTIMAL` before the image goes out,
  and it comes back so.
- Every few seconds, until it is sure, the app compares 288 points of an image with the next picture, which it has copied for that.
- **[M]** The copy costs about 0.2 to 0.5 ms of GPU time a picture. In one comparison the direct way showed a picture 14 ms
  sooner; at the Home View without load there is no difference.
- Many pictures go to PICO before the GPU is done with them, by up to 4 ms. The app's XR thread is held until
  such an image is done **[M]** (`--ei marker_test 20` with a file `xr-marker` shows it); which call holds it is open.

## Tried, and not used

| What | Result |
| --- | --- |
| **The hold**: `gpu-host` waits for PICO's next image, and visionOS with it | in a model no copy and no unseen picture, at the price of 6 to 9 ms of age. On the headset at 60 nothing gained |
| **The tick by the beat**: visionOS's tick is moved to PICO's beat | in a model every frame has a new picture. On the headset at 60 it hunts, and visionOS drew 37 instead of 45 pictures a second. At 90, while a window was carried, it did not change the pace |
| Telling Android the frame's GPU work through its performance hints | the GPU's clock did not follow, in four scenes |
| The app's setting "High" (sustained performance level) | no higher clock |
| Waiting a few ms in the app for a newer picture | up to 4 ms fresher, in a model only |
| Showing the older of two waiting pictures first | saves 1.4 of 100 pictures in a model, not more even |

Other facts worth knowing: visionOS's threads run on the six slower cores, the two fastest were never used. A slow recording is
`backboardd`'s own work, not a missing CPU. After a compute pass that writes a buffer, a patch for Qualcomm's driver makes the
queue drain; `M2V_TRACE_PASSES=1` writes `m2v-drain` lines that name the dispatch.

## How to measure

Counts and times only: none of these logs holds a pose or a pixel.

- `files/vision/gpu-host.args`: `-v`, `--trace-frames`, `--env` and `M2V_TRACE_PASSES=1`, one to a line.
  `files/vision/ikernel.args`: `--log`, `frames`. Take them out afterwards.
- `gpu/perf/frame_chain.py`: pictures a second, intervals in ticks, each part of a round, a typical and a slow round step by step.
- `python3 gpu/perf/pass_cost.py gpu-host.log` groups passes by target, sample count, attachment operations and whether
  rendering restarted. `--draws` separates different sets of draw names. `--begin` and `--end` select a range of `commit`
  times in nanoseconds, end excluded. After `>` the load is 0 for load, 1 for clear and 2 for discard. After `+` the store
  is 0 for store and 1 for discard, including late changes. Counts cover the labelled attachments once per aspect.
  A restart can store and reload them again. Timings include stalls and overlap where a render pass includes tile work
  and dispatches. For fragment counts, add `--env` and `M2V_TRACE_RUNS=1` on a separate run. Queries cost time and
  may run out, so compare counts only where draws and reports match.
- With the pass trace, `M2V_TRACE_RESOURCES=251` samples every 251st traced draw and independently every 251st direct
  dispatch. `m2v-resources` shows the extended-range map, texture variant bits, render inputs and up to eight direct
  bindings. Image fields give dimensions, Metal and Vulkan formats, usage in hex, view format count, home layout,
  backing and bytes. Compute bindings include the slot and whether it writes. They do not include indirect handles.
  Compare with `M2V_XR_MAP_ON_DEMAND=1` to start lowerable pipelines without the general map even after a coded texture
  has lived. Uses that need it still select the mapped variant. Allow for the first use to build another pipeline.
  Both switches are off by default.
- `gpu/perf/pace_rule.py`: the loop's rule over a log; `--waits` reads an `ikernel` started with `--trace-waits backboardd`.
- `gpu/perf/gpu_account.py`, `gpu_batches.py`, `frame_sched.py` read perfetto traces: whose work the GPU did, what a pass waited
  for, what a thread did. The configuration is in each script.
- With a wearer: `adb logcat -s PisionXR` has `pacing:`, `the rhythm:` and `the XR frame, from xrWaitFrame to xrEndFrame:` every
  five seconds, and PICO's own meter is `PxrMetric`.
- Without one the session keeps the focus for about a minute after each wake of the display ([development.md](development.md)).
  Compare only within one start: two starts differ by more than most changes do. Check in a picture that a window was really
  carried.
