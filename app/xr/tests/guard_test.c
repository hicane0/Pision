// SPDX-License-Identifier: GPL-3.0-or-later

// The guard of a test nobody wears (app/xr/tests/unworn_guard.h), on a computer:
//   cc -O1 -Wall -o /tmp/guard_test app/xr/tests/guard_test.c -lm && /tmp/guard_test
#include <stdio.h>
#include <stdlib.h>

#include "unworn_guard.h"

static int failures;
#define CHECK(x) ((x) ? (void)0 : (void)(++failures, printf("%s:%d: %s\n", __FILE__, __LINE__, #x)))

static const float kDegree = 0.01745329f;
static const int64_t kFrame = 11111111;
static struct Xguard x;
static int64_t now;
static int still;
static float trembles;  // degrees

static XrayQuat about(float ax, float ay, float az, float degrees) {
  const float half = degrees * kDegree / 2;
  return (XrayQuat){ax * sinf(half), ay * sinf(half), az * sinf(half), cosf(half)};
}

// `frames` of the display; where the head is comes from `at`. Answers what ended it, and after how many ms.
static int run(int frames, XrayQuat (*at)(double s), bool runtime_says, double* ms) {
  still = 0;
  for (int i = 0; i < frames; ++i) {
    now += kFrame;
    const double s = i * (kFrame * 1e-9);
    trembles = 0;
    const XrayQuat a = at(s - 0.01), b = at(s);
    const float dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z, dw = b.w - a.w;
    const float speed = runtime_says ? 2 * sqrtf(dx * dx + dy * dy + dz * dz + dw * dw) / 0.01f : -1;
    trembles = 0.02f;
    const XrayQuat q = at(s);
    const int r = xguard_step(&x, now, true, q, speed);
    still += r == kXguardStill;
    if (r != kXguardMoved && r != kXguardBlind) continue;
    if (ms) *ms = s * 1e3;
    return r;
  }
  return kXguardNothing;
}
static void anew(void) { x = (struct Xguard){0}, now += 1000000000; }

static float noise(void) { return trembles * (float)(rand() % 2001 - 1000) / 1000; }
// On its back on a table: the direction trembles by 0.02 degrees, and creeps by one in ten minutes.
static XrayQuat lies(double s) { return about(1, 0, 0, 85 + noise() + (float)(s / 600)); }
static XrayQuat jumps(double s) { return s < 5 ? lies(s) : about(0, 1, 0, 40); }
static XrayQuat lifted(double s) { return s < 5 ? lies(s) : about(1, 0, 0, 85 - 30 * (float)(s - 5)); }
static XrayQuat turned(double s) { return s < 5 ? about(0, 1, 0, 0) : about(0, 1, 0, 15 * (float)(s - 5)); }
static XrayQuat slowly(double s) { return s < 5 ? lies(s) : about(1, 0, 0, 85 - 2 * (float)(s - 5)); }
// A person who holds still from the first frame: seldom slower than this.
static XrayQuat worn(double s) { return about(0, 1, 0, 6 * sinf((float)(s * 3))); }

int main(void) {
  double ms = 0;
  for (int says = 0; says < 2; ++says) {
    anew();
    CHECK(run(90 * 600, lies, says, NULL) == kXguardNothing && still >= 590);
    anew();
    CHECK(run(90 * 10, lifted, says, &ms) == kXguardMoved && ms > 5000 && ms < 5150);
    anew();
    CHECK(run(90 * 10, turned, says, &ms) == kXguardMoved && ms > 5000 && ms < 5150);
    anew();
    CHECK(run(90 * 10, slowly, says, &ms) == kXguardMoved && ms > 6000 && ms < 7000);
    anew();
    CHECK(run(90 * 10, worn, says, &ms) == kXguardMoved && ms < 1000);
  }
  // The tracking finds its place again: a jump, once. Turned about up it goes on; tilted, it cannot be told from a hand.
  anew();
  CHECK(run(90 * 10, jumps, false, NULL) == kXguardMoved);
  x = (struct Xguard){0};
  int r = kXguardNothing;
  for (int i = 0; i < 900 && r != kXguardMoved; ++i)
    r = xguard_step(&x, now += kFrame, true, about(0, 1, 0, i < 450 ? 0 : 40), 0);
  CHECK(r != kXguardMoved);
  // Half a second in which visionOS or the GPU held the frames up is no movement.
  now += 500000000;
  CHECK(xguard_step(&x, now, true, about(0, 1, 0, 40), 0) != kXguardMoved);
  // No direction: for a moment, and for good.
  for (int i = 0; i < 180; ++i) CHECK(xguard_step(&x, now += kFrame, false, (XrayQuat){NAN, NAN, NAN, NAN}, -1) == kXguardNothing);
  CHECK(run(200, lies, false, NULL) == kXguardMoved);  // and it lies otherwise than before
  anew();
  int64_t from = now + kFrame;
  do r = xguard_step(&x, now += kFrame, false, (XrayQuat){0}, -1);
  while (r == kXguardNothing);
  CHECK(r == kXguardBlind && now - from >= 5000000000 && now - from < 5100000000);
  // What is no number is not "still".
  anew();
  for (int i = 0; i < 5; ++i) r = xguard_step(&x, now += kFrame, true, (XrayQuat){NAN, NAN, NAN, NAN}, NAN);
  CHECK(r == kXguardMoved);
  printf("guard_test: %s\n", failures ? "FAILED" : "all ok");
  return failures != 0;
}
