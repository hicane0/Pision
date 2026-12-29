// SPDX-License-Identifier: GPL-3.0-or-later

// Pision: which of iDroid's ways to need less in the background work for visionOS, too. iDroid made them for a phone
// (0.13.0). For three jobs visionOS has a way of its own, or none, and which is better can only be measured on the
// headset. So both are here, one of them works, and this one switch says which: --idroid-policy pause,idle,swap.
// The default is none of them. docs/vision/memory.md, "iDroid's ways", says what each is for and how to measure it.
//   pause  pid_suspend stops a process's threads. Without it the process runs on, as before.
//   idle   iDroid ends services that have had nothing to do for long (proc::idle_exit_policy), and vision_idle.cpp none.
//   swap   iDroid ends suspended apps and idle services when much is swapped out (proc::swap_pressure_policy), and
//          nobody is told to swap itself out (vision_early_swap.h): that would only bring more ends. It finds
//          suspended apps only together with "pause".
// Other systems always have iDroid's.
#pragma once
#include <cstdint>
#include <cstring>

#include "identity.h"

namespace idroid::vision {

enum Policy : uint32_t { kPolicyPause = 1, kPolicyIdle = 2, kPolicySwap = 4 };
inline uint32_t g_idroid_policy = 0;

inline bool idroids_way(Policy p) { return !identity::vision() || (g_idroid_policy & p); }

// "pause,idle", or "none"; false: a word that is none of them.
inline bool parse_policy(const char* text, uint32_t* out) {
  static constexpr struct {
    const char* name;
    uint32_t bit;
  } kNames[] = {{"none", 0}, {"pause", kPolicyPause}, {"idle", kPolicyIdle}, {"swap", kPolicySwap}};
  uint32_t all = 0;
  for (;;) {
    const size_t n = strcspn(text, ",");
    bool known = false;
    for (const auto& k : kNames)
      if (strlen(k.name) == n && !strncmp(k.name, text, n)) {
        all |= k.bit;
        known = true;
      }
    if (!known) return false;
    if (!text[n]) break;
    text += n + 1;
  }
  *out = all;
  return true;
}

}  // namespace idroid::vision
