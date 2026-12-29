// SPDX-License-Identifier: GPL-3.0-or-later
//
// Pision's part of main(): the headers that its lines there need (the options of ours and the calls at the
// start), and what is ours of the shared state that main() makes before the first process.
#pragma once

#include "idle_exit.h"
#include "memory_notes.h"
#include "vision_early_swap.h"
#include "vision_head.h"
#include "vision_home.h"
#include "vision_imu.h"
#include "vision_memory.h"
#include "vision_policy.h"
#include "vision_tables.h"
#include "vision_tracking.h"
#include "wait_trace.h"

namespace idroid::vision_main {

// The shared state of ours, made where main() makes iDroid's: after the kernel's own tables and before the
// first process. (Always inline: main() is the same instructions as with these lines in it.)
[[gnu::always_inline]] inline void init() {
  vision_head::init();
  vision_tracking::init();
  vision_imu::init();
  vision::home_init();
  vision::memory_init();
  vision::early_swap_init();
  vision::tables_init();
}

}  // namespace idroid::vision_main
