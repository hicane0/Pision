// SPDX-License-Identifier: GPL-3.0-or-later

// Host test of shm::alloc, shm::alloc_raw, and punched-hole large-block reuse, and of a fork while
// another thread waits for an shm::Lock.
//   scripts/test-host.sh
#include <pthread.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

#include "../../kernel/shm.h"

namespace idroid {
void logf(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vfprintf(stderr, fmt, ap);
  va_end(ap);
  fputc(10, stderr);
}
[[noreturn]] void fatal(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vfprintf(stderr, fmt, ap);
  va_end(ap);
  fputc(10, stderr);
  abort();
}
}  // namespace idroid

using namespace idroid;

static int failures;

static void check(bool ok, const char* what) {
  printf("%s %s\n", ok ? "ok" : "FAIL", what);
  if (!ok) ++failures;
}

static bool all_zero(const uint8_t* p, size_t n) {
  for (size_t i = 0; i < n; ++i)
    if (p[i] != 0) return false;
  return true;
}

// What shm gave back last. From the moment the kernel has taken the pages they allow no access until reopen():
// if shm touches one of them again, SIGSEGV ends the test. Which pages are resident says nothing about shm:
// whoever reads this process from outside (/proc/PID/mem, as the agent on GitHub's runners does with each new
// process) fills the holes with new pages, and a hole in a huge page may keep its pages.
static uintptr_t removed_lo, removed_hi;
extern "C" int __real_madvise(void*, size_t, int);
extern "C" int __wrap_madvise(void* p, size_t n, int advice) {
  const int r = __real_madvise(p, n, advice);
  if (advice == MADV_REMOVE && r == 0 && mprotect(p, n, PROT_NONE) == 0) {
    removed_lo = reinterpret_cast<uintptr_t>(p);
    removed_hi = removed_lo + n;
  }
  return r;
}

static void reopen() {
  if (removed_hi) mprotect(reinterpret_cast<void*>(removed_lo), removed_hi - removed_lo, PROT_READ | PROT_WRITE);
  removed_lo = removed_hi = 0;
}

static uintptr_t page_up(const void* p) {
  const uintptr_t mask = sysconf(_SC_PAGESIZE) - 1;
  return (reinterpret_cast<uintptr_t>(p) + mask) & ~mask;
}

// Fills a block, frees it and allocates it again. All its pages past the first are to be given back, and zero
// afterwards without a touch of shm's.
static uint8_t* free_and_alloc(uint8_t* p, size_t n, const char* back, const char* same) {
  reopen();
  memset(p, 0xA5, n);
  shm::free(p);
  check(removed_lo == page_up(p) && removed_hi >= page_up(p + n), back);
  fflush(stdout);
  auto* again = static_cast<uint8_t*>(shm::alloc(n));
  reopen();
  check(again == p, same);
  return again;
}

// The first thread of a process that waits for a lock must not leave the lock unusable in a child
// forked meanwhile: it once measured the counter's rate there, for 20 ms, under the guard of a
// function-local static, and the child's own first wait never ended. Runs before any other lock use.
struct ForkWait {
  shm::Lock lock;
  std::atomic<int> child_runs{0};
};

static void* wait_for_lock(void* arg) {
  shm::Hold hold(static_cast<ForkWait*>(arg)->lock);
  return nullptr;
}

static void test_fork_beside_waiter() {
  auto* s = shm::make<ForkWait>();
  s->lock.lock();
  pthread_t waiter;
  check(pthread_create(&waiter, nullptr, wait_for_lock, s) == 0, "start a thread that waits");
  usleep(5000);  // into its first wait, and into the 20 ms a measurement would take
  const pid_t child = fork();
  if (child == 0) {
    shm::reset_after_fork();
    s->child_runs.store(1);
    shm::Hold hold(s->lock);  // the parent still has it: this waits too
    _exit(0);
  }
  while (!s->child_runs.load()) usleep(1000);
  usleep(50000);
  s->lock.unlock();
  pthread_join(waiter, nullptr);
  int st = 0;
  pid_t done = 0;
  for (int i = 0; i < 300 && (done = waitpid(child, &st, WNOHANG)) == 0; ++i) usleep(10000);
  if (done == 0) {
    kill(child, SIGKILL);
    waitpid(child, &st, 0);
  }
  check(done == child && WIFEXITED(st) && WEXITSTATUS(st) == 0,
        "a child forked beside a waiting thread gets the lock");
}

int main() {
  shm::init();
  test_fork_beside_waiter();

  // 1. Small/medium reused blocks zero all requested bytes after dirty free (via alloc & alloc_raw).
  for (size_t n : {size_t{1}, size_t{17}, size_t{4096}, size_t{65536}, size_t{524288}}) {
    uint8_t* p1 = static_cast<uint8_t*>(shm::alloc(n));
    check(p1 != nullptr && all_zero(p1, n), "small fresh alloc is zero");
    memset(p1, 0xA5, n);
    shm::free(p1);
    reopen();

    uint8_t* p2 = static_cast<uint8_t*>(shm::alloc(n));
    check(p2 == p1 && all_zero(p2, n), "small reused alloc is zeroed");
    shm::free(p2);
    reopen();

    uint8_t* p3 = static_cast<uint8_t*>(shm::alloc_raw(n));
    check(p3 == p1, "small alloc_raw reuses free list slot");
    memset(p3, 0x5A, n);
    shm::free(p3);
    reopen();

    uint8_t* p4 = static_cast<uint8_t*>(shm::alloc(n));
    check(p4 == p1 && all_zero(p4, n), "small alloc after alloc_raw+free is zeroed");
    shm::free(p4);
    reopen();
  }

  // 1b. >=64 KiB size-class blocks give their tail pages back on free, and reuse does not touch them.
  constexpr size_t kMed = 200 * 1024;  // fits in the 256 KiB size class
  const size_t page = sysconf(_SC_PAGESIZE);
  uint8_t* m1 = static_cast<uint8_t*>(shm::alloc(kMed));
  check(m1 != nullptr, "medium size-class fresh alloc succeeds");
  uint8_t* m2 = free_and_alloc(m1, kMed, "medium size-class free gives the tail pages back",
                               "medium size-class reused alloc pops same block");
  check(all_zero(m2, kMed), "medium size-class reused alloc reads zero across head and tail");
  shm::free(m2);

  // 2. Large (>1 MiB) reused block keeps punched zero holes instead of re-faulting every page.
  constexpr size_t kBig = 2 * 1024 * 1024;
  uint8_t* b1 = static_cast<uint8_t*>(shm::alloc(kBig));
  check(b1 != nullptr, "large fresh alloc succeeds");
  uint8_t* b2 = free_and_alloc(b1, kBig, "large free gives the pages past the first back", "large reused alloc pops same block");
  check(all_zero(b2, kBig), "large reused alloc reads zero across head page and punched holes");
  shm::free(b2);
  reopen();

  // 3. alloc_raw on large block followed by alloc still yields clean zeroed memory.
  uint8_t* b3 = static_cast<uint8_t*>(shm::alloc_raw(kBig));
  check(b3 == b1, "large alloc_raw reuses block");
  b3[0] = 0x3C;
  b3[4080] = 0x3C;
  b3[kBig / 2] = 0x3C;
  b3[kBig - 1] = 0x3C;
  check(b3[0] == 0x3C && b3[kBig / 2] == 0x3C && b3[kBig - 1] == 0x3C,
        "large alloc_raw accepts writes");
  uint8_t* b4 = free_and_alloc(b3, kBig, "large free after alloc_raw gives the pages back", "large alloc after alloc_raw reuses block");
  check(all_zero(b4, kBig), "large alloc after alloc_raw+free is zero across full 2 MiB");
  shm::free(b4);

  // A page-aligned start and a partial last page must keep the following bytes.
  auto* bytes = static_cast<uint8_t*>(shm::alloc(4 * page));
  const uintptr_t mask = page - 1;
  auto* start = reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(bytes) + page) & ~mask);
  const size_t len = page + page / 2;
  reopen();
  memset(start - 1, 0x5A, len + 2);
  shm::zero(start, len);
  check(removed_lo == reinterpret_cast<uintptr_t>(start) && removed_hi == removed_lo + page, "zero releases the complete host page");
  reopen();
  check(all_zero(start, len) && start[-1] == 0x5A && start[len] == 0x5A,
        "zero retains the bytes on either side of the range");
  shm::free(bytes);

  if (failures) {
    fprintf(stderr, "shmtest: %d failed\n", failures);
    return 1;
  }
  printf("shmtest: all ok\n");
  return 0;
}
