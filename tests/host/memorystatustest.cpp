// SPDX-License-Identifier: GPL-3.0-or-later

// Host test of per-process memory limits (kernel/memorystatus.h).
//   scripts/test-host.sh
#include "../../kernel/memorystatus.h"

#include <cstdio>

namespace {

using namespace idroid::memorystatus;

int failures;

void check(bool ok, const char* what) {
  printf("%s %s\n", ok ? "ok" : "FAIL", what);
  if (!ok) ++failures;
}

}  // namespace

int main() {
  {
    check(resolve_mb(-1, 7700, 15400) == 7700, "-1 is max_task_pmem");
    check(resolve_mb(0, 7700, 15400) == 15400, "0 is the physical memory");
    check(resolve_mb(300, 7700, 15400) == 300, "a limit is itself");

    // Footprint status-delta interpolation between 1 s smaps_rollup walks (never below 0).
    check(footprint_with_delta(4ull << 20, 20ull << 20, 20ull << 20) == (4ull << 20),
          "zero status delta preserves rollup footprint");
    check(footprint_with_delta(4ull << 20, 20ull << 20, 32ull << 20) == (16ull << 20),
          "positive status delta adds to rollup footprint");
    check(footprint_with_delta(16ull << 20, 32ull << 20, 20ull << 20) == (4ull << 20),
          "negative status delta subtracts from rollup footprint");
    check(footprint_with_delta(4ull << 20, 20ull << 20, 10ull << 20) == 0,
          "negative status delta larger than base clamps to 0");
  }

  printf(failures ? "%d FAILED\n" : "done\n", failures);
  return failures != 0;
}
