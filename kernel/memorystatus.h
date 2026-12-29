// SPDX-License-Identifier: GPL-3.0-or-later

// Pision: a process's memory limits, beside iDroid's MemoryStatus (proc.h), which keeps them with the priorities.
//
// Interface numbers and layouts follow XNU's bsd/sys/kern_memorystatus.h (checked against visionOS 27.3's
// libsystem_kernel and RunningBoard). Whoever asks for a limit gets it (RunningBoard, WebKit, task_info,
// os_proc_available_memory), but nobody is ended for passing it: ikernel's own mappings and page tables are part of
// every process, and Apple's limits do not know them.
#pragma once
#include <cstdint>

namespace idroid::memorystatus {

// memorystatus_control(2)'s commands about limits that iDroid does not have.
enum : uint32_t {
  kCmdSetHighWaterMark = 6,
  kCmdGetMemlimitProperties = 8,
  kCmdGetMemlimitExcess = 13,
  kCmdConvertMemlimitMb = 28,
};

// memorystatus_memlimit_properties2_t. Without the last two it is memorystatus_memlimit_properties_t.
struct MemlimitProperties2 {
  int32_t active_mb;
  uint32_t active_attr;
  int32_t inactive_mb;
  uint32_t inactive_attr;
  uint32_t increase_mb, increase_bytes;
};
static_assert(sizeof(MemlimitProperties2) == 24);

// A limit as XNU writes it (-1: the system's own, 0: none, else MiB) in MiB.
inline int32_t resolve_mb(int32_t mb, int32_t default_mb, int32_t memsize_mb) {
  return mb < 0 ? default_mb : mb == 0 ? memsize_mb : mb;
}

// Minimum interval between self /proc/self/smaps_rollup walks. Between walks, footprint tracks
// the delta of RssAnon + VmSwap from /proc/self/status, clamped at 0.
inline constexpr uint64_t kSelfRollupIntervalMs = 1000;

inline uint64_t footprint_with_delta(uint64_t base_fp, uint64_t base_anon_swap, uint64_t cur_anon_swap) {
  if (cur_anon_swap >= base_anon_swap) return base_fp + (cur_anon_swap - base_anon_swap);
  const uint64_t drop = base_anon_swap - cur_anon_swap;
  return base_fp > drop ? base_fp - drop : 0;
}

}  // namespace idroid::memorystatus
