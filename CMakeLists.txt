# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.22)
project(idroid LANGUAGES CXX ASM)

# Android arm64 only: configure with the NDK toolchain (scripts/build.sh).
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_compile_options(-Wall -Wextra -Wno-unused-parameter -fno-exceptions -fno-rtti
                    -fno-stack-protector -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0)

# Guest callbacks execute host text with the guest's TLS and reserved x18.
# Atomic operations must not call host runtime dispatch helpers either.
set_source_files_properties(kernel/avc.cpp PROPERTIES COMPILE_OPTIONS "-ffixed-x18;-mno-outline-atomics")

add_executable(ikernel
  kernel/main.cpp
  kernel/avc.cpp
  kernel/log.cpp
  kernel/darwin.cpp
  kernel/diskimage.cpp
  kernel/cred.cpp
  kernel/vm.cpp
  kernel/loader.cpp
  kernel/pacga.cpp
  kernel/commpage.cpp
  kernel/counter.cpp
  kernel/path.cpp
  kernel/device_id.cpp
  kernel/rlimit.cpp
  kernel/identity.cpp
  kernel/signals.cpp
  kernel/isa_compat.cpp
  kernel/entry.S
  kernel/trap.cpp
  kernel/bsd.cpp
  kernel/bsd_aio.cpp
  kernel/bsd_lock.cpp
  kernel/bsd_fd.cpp
  kernel/bsd_sysctl.cpp
  kernel/bsd_proc.cpp
  kernel/bsd_fs.cpp
  kernel/sysv_sem.cpp
  kernel/sysv_shm.cpp
  kernel/bsd_net.cpp
  kernel/bsd_if.cpp
  kernel/bsd_misc.cpp
  kernel/event_watch.cpp
  kernel/fileport.cpp
  kernel/fsevents.cpp
  kernel/codesign.cpp
  kernel/mach.cpp
  kernel/mig.cpp
  kernel/ipc.cpp
  kernel/kcdata.cpp
  kernel/iosurface.cpp
  kernel/vision_input.cpp
  kernel/vision_pose.cpp
  kernel/vision_claims.cpp
  kernel/vision_eyes.cpp
  kernel/vision_head.cpp
  kernel/scaler.cpp
  kernel/gpu.cpp
  kernel/shm.cpp
  kernel/sandbox.cpp
  kernel/sem.cpp
  kernel/proc.cpp
  kernel/memobj.cpp
  kernel/iokit.cpp
  kernel/vision_home.cpp
  kernel/vision_early_swap.cpp
  kernel/vision_tables.cpp
  kernel/vision_idle.cpp
  kernel/vision_memory.cpp
  kernel/vision_picture.cpp
  kernel/vision_services.cpp
  kernel/vision_services_asker.cpp
  kernel/wait_trace.cpp
  kernel/vision_tracking.cpp
  kernel/vision_imu.cpp
  kernel/battery.cpp
  kernel/cellular.cpp
  kernel/bluetooth.cpp
  kernel/bluetooth_audio.cpp
  kernel/sensors.cpp
  kernel/torch.cpp
  kernel/wifi.cpp
  kernel/host_stdio.cpp
  kernel/hostlink.cpp
  kernel/threads.cpp
  kernel/kevent.cpp
)
target_include_directories(ikernel PRIVATE kernel)
# host_stdio.h: every fopen, bionic's own included, keeps clear of a guest fork.
target_link_options(ikernel PRIVATE -static -Wl,--wrap=fopen)
