// SPDX-License-Identifier: GPL-3.0-or-later
//
// The headers that Pision's parts of proc.cpp need: its hooks there, vision_proc_memory.inc and
// vision_proc.inc. One line in iDroid's list of includes instead of ten between its own.
#pragma once

#include "event_watch.h"
#include "host_stdio.h"
#include "idle_exit.h"
#include "memory_notes.h"
#include "vision_idle.h"
#include "vision_imu.h"
#include "vision_memory.h"
#include "vision_policy.h"
#include "vision_starts.h"
#include "vision_tracking.h"
#include "wait_trace.h"
