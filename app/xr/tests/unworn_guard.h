// SPDX-License-Identifier: GPL-3.0-or-later

// The rule by which a package for tests nobody wears ends itself (unworn_guard.c): the headset lies still, and
// whoever picks it up or puts it on moves it. A cloth over PICO's two sensors makes both say "worn", so neither tells.
//
// It takes the head's direction from the runtime with every XR frame, whatever visionOS does. Only how fast it turns
// and how far it is tilted: a headset that lies in the dark has no place, and the place the runtime then guesses drifts.
// No line of the log tells a value.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "../jni/xr_ray.h"

enum { kXguardNothing, kXguardStill, kXguardMoved, kXguardBlind };

// Lying still the headset stayed below 10 degrees a second in every frame counted (docs/vision/full-vr.md, "The boundary").
#define XGUARD_SPEED 0.1745329f     // radians a second
#define XGUARD_TILT 0.0523599f      // radians (3 degrees), against where it lay in the last half minute
#define XGUARD_REST_NS 30e9f        // how slowly "where it lay" follows
#define XGUARD_BLIND_NS 5000000000  // so long without a direction, and nothing guards any more
enum { kXguardOf = 9, kXguardFrames = 5 };  // of the last 9 frames 5: 0.1 s at 90 a second. A jump of the tracking is one

struct Xguard {
  int64_t known_ns, said_ns, last_ns;  // the last frame with a direction, the last line, the last frame
  XrayV3 rest;                         // up, as the headset saw it while it lay
  XrayQuat last;
  bool begun;
  uint32_t fast, tilted;  // a bit for each of the last frames
};

static inline bool xguard_most(uint32_t bits) { return __builtin_popcount(bits & ((1u << kXguardOf) - 1)) >= kXguardFrames; }

// One XR frame: the head's direction, and how fast it turns where the runtime says that (else below 0).
static inline int xguard_step(struct Xguard* x, int64_t now, bool known, XrayQuat turn, float speed) {
  if (!x->known_ns) x->known_ns = x->said_ns = now;
  if (!known) return now - x->known_ns >= XGUARD_BLIND_NS ? kXguardBlind : kXguardNothing;
  const XrayV3 up = xray_rotate(xray_conj(turn), xray_v3(0, 1, 0));
  if (!x->begun) {
    x->rest = up, x->begun = true;
  } else {
    const float dt = (float)(now - x->last_ns);
    if (dt > 0) {
      // From one frame to the next: what the runtime does not say, or says too low.
      const XrayQuat l = x->last;
      const float sign = l.x * turn.x + l.y * turn.y + l.z * turn.z + l.w * turn.w < 0 ? -1 : 1;
      const float dx = turn.x - sign * l.x, dy = turn.y - sign * l.y, dz = turn.z - sign * l.z, dw = turn.w - sign * l.w;
      const float turned = 4 * asinf(fminf(sqrtf(dx * dx + dy * dy + dz * dz + dw * dw) / 2, 1)) / (dt * 1e-9f);
      if (!(speed >= turned)) speed = turned;
      const float part = fminf(dt / XGUARD_REST_NS, 1);
      x->rest = xray_normalize(xray_add(x->rest, xray_scale(xray_sub(up, x->rest), part)));
    }
  }
  const float tilt = xray_length(xray_sub(up, x->rest));  // for a small angle its radians
  x->fast = x->fast << 1 | !(speed < XGUARD_SPEED);       // no number is not "still"
  x->tilted = x->tilted << 1 | !(tilt < XGUARD_TILT);
  x->last = turn;
  x->known_ns = x->last_ns = now;
  if (xguard_most(x->fast) || xguard_most(x->tilted)) return kXguardMoved;
  if (now - x->said_ns < 1000000000) return kXguardNothing;
  x->said_ns = now;
  return kXguardStill;
}
