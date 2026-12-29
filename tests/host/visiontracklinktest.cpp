// SPDX-License-Identifier: GPL-3.0-or-later

// Pision: the headset's tracking over the panel link (kernel/hostlink.h, 'IXTW', 'IXTR' and 'IXHN'): a client is told
// what is wanted once it said that it can send it, and each change; one that never said so hears nothing.
//   scripts/test-host.sh
#include <arpa/inet.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../../kernel/battery.h"
#include "../../kernel/hostlink.h"
#include "../../kernel/shm.h"
#include "../../kernel/torch.h"
#include "../../kernel/vision_tracking_record.h"
#include "../../kernel/wifi.h"

namespace idroid {
namespace identity { bool mac() { return false; } }
namespace proc {
void set_panel_visible(bool) {}
void notify_panel_resume(pid_t) {}
}  // namespace proc
uint32_t g_log_mask = 0;
void logf(const char*, ...) {}
[[noreturn]] void fatal(const char* what, ...) {
  puts(what);
  abort();
}
int create_host_thread(pthread_t* t, const pthread_attr_t* attr, void* (*fn)(void*), void* arg) {
  return pthread_create(t, attr, fn, arg);
}
}  // namespace idroid

using namespace idroid;
using hostlink::Input;

static int failures = 0;
#define CHECK(what, ...)                             \
  do {                                               \
    if (!(__VA_ARGS__)) {                            \
      printf("FAIL %s (line %d)\n", what, __LINE__); \
      ++failures;                                    \
    }                                                \
  } while (0)

constexpr uint32_t kWant = 0x57545849;
static std::atomic<int> g_nows, g_records, g_poses, g_asked, g_ended;
static std::atomic<uint32_t> g_kinds, g_number;

static void sink(const Input& in) {
  if (in.kind == Input::kTracking) {
    vision_tracking::Record r;
    memcpy(&r, in.record, sizeof r);
    if (vision_tracking::acceptable(r) && r.hands[1].joints[25].flags == r.number) g_number = r.number, ++g_records;
  } else if (in.kind == Input::kTrackingAsked) {
    g_kinds = in.a;
    ++g_asked;
  } else if (in.kind == Input::kHeadNow) {
    if (in.a == 0x3f && in.b == 5 && in.time_ns == 77 && in.motion[0] == 1 && in.motion[12] == 13) ++g_nows;
  } else if (in.kind == Input::kHeadPose) {
    ++g_poses;
  } else if (in.kind == Input::kDisconnected) {
    ++g_ended;
  }
}

static int join(int port) {
  sockaddr_in to{};
  to.sin_family = AF_INET;
  to.sin_port = htons(static_cast<uint16_t>(port));
  to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  for (int i = 0; i < 200; ++i) {
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (!connect(fd, reinterpret_cast<sockaddr*>(&to), sizeof to)) return fd;
    close(fd);
    usleep(10000);
  }
  return -1;
}
// The next 'IXTW' (its kinds), or -1 if there is none in the time.
static int want(int fd, int ms) {
  pollfd p{fd, POLLIN, 0};
  uint32_t h[4];
  while (poll(&p, 1, ms) == 1) {
    if (recv(fd, h, sizeof h, MSG_WAITALL) != sizeof h) return -1;
    if (h[0] == kWant) return h[2] == vision_tracking::kVersion ? static_cast<int>(h[1]) : -2;
  }
  return -1;
}
static bool becomes(std::atomic<int>& n, int value) {
  for (int i = 0; i < 1000 && n < value; ++i) usleep(1000);
  return n == value;
}

int main() {
  shm::init();
  hostlink::init();
  hostlink::g_port = 20000 + getpid() % 20000;
  hostlink::set_input_sink(sink);
  hostlink::start();
  const int host = join(hostlink::g_port), other = join(hostlink::g_port);
  CHECK("two clients", host >= 0 && other >= 0);
  const uint32_t says[5] = {kWant, 1}, old[5] = {kWant, 7};
  CHECK("say", send(host, says, sizeof says, 0) == sizeof says && send(other, old, sizeof old, 0) == sizeof old);
  CHECK("nothing is wanted at the start", want(host, 100) == -1);
  // The change comes from another process, as arkitd's does.
  if (!fork()) {
    hostlink::tracking(3);
    _exit(0);
  }
  wait(nullptr);
  CHECK("hands on", want(host, 2000) == 3);
  CHECK("the sink hears it", becomes(g_asked, 1) && g_kinds == 3);
  hostlink::tracking(7);
  CHECK("gaze on", want(host, 2000) == 7);
  hostlink::tracking(7);
  CHECK("told once", want(host, 100) == -1);
  CHECK("a client of another version is not asked", want(other, 100) == -1);

  // Records between the others, in one write and in pieces.
  vision_tracking::Record r{};
  r.magic = kIdtrMagic;
  r.version = vision_tracking::kVersion;
  r.size = sizeof r;
  uint8_t pose[68] = {'I', 'X', 'H', 'P'}, both[sizeof pose + sizeof r];
  for (uint32_t i = 1; i <= 200; ++i) {
    r.number = r.hands[1].joints[25].flags = i;
    memcpy(both, pose, sizeof pose);
    memcpy(both + sizeof pose, &r, sizeof r);
    const size_t first = i % 2 ? sizeof both : i * 11;
    CHECK("send", send(host, both, first, 0) == static_cast<ssize_t>(first));
    if (first < sizeof both) CHECK("the rest", send(host, both + first, sizeof both - first, 0) > 0);
  }
  CHECK("all came whole", becomes(g_records, 200) && becomes(g_poses, 200) && g_number == 200);

  uint8_t now[72] = {'I', 'X', 'H', 'N', 0x3f};
  const uint64_t time = 77;
  const uint32_t room = 5;
  float f[13];
  for (int i = 0; i < 13; ++i) f[i] = static_cast<float>(i + 1);
  memcpy(now + 8, &time, 8), memcpy(now + 16, &room, 4), memcpy(now + 20, f, sizeof f);
  CHECK("the head now", send(host, now, sizeof now, 0) == sizeof now && becomes(g_nows, 1));

  const int late = join(hostlink::g_port);
  CHECK("a later client", send(late, says, sizeof says, 0) == sizeof says && want(late, 2000) == 7);
  hostlink::tracking(0);
  CHECK("off", want(host, 2000) == 0 && want(late, 2000) == 0);
  close(host);
  CHECK("its end", becomes(g_ended, 1));
  printf(failures ? "visiontracklinktest: %d failed\n" : "visiontracklinktest: ok\n", failures);
  fflush(stdout);
  _exit(failures ? 1 : 0);
}
