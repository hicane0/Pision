<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# Memory

visionOS needs more memory than anything else here. This note says who has it, what Pision does to need less, and what was
tried without use. Numbers are MiB on a PICO Space Pro with visionOS 27.3 (24N311), unless a line says Docker (the same system without
a picture) or that something was only read in code.

## The budget

| | MiB |
| --- | ---: |
| `MemTotal` of the headset | 15400 |
| Available with Pision closed | 7200 to 7800 |
| A start of visionOS takes | 4020 to 4574 |
| of it private memory of about 200 programs | 1684 to 2194 |
| graphics memory | 1284 to 1489 |
| page tables | 630 to 663 |
| DMABUF | 289 to 562 |
| kernel stacks | 57 to 60 |
| Android begins to end programs at | about 2100 (13.6 %) |

Being in front does not protect Pision: Android's low memory killer also ends it with an `oom_score_adj` of 0.
Two things need room that is not ours:

- **PICO's cameras.** While the headset is worn, the system opens two colour cameras for about 1 s every 4 to 33 s and takes up to
  about 809 for that. In `memory.log` this looks like a sudden dip. Look for lines with `RGBCALIBPE` in logcat at the same time before
  looking for a cause in Pision.
- **PICO's own software** can take a few hundred more at some times than at others.

So an experiment that fills memory stops at 2300 available when worn, 3100 when not.

## Reading it

- **`memory.log`** (`files/vision/root/private/var/idroid/`; at 2 MiB it becomes `memory.old.log`): one line every 5 s.
  *Available* is what Android goes by; the rest explains it. Pages that several programs share count in each, so compare the sums
  only with each other. `ENDED` names a program that somebody outside visionOS killed, or that `ikernel` gave up. `STARTED` names
  one that was started five times or more in a minute. For the first 90 s a second line says where the processor time goes. A log
  that simply stops: visionOS ended there.
- **`android-exits.log`** (`files/vision/`): why Android says the app ended (`LOW_MEMORY` and others).
- **`gpu-host.log`** (`files/vision/`): `graphics memory` (all that Vulkan allocated), `graphics balance` (what the kernel driver
  counts against what Vulkan knows), `rt clients` and `rt shapes` (by guest program and by size), `surface RAM`. The detailed
  gauges are on with `IDROID_VULKAN_HIDE_EXTENSIONS=VK_PISION_none` and `REIMS_VGPU_LOG=info,reims_vgpu::rt_gauges=debug`.
  `rt gauges` separates held texture blocks, used Private units and staging.
  `rt transient` splits live from idle lazy images. Live requested bytes can exceed
  backing, and `live_full` counts only backing known to be full. Idle MSAA bytes are part of idle bytes.
- **`dumpsys gpu --gpumem`** counts a shared picture once for every program that has it. `/sys/class/kgsl/kgsl/proc/PID/kernel`
  and `imported_mem` tell them apart.
- A picture's memory shows as `Shmem` and `Unevictable`, a dma-buf's in no process at all, only as `DMABUF` in `/proc/meminfo`.

## Graphics memory

`gpu-host` holds about 1300 to 1700 after a start. What was done, and why each piece is there:

- **The starting logo.** `wakeboardd` shows a picture of 8184 by 8184 at the start: 342 of texture, 108 of images and 255 for the
  upload, just when a start is closest to the limit. Two settings of `wakeboardd`, both needed, keep black instead:
  `hmd.black-frame-allowance.before-first-client-frame` and `hmd.black-frame-allowance.for-protection-transition`, 7200 each
  (`tools/fwprep/vision_wakeboard.go`).
- **Depth has no reader.** `wakeboardd` has six colour and six depth pictures, 161 for each six. Nothing here reads the depth, so
  the host gives equal depth exports one image, and the resolve into it is left out. `fwprep` merges the second set, for protected
  content, with the first.
- **Two heaps nothing is placed in.** `backboardd`'s library CoreRE makes a heap of 257 for a copy that is switched off
  (`CAREEnableSyncManager`), and a first heap of 32 for the render graph before anything asks. A Private heap's memory is taken when it
  is made. The first is now made for a texture of 64 by 64, the second not at all; CoreRE makes heaps by itself when a texture
  finds no room (`tools/fwprep/vision.go`). With the setting on, the first heap needs its size again.
- **The Shared pool** keeps 64 MiB ready. A piece larger than that can serve another large upload during its five-second
  grace period. Small requests prefer ordinary pieces so they do not keep a large upload mapped. The pool returns an empty
  oversized piece once the delay and its outstanding uses have ended.
- **Private memory** uses 16 MiB units and one free reserve unit with the app's tight budget (`M2V_IDLE_LONG_MIB=64`).
  Large textures already have blocks of their own on this setting. The standard 64 MiB unit packs several large render
  targets together on hosts with a larger budget.
- **Idle command pools** can keep the driver's backing for secondary command buffers even after their handles
  are freed. The device normally trims this storage when quiet. On the app's tight budget the same count also
  limits idle pools to 256 spare buffers between frames. The reaper destroys surplus pools, starting with the
  least likely to be reused. The limit leaves room for a burst of more than 200 passes.
- **The staging buffer** for uploads comes in up to four pieces of 16, because a single one keeps two buffers of 26 that are empty
  most of the time. An idle piece of 64 or more is given back after one second (`M2V_IDLE_LONG_MIB`).
- **The app draws its copy of a picture.** `vkCmdCopyImage` from a UNORM to an sRGB image costs 105 for each command buffer in PICO's
  driver. `app/xr/jni/xr_draw.h` draws it instead: the same bytes, 1.2 ms instead of 2.5 ms. The host checks itself at 288 points.
- **Three window pictures instead of five** (`--window-images`). In full VR only about 0.45 % of pictures go through the window,
  which stays as the way back.
- **Pipeline data in files.** The driver keeps each pipeline's data whole in memory. A patch lets it read them from small files when a
  pipeline is made (`.cache/reims-vgpu-rt/driver-pipelines`; off with `M2V_PIPELINE_FILES=0`). `gpu-host` has 324 to 329 of private
  memory at rest with it, 467 without.
- **Memoryless multisampled targets** are counted whole by Vulkan although the driver backs only a part, 107 to 211. Frames in
  flight can share a large colour image even before submission. The first surviving user moves it to its home layout.
  Attachments in the same pass stay separate. The bundle reuses combined memoryless depth and stencil scratch within
  a command buffer. At completion the host alone caches its backing. On a tight budget the host releases an isolated
  multisample depth allocation above the idle limit. A second such return within 250 ms goes into the usual cache,
  so sustained use can reuse the same backing.
  The driver allocates such an image once *per thread* that uses it first at the same moment, and loses the extra
  copies. A patch in `gpu/patches/` lets one thread do it. `graphics balance` shows such copies as the difference between the kernel's
  count and Vulkan's.

An environment keeps about 730 after it was switched off. That is visionOS's own design.

## Programs

visionOS would run about 290 processes here; after the steps below about 200 are left. Each costs private memory, about 2.6 of
page tables, and its threads' stacks.

**Jobs that do not run.** `tools/fwprep/vision_services.go` takes jobs out of launchd's job cache. `visionDisabledLabels` cannot
work here at all. `visionSparedLabels` would work, but for nothing a wearer of this headset uses: system updates, NFC and ultra
wideband, Xcode over the network, statistics, things for several devices or persons, the newer Siri's requests. The reason stands
next to each entry. To put one back, delete its line; the next start makes the cache again. Together they save about 375. One activity of
a job that stays is out as well: `com.apple.remotemanagement.on-reboot`, which starts about 20 programs for managed devices two minutes
after each start.

**Services that have nothing to do end** (`kernel/vision_idle.cpp`). launchd starts them again when somebody asks, as on Apple's
devices, where the kernel ends idle programs too. Whether one has something to do is iDroid's to keep (`DirtyState` and `MemoryStatus` in
`kernel/proc.h`): what libxpc tells the kernel, the band of its priority, and the assertions held for it.

| When | What ends |
| --- | --- |
| Available below 25 % | 2 a second, after 30 s without work |
| The first 90 s of a start (`--idle-early`) | 4 a second after 10 s, without a list of 57 programs a start needs |
| Critical for 3 s | 8 a second after 10 s |

A service that came back, or that used more than 1 s of processor time, must rest 300 s, and is swapped out instead. One that
comes back within two minutes is left alone for ten. Programs in a list, and those another program waits for (`task_awaited`), are
never ended. Apps' own processes are no part of this. Switches: `--idle-exit`, `--idle-early`, `--services-log`. On the headset
120 to 420 more is available at rest and 303 to 562 more in use. The rules for services that return halve the returns and cost about 100
of that (from the replay of a log).

**Idle services swap themselves out** (`kernel/vision_early_swap.*`, `--early-swap PCT[,SECONDS]`, default `50,3`, `0` is off).
Android swaps out what nobody uses, but in some starts too late. A process may ask Linux to put out its own pages
(`MADV_PAGEOUT`), not those of others, so:

- The first process looks at all others once a second for a minute, then every 5 s, while less than 50 % is available and a tenth
  of the swap is free.
- In the first minute a process that has not run for 3 s is told, at most three times. Later it needs 30 s of rest and 2 MiB
  more than what stayed after its last turn, at most 8 processes every 5 s, with a pause that doubles from 60 s to 10 minutes.
- The process's watcher thread puts out private pages that are not code, the guest's and `ikernel`'s own.
- Apps, the shell, everything that makes picture, sound or input, `arkitd` and `launchd` are never told (`early_swap_spares`).

On the headset the lowest moment of a start has about 270 more, and 16 s after the start about 500 (medians of three starts; the ranges
overlap). One second instead of three is not better. In Docker the later sweep leaves the resting services with 144 instead of 460 of
private memory. `PAGEMAP_SCAN` would be faster, but Android refuses it to apps.

## Warnings and limits

**Pressure** (`kernel/memory_notes.*`). Programs ask through `EVFILT_MEMORYSTATUS`, as on XNU. *Warning* begins below 20 % for 2 s and ends
above 22 % for 5 s; *critical* begins below 15 % and ends above 17 %. Both start before Android acts. 4 programs a second are told at
warning, 16 at critical, each at most every 25 s, and only those with at least 6. The gain on the headset is too small to measure; it is
done because XNU does it. `--no-memory-notes` turns it off. `kern.memorypressure_manual_trigger` works as Apple's.

**Purgeable surfaces.** An `IOSurface` can be marked volatile or empty, with the states macOS has (`tests/abi/iosurfacepurge.c`
was compared with a Mac). Volatile ones are emptied at warning and critical, the oldest first; `gpu-host` gives up its copy in the
same step. Purgeable VM regions and Metal objects are answered but not emptied. With three Safari windows opening this gives only
26.

**Limits and footprint.** Limits and priorities that programs set with `memorystatus_control` are kept and answered, but nobody is ended for
passing one: `ikernel`'s own memory is part of each process and Apple's limits do not know it. The footprint is `Pss_Anon` plus `SwapPss`
from `smaps_rollup`, read at most once a second, because one reading takes up to 24 ms on the headset. With the resident size instead, which
counts the shared cache, 153 of 166 programs would see no room left below their limit. WebKit reads this number to decide when to drop its
caches. `hw.memsize_physical` is not answered.

**Suspended apps** run on: `pid_suspend` is answered, but their threads are not frozen, and no app is ended for being suspended when
memory is short ("iDroid's ways", below).

**Old pages of surfaces are not given back.** Once the GPU draws into a surface, the pages that the programs share keep the older
picture, 178 with three windows opening. Giving them back is not safe, as `ikernel` cannot tell whether a program reads a surface without a
lock, and such a program would see zeros. What is given back is what a program says the system may take.

## iDroid's ways

iDroid 0.13.0 has three mechanisms of its own for this, made for a phone. For each job only one works, and `--idroid-policy` chooses which
(`kernel/vision_policy.h`). Without the option it is ours, or none. This holds until they are measured on the headset; the loser is deleted
then. None of what follows is measured on visionOS, it is read in the code.

| Word | iDroid's | Here without it | Why it is off |
| --- | --- | --- | --- |
| `pause` | `pid_suspend` stops all threads of a process until `pid_resume` | The app runs on | It saves processor time and heat, no memory. Whether visionOS holds a program somebody still waits for, or one whose window is in view, is not known |
| `idle` | From 90 s on, 2 services a second end that were idle for 120 s (3 after 30 s while Pision is out of sight), while more than 80 programs run (65) | The table above | It goes by the number of programs, and visionOS always has about 200, so it would not stop when enough memory is there. It does nothing in the first 90 s, when the least is available |
| `swap` | When much is swapped out, suspended apps end but for the last few used, and idle services, 4 a second | No app ends; idle services swap themselves out | It ends programs because the swap is in use, and putting them there is what ours does. It finds suspended apps only with `pause` |

With `idle`, `vision_idle.cpp` ends nothing, and with `swap` nobody is told to swap itself out. Whatever is chosen:

- These never end: `backboardd`, `wakeboardd`, `arkitd`, `polarisd`, `userexperiencemanagerd` and iDroid's list of core services
  (`is_protected_daemon`); of the apps `SurfBoard` and all `Reality*` (`classify_sheddable_suspended_app`).
- iDroid's last resort works in both: below 12 % available app extensions end, below 6 % also services that are not in that list.

To measure one: the same session twice, with and without the word; compare *available* in `memory.log`, the lines `jetsam` and `idle-exit`
in `ikernel`'s log, `STARTED` in `memory.log` for programs that come back again and again, and for `pause` the temperature and how long an app
takes that is opened again.

## Page tables

Linux maps 4 KiB pages here, so a process needs one table of 4 KiB for every 2 MiB it touches, and the shared cache is large: 544
for 213 processes. They cannot be swapped. A process that was idle for a minute maps the untouched read-only pieces of the shared
cache anew, which drops their tables (`remap_ro_cache` in `kernel/vision_tables.cpp`; at most three processes every 5 s). That
gives 215 to 243 back in Docker and takes about 20 ms a process on the headset. Larger pages would save more: `MADV_COLLAPSE` works
for an app on this headset (`spikes/memprobe`, section `thp`), and Pision does not use it.

`ikernel` itself has about 1.7 of private memory in each process. `map_filled` avoids 0.12 of it by not touching pages that stay
as the file has them.

## Safari's windows

Three Safari windows with heavy pages that open at once take about 2000 within ten seconds, 970 of it graphics. visionOS brings
back every window that was open when it ended, so a crash could make the next start impossible. `VisionRestore.java` therefore
removes SurfBoard's list of windows before each start; what an app remembers itself stays. With an empty file
`files/vision/vision-keep-apps` the apps come back after an orderly end.

## One memory for a surface: tried, not used

A surface the GPU works on is in memory twice, in pages the programs map and in the GPU's copy. A probe (`spikes/memprobe`) asked the
headset whether one memory would do:

| | Driver says | It did |
| --- | --- | --- |
| Vulkan buffer over a dma-buf | offered | works |
| Linear image over a dma-buf | not offered (`VK_ERROR_FORMAT_NOT_SUPPORTED`) | works, without a wrong line in the test |
| Image of an `AHardwareBuffer` | offered, with rows the allocator chooses | works |
| Rows of a linear image | not the program's to choose | width rounded up to 64 bytes |
| Processor and GPU without a cache flush | no promise | no stale line; `DMA_BUF_IOCTL_SYNC` costs 1 to 13 µs |

- Sharing buffers alone would save up to 134, images too up to about 210.
- Sampling a linear image one to one costs 1.9 times an ordinary one; drawing into it costs 0.1 ms a pass.
- A dma-buf's pages are never swapped, cannot be given back in part, and system calls such as `process_vm_readv` fail on them. At
  rest that may cost more than it saves.

The other way, to take the pages away while the GPU's copy holds the picture and bring them back on a fault, gives at most 51 at the lowest
point, needs a watcher in every process, and can end `backboardd`: `ikernel`'s own threads read pixels without a lock and cannot take such
a fault.
