// SPDX-License-Identifier: GPL-3.0-or-later

// Test binary only. Never wear a headset running this build. See docs/vision/full-vr.md.
// Use one path for the display time, tracking records and the predictor's independent 200 Hz samples.
// A separate panel sender would interleave two heads, with a jump between them.
#include <openxr/openxr.h>

XrResult __real_xrLocateSpace(XrSpace space, XrSpace base, XrTime time, XrSpaceLocation* location);
#define GUARD_LOCATE __real_xrLocateSpace
#include "unworn_guard.c"

XrResult __wrap_xrLocateSpace(XrSpace space, XrSpace base, XrTime time, XrSpaceLocation* location) {
  XrResult result = __real_xrLocateSpace(space, base, time, location);
  if (XR_FAILED(result) || space != g.view || base != g.local || !located(location)) return result;
  // Four seconds at rest and four turns out and back, continuous at the joins.
  const double t = (time % 20000000000LL) * 1e-9;
  const double phase = fmax(t - 4, 0) * (M_PI / 2);
  const float yaw = (float)(0.2 * (1 - cos(phase)));
  const float speed = (float)(0.2 * (M_PI / 2) * sin(phase));
  location->pose = (XrPosef){{0, sinf(yaw / 2), 0, cosf(yaw / 2)}, {0, 0, 0}};
  XrSpaceVelocity* v = location->next;
  if (v && v->type == XR_TYPE_SPACE_VELOCITY) {
    v->velocityFlags = XR_SPACE_VELOCITY_LINEAR_VALID_BIT | XR_SPACE_VELOCITY_ANGULAR_VALID_BIT;
    v->linearVelocity = (XrVector3f){0};
    v->angularVelocity = (XrVector3f){0, speed, 0};
  }
  return result;
}
