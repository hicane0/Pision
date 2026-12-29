<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# visionOS's Metal on the headset's GPU

What visionOS asks of Metal that iOS did not, how it is answered on an Adreno 840 (Qualcomm's driver 0x80357000), why the first
use of anything is slow, and what is known of the GPU's faults and hangs. How the GPU part is built and how patches are kept is in
[gpu/README.md](../../gpu/README.md); each patch's own text says what it does and how it was tested.

Marks: **[M]** measured on the headset, **[T]** by tests on a computer (lavapipe, or a Mac's own Metal), **[C]** read or follows
from code, **[I]** inferred.

## The pieces

| | |
| --- | --- |
| The Metal bundle | `reims-graphics.bundle`, loaded by the guest's Metal. visionOS gets the iOS objects, marked for its platform (`build/gpu/bundle-xros`) |
| `gpu-host` | an Android process that takes the guests' command buffers and speaks Vulkan. `gpu/host/` is ours, over `reims-vgpu` and `metal2vulkan` with our patches |
| Docker | has no GPU: `--gpu-record` answers what a driver asks before it opens a context and nothing after. `backboardd` ends there, everything else runs |

A process sends its short calls to `gpu-host` in their order, over one connection. A call whose answer can wait for the GPU, for
another process or for a compile takes a connection of its own (`is_long_blocking_call` in `kernel/gpu.cpp`): behind it the call
it waits for would never leave the process.

A pipeline or texture that cannot be made is refused, with its name and the reason in `gpu-host.log`. That is Metal's own answer
to an app, but QuartzCore ends its process when a pipeline of its own is refused. So look for `pipeline refused` first.

## What visionOS needed

- **Extended-range colours.** `BGRA10_XR` (552), `BGR10_XR` (554) and their sRGB twins (553, 555) lie as Metal's codes in ordinary
  images. The shader does the sRGB transfer on colour and leaves alpha linear. For 555 it can decode before filtering a 2D or
  2D array texture bound at a slot. For 553 and for 555 through a handle or an anisotropic sampler, it filters the codes first,
  so edges of scaled layers can be darker than on Apple's hardware. `BGR10A2Unorm_sRGB` (628) is 586 with red and
  blue exchanged, bit for bit. **[T]**
- **The layers' material, `fsCALayer`,** reads the colour below it. Where that reading is only a blend (`factor * colour + own`),
  the translator makes a device blend of it, which runs once a pixel and not once a sample. **[M]** The Home View then costs 12 %
  fewer cycles. A colour outside the gamut in a translucent layer comes out slightly different.
- **A fade** such as the immersion mask reads one sample instead of four. Shader inputs are read directly, as Qualcomm's driver
  reads at the pixel's centre by itself.
- **Tile functions** run between two halves of a pass: the attachments are copied out, the function runs as a compute dispatch,
  and what it stores is copied back. The result is Metal's, the cost is not. Refused are passes of more than one sample, explicit
  imageblocks and a few formats. Before the first draw the host scans the pass for tile dispatches. Only the transient
  colour slots those dispatches use switch to ordinary backing that allows copies. Other passes keep their lazy images.
  The runtime still checks each copy direction at dispatch and counts a refusal as `Draw-TileAttachment`, naming the
  tile function on the first such refusal.
- **Depth mitigation.** With a 2016 x 1712 picture per eye, `backboardd` runs this tile function in a separate 403 x 342
  single-sample pass. It reads four colours and changes the depth difference in slot 2. Slots 1 and 3 hold intermediate
  depth values in memoryless `RG16Float` and `R16Float` colours. Together they need about 0.79 MiB of ordinary texels per
  live pass before alignment. The two-layer, four-sample eye pass is separate.
- **Function tables in render pipelines,** which RealityKit's materials call through to fetch their attributes.
- **Stereo draws.** Each amplification sets its eye, layer and viewport, including the first one after the previous
  draw ended on the other eye. `REIMS_VGPU_OLD_EYE_PUSH=1` leaves the first update unmarked for comparison.
  The GPU host logs this setting when it opens the device.
- **Visibility queries.** A fragment function whose only effect is a buffer store can disappear on Qualcomm's driver.
  Give it an output, including on XR10, and disable colour writes at the draw. A saved shader needs the same static
  write mask as a fresh one. For comparison, `REIMS_VGPU_OLD_STORES=1` restores the old record handling and skips
  XR10 for this workaround. The GPU host logs the setting when it opens the device.
- **A buffer's address.** The bundle asks the host where the memory lies when a `gpuAddress` is first read, and what is reachable
  by an address only is kept up to date.
- **Large creates.** A pipeline's create can be over 32 KB; it goes to the host in parts, up to 64 KB.
- **The frame's depth** is not resolved for the compositor, as nobody reads it. If a process reads such a texture after all, the
  bundle writes them again from then on and says so.
- **A layer that is only cleared** is drawn at one sample.

Not supported: people breakthrough (`fsBreakthroughMesh*`), which wants imageblocks and cameras.

**Traps of this driver.** An optimal image takes device memory only. An `A2R10G10B10` image with a list of view formats has red
and blue exchanged in the other formats' views; ours is made without the list. A memoryless image gets its pages at the first
descriptor that names it ([frames.md](frames.md)). There is no `VK_EXT_external_memory_host`, so shared heaps are copies. A pass
that is ended in the middle stores and loads all samples: **[M]** 8.5 instead of 3 ms for the main picture, so memoryless passes
are kept in one piece.

## Pipelines: slow the first time

The driver compiles each pipeline when it is first needed: usually 0.3 to 0.5 s, some up to 20 s. With an empty cache a start has
two thousand of them.

**Made ahead.** `gpu-host` keeps what was made (`files/vision/gpu/precompile`), the form each draw needed too. After an update
that empties the driver's cache the app has them made again before it starts visionOS (`PipelinesAhead.java`): **[M]** about 2000
in 3 minutes, and no draw waits longer than 0.16 s afterwards. It gives up after 15 minutes, or 3 without a step. With the display
asleep Android gives the app two processors instead of six, so it takes much longer.

Each worker records the pipeline it is making and, while it builds a library, the library as well. If replay is interrupted,
the next run skips those pipelines. Two runs interrupted in the same library exclude all pipelines that use it. A change of
GPU cache key (including a compiler or system update) clears this history before replay.

**On a new install** there is nothing kept, so pipelines are made while visionOS runs, and the app says so
([starting.md](starting.md)). A developer's package can bring a list, `gpu/pipelines/vision.txt`, made with
`scripts/vision-pipelines.sh`. The repository and the releases have none.

**While visionOS runs.** Metal makes a pipeline when it is asked for; ours answers early and compiles in the background. A draw
that waits for an unfinished one holds every later command buffer of the shell: **[M]** the picture stands for up to 16 s and does not
follow the head, although 60 pictures a second still come. So, with `REIMS_VGPU_LATE_PIPELINES=1` (the app sets it):

- A draw for both eyes without shader stores is **left out** until its pipeline is there. It comes again in the next frame.
  An object or a window's content is missing for a moment, and the picture goes on.
- A draw for one view still waits, because it may be drawn only once and kept. A draw whose shaders write memory also waits,
  even for both eyes, because later commands may read those writes. Either waits only for the form it needs.
- Two background threads take missing draws before speculative forms. The queues hold up to 128 and 32 jobs respectively.
  When a queue is full, the next draw needing that pipeline can try again. A queued job releases its claim if dropped and
  skips compilation if the pipeline state has gone away. Many simultaneous compiles slow each other down,
  to 10 to 19 s instead of 0.5.

In the counts of `gpu-host.log`, `rt-draws-left-out` counts skipped draws and `rt-late-pipelines` counts background makes.
`rt-draw-queue-full` counts the skipped draws whose compile request found the draw queue full. It excludes speculative forms.
`--env` and `M2V_TRACE_MAKES=1` name each pipeline that is made.

## Page faults that end nothing

`GPU PAGE FAULT` lines in the kernel's log are common and mostly harmless. Three kinds:

| Address | What is known |
| --- | --- |
| **0**, a read, `UCHE: Unknown` | nearly every start has some, usually one in 370 to 550 of `backboardd`'s pictures, more when a volume and an environment are open at once. **[M]** They come about 4.5 ms after one pass of the shell (448x384, two layers), whether or not our tile function runs. Null descriptors in 19 forms do not cause them. Most are followed by no hang |
| **Far above every mapping** (`0xDA6F…`, `0xE0E1…`) | rare. One came in the millisecond in which a hang began |
| Many at one address after a program closed | no consequence seen |

The kernel prints ten faults in five seconds and counts the rest, so no line at a certain moment proves nothing.

**One hard fault of the driver is avoided:** a pass that only clears a depth, without colour and without a draw, hangs the GPU while
another program uses it. Safari's empty WebGL canvas does that. The clear is made by a command inside the pass
(`DrawlessDepthClear` in `metal2vulkan`'s table of driver bugs). **[M]** 0 faults in 16 passes, 2 in 8 without it.

## Hangs

The GPU can stop while visionOS is used. The last picture stays fixed before the wearer's eyes, and after ten seconds the system
resets the GPU and ends `gpu-host` and PICO's own OpenXR runtime. visionOS has to be started again. The cause is open.

Five hangs are recorded **[M]**. All have the kernel's `Preemption Fault: cur=2, next=0`: the GPU was to change from our work to PICO's
compositor and did not. In three of them the front had changed within the 2.1 s before, as when PICO's menu or an alert comes. Memory
was not short in all of them.

What makes them rarer, and what records them:

- **A hold.** When the session loses the focus, `gpu-host` takes no new work for 450 ms (`VisionHandoff`).
- **A slow pace without the focus**, below.
- **A record.** A command buffer that has not finished after two seconds is named in `gpu-host.log`, with the pass it stands in
  (`m2v-unretired`, on by default through `M2V_WATCH_PASSES=1`; `=0` in `gpu-host.args` turns it off). `m2v-unretired-times` marks
  each part as `done`, `begun` or `waiting`; the one that has begun and not ended is the one. **Share the log of a hang** in an
  issue, and do not start visionOS many times before: the logs of the last five starts are kept.

**One hang with such a record:** visionOS's clock at 90, White Sands with three windows, nothing moving, after some 70 s with the GPU at
its limit.

- **[M]** A compute dispatch of 112 x 2 x 1 groups had begun and never ended. All before it in its command buffer was done, and the draw
  after it waited.
- **[M]** Two page faults, 17.7 and 23.2 ms after the commit, were **writes**, at addresses that are not ours. The other printed
  faults were reads.
- **[I]** The dispatch is probably a part of the shell's blur behind windows.
- **[C]** Reading the function, our translation of it and the order of the work around it shows no fault. The record does not say who
  wrote.

What follows from a record: a compute or tile dispatch, look for a loop that bad data can lift; a draw, look at its
pipeline and buffers; everything done and nothing begun, then it is the driver's change of rings. Smaller command buffers do not
help against one pass that never ends. Ours take 20 ms at most.

### A slow pace without the focus

While PICO's menu, an alert or one of our own pages has the front, visionOS draws less often (`app/xr/jni/xr_slow.h`,
`gpu/host/display_slow.h`):

| When | A picture in |
| --- | --- |
| for 2.5 s after the front changed | 500 ms |
| for 2.5 s after a page of our own opened or closed something | 100 ms |
| otherwise without the focus | 33 ms: 30 a second, every third refresh |
| the session is not shown, and for 5 s after it stopped | 500 ms |

With the focus it is never slowed, and the full pace is back in the frame that hears of it. Only `wakeboardd`'s swap waits; the
head goes on, and nobody in visionOS is told. The word has to be repeated every 250 ms and is forgotten after one second, so an
app that ends cannot leave visionOS slow. The log names each change of the pace with its reason.

### Matching a fault to work

For one short start, put these lines into `files/vision/gpu-host.args` and take them out again: `--env`, `PISION_GPU_TRACE=1`, and
if addresses matter `--env`, `PISION_GPU_VA=1`. Keep logcat (`-b all -v time`) of the same start. Then

```sh
python3 tools/vision_gpu_fault.py gpu-host.log logcat-all.txt --pid PID_OF_GPU_HOST
```

lists the command buffers and pipelines around each fault. That they were there at the same time does not prove which one it was.

## Tests

`scripts/test-gpu.sh` runs programs in the guest on the headset (they use the iOS root). `tests/guest/metal*.m` check addresses,
blends and tiles. The two source trees have their own suites, which run on lavapipe with the validation layers;
[gpu/README.md](../../gpu/README.md) has the commands. lavapipe hides faults that only the Adreno has: empty addresses, exchanged
channels, lazily allocated memory.
