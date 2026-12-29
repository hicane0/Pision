// SPDX-License-Identifier: GPL-3.0-or-later

// The host of a package for tests nobody wears: the one of app/xr/jni, and the rule of unworn_guard.h beside it.
// scripts/build-xr.sh builds it into build/xr/unworn with -Wl,--wrap=xrWaitFrame, and scripts/build-apk.sh packs it
// with PISION_UNWORN_TEST=1. See docs/vision/full-vr.md.
#include "../jni/xr_host.c"

#include <signal.h>

#include "unworn_guard.h"

#ifndef GUARD_LOCATE
#define GUARD_LOCATE xrLocateSpace  // unworn_turn.c has a head that turns by itself, and this wants the real one
#endif

static struct Xguard guard_;

// visionOS, gpu-host and this app at once: everything of the package's own user, and nothing else can be reached.
static void guard_ends(const char* why) {
  LOGW("guard: %s: the test ends", why);
  kill(-1, SIGKILL);
  _exit(1);
}

XrResult __real_xrWaitFrame(XrSession session, const XrFrameWaitInfo* info, XrFrameState* state);

// The first thing of every frame, before anything of visionOS's or of the GPU's can hold it up.
XrResult __wrap_xrWaitFrame(XrSession session, const XrFrameWaitInfo* info, XrFrameState* state) {
  const XrResult result = __real_xrWaitFrame(session, info, state);
  if (XR_FAILED(result)) return result;
  XrSpaceVelocity v = {XR_TYPE_SPACE_VELOCITY};
  XrSpaceLocation loc = {XR_TYPE_SPACE_LOCATION, &v};
  const bool known = XR_SUCCEEDED(GUARD_LOCATE(g.view, g.local, state->predictedDisplayTime, &loc)) &&
                     (loc.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT);
  const XrVector3f w = v.angularVelocity;
  const float speed = v.velocityFlags & XR_SPACE_VELOCITY_ANGULAR_VALID_BIT ? xray_length(xray_v3(w.x, w.y, w.z)) : -1;
  const XrQuaternionf q = loc.pose.orientation;
  switch (xguard_step(&guard_, mono_ns(), known, (XrayQuat){q.x, q.y, q.z, q.w}, speed)) {
    case kXguardStill: LOGI("guard: it lies still"); break;
    case kXguardMoved: guard_ends("moved"); break;
    case kXguardBlind: guard_ends("the runtime tells no direction"); break;
    default: break;
  }
  return result;
}
