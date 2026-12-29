// SPDX-License-Identifier: GPL-3.0-or-later

// Pision: the pictures of another process over the panel link (kernel/hostlink.h, publish_front). On visionOS one
// process serves the link and another swaps: a tool gets the pictures the GPU's host shows itself too, a few times a
// second and the last one always; the app, which said that it takes none of those ('IDNP'), only the link's own.
//   scripts/test-host.sh
#include <arpa/inet.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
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

static int failures = 0;
#define CHECK(what, ...)                             \
  do {                                               \
    if (!(__VA_ARGS__)) {                            \
      printf("FAIL %s (line %d)\n", what, __LINE__); \
      ++failures;                                    \
    }                                                \
  } while (0)

// The picture of surface N is one pixel of the colour N.
static thread_local uint32_t t_pixel;
static std::atomic<int> scans{0};
static std::atomic<bool> reading{false};
static bool lock(hostlink::Picture* out) {
  bool ours = true;
  const uint32_t surface = hostlink::published_front(&ours);
  if (!surface || ours) return false;
  t_pixel = surface;
  ++scans;
  while (reading.load()) usleep(1000);
  *out = {reinterpret_cast<const uint8_t*>(&t_pixel), 1, 1, 4, false};
  return true;
}
static void unlock() {}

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
// The pictures that come until none came for `ms`; in `last` the newest one's bytes.
static int pictures(int fd, int ms, uint32_t* last) {
  pollfd p{fd, POLLIN, 0};
  uint32_t h[4];
  int n = 0;
  while (poll(&p, 1, ms) == 1) {
    if (recv(fd, h, sizeof h, MSG_WAITALL) != sizeof h) return -1;
    if (h[0] != 0x42464449) continue;  // 'IDFB'
    if (h[1] != 1 || h[2] != 1 || recv(fd, last, 4, MSG_WAITALL) != 4) return -1;
    ++n;
  }
  return n;
}
// The number of the surface in a picture's bytes, in whichever order of colours the link sends them.
static uint32_t number(uint32_t pixel) {
  const uint32_t a = pixel & 0xff, b = pixel >> 16 & 0xff;
  return a ? a : b;
}
// Another process swaps `n` pictures, 10 ms apart, from `first`; and says that the last one stands still.
static void swaps(uint32_t first, int n, bool shown_by_host) {
  if (!fork()) {
    for (int i = 0; i < n; ++i) {
      if (i) usleep(10000);
      hostlink::publish_front(first + i, shown_by_host);
    }
    if (shown_by_host) {
      usleep(100000);
      hostlink::publish_front(first + n - 1, true, true);
    }
    _exit(0);
  }
}

int main() {
  shm::init();
  hostlink::init();
  hostlink::g_port = 20000 + getpid() % 20000;
  hostlink::set_scanout(lock, unlock);
  hostlink::start();
  uint32_t pixel = 0;
  const int app = join(hostlink::g_port);
  const uint32_t none[5] = {0x504e4449, 1};  // 'IDNP'
  CHECK("the app says that it takes none", send(app, none, sizeof none, 0) == sizeof none);
  CHECK("no picture yet", pictures(app, 300, &pixel) == 0);

  // Nobody takes them: they are kept, and one that connects later gets the last.
  swaps(1, 5, true);
  wait(nullptr);
  CHECK("the app gets none that the host shows", pictures(app, 300, &pixel) == 0);
  // A tool reads the current picture. A swap while the GPU is copying it
  // must not immediately start another copy for the same sample.
  reading = true;
  const int tool = join(hostlink::g_port);
  for (int i = 0; i < 500 && !scans; ++i) usleep(1000);
  CHECK("the tool is reading the front", scans == 1);
  if (!fork()) {
    hostlink::publish_front(6, true);
    _exit(0);
  }
  wait(nullptr);
  reading = false;
  CHECK("a tool gets the picture as it is", pictures(tool, 300, &pixel) == 1 && number(pixel) == 5);
  CHECK("one scan, including the swap during the read", scans == 1);

  // 100 pictures in about a second: a few of them, and the last.
  swaps(10, 100, true);
  const int n = pictures(tool, 600, &pixel);
  wait(nullptr);
  CHECK("a tool gets a few a second", n >= 3 && n <= 15);
  CHECK("and the last", number(pixel) == 109);
  CHECK("the app still none", pictures(app, 300, &pixel) == 0);

  // One that only the link shows goes to both.
  swaps(200, 1, false);
  wait(nullptr);
  CHECK("the link's own: the app", pictures(app, 300, &pixel) == 1 && number(pixel) == 200);
  CHECK("the link's own: the tool", pictures(tool, 300, &pixel) == 1 && number(pixel) == 200);

  // With the tool gone nobody is told again.
  close(tool);
  usleep(200000);
  swaps(20, 30, true);
  wait(nullptr);
  CHECK("the app none after the tool left", pictures(app, 300, &pixel) == 0);
  printf(failures ? "visionfronttest: %d failed\n" : "visionfronttest: ok\n", failures);
  return failures != 0;
}
