// SPDX-License-Identifier: GPL-3.0-or-later

#include "vision_early_swap.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <vector>

#include "identity.h"
#include "log.h"
#include "path.h"
#include "proc.h"
#include "shm.h"
#include "signals.h"
#include "vision_memory.h"
#include "vision_pagemap.h"
#include "vision_policy.h"

#ifndef MADV_PAGEOUT
#define MADV_PAGEOUT 21
#endif
namespace idroid::vision {

namespace {

constexpr uint64_t kChunk = 2 << 20;  // an mmap of another thread waits for one madvise at most

int64_t now_ns(clockid_t clock = CLOCK_MONOTONIC) {
  timespec t{};
  clock_gettime(clock, &t);
  return static_cast<int64_t>(t.tv_sec) * 1'000'000'000 + t.tv_nsec;
}

bool read_text(const char* file, char* out, size_t cap) {
  const int fd = open(file, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return false;
  const ssize_t n = read(fd, out, cap - 1);
  close(fd);
  out[n > 0 ? n : 0] = 0;
  return n > 0;
}

// What of this process's memory can have pages of its own: both the guest's mappings and ikernel's
// own private heap/data/idle stacks (~1.5 MiB per process on Android scudo). Skips reservations
// larger than kSpanMost, special kernel [vvar*] mappings, the watcher thread's own stack, and
// ikernel's own static data segment so the turn does not immediately refault itself.
constexpr uint64_t kSpanMost = 8ull << 30;
std::vector<Span> own_spans(uint64_t stack_addr, uint64_t data_addr) {
  std::vector<Span> spans;
  FILE* maps = fopen("/proc/self/maps", "re");
  char line[1024];
  Span s;
  while (maps && fgets(line, sizeof line, maps)) {
    if (!parse_private_span(line, &s) || s.hi - s.lo > kSpanMost) continue;
    if (strstr(line, "[vvar")) continue;
    if ((stack_addr >= s.lo && stack_addr < s.hi) || (data_addr >= s.lo && data_addr < s.hi)) continue;
    spans.push_back(s);
  }
  if (maps) fclose(maps);
  return spans;
}

// Calls use(from, to) for each run of pages in `spans` that are in memory and this process's own.
// Returns 0 or the host's errno. (A mapping that is gone by now has none.)
template <class Use>
int own_pages(int pagemap, const std::vector<Span>& spans, Use use) {
  for (const Span& s : spans)
    if (const int e = each_run(pagemap, s.lo, s.hi, own_in_memory, use)) return e;
  return 0;
}

bool memory_now(int64_t* available_pct, bool* room) {
  char text[4096];
  if (!read_text("/proc/meminfo", text, sizeof text)) return false;
  auto value = [&text](const char* key) -> int64_t {
    const char* at = strstr(text, key);
    return at ? strtoll(at + strlen(key), nullptr, 10) : 0;
  };
  const int64_t total = value("MemTotal:");
  if (total <= 0) return false;
  *available_pct = value("\nMemAvailable:") * 100 / total;
  *room = value("\nSwapFree:") * 10 > value("\nSwapTotal:");  // a full swap is not ours to fill
  return true;
}

bool is_told(int32_t pid) {
  for (const auto& t : g_early_swap->told) {
    const int32_t v = t.load(std::memory_order_relaxed);
    if (v == pid || v == -pid) return true;
  }
  return false;
}

// Claims one free slot in told[] for `pid` (negative if from vision_idle). Returns false if
// already queued or no slot is free. Safe alongside concurrent callers (watch and vision_idle).
bool enqueue_one(int32_t pid, bool from_idle) {
  if (pid <= 0 || is_told(pid)) return false;
  const int32_t val = from_idle ? -pid : pid;
  for (auto& t : g_early_swap->told) {
    int32_t zero = 0;
    if (t.load(std::memory_order_relaxed) == 0 && t.compare_exchange_strong(zero, val)) return true;
  }
  return false;
}

// Drops slots belonging to processes that exited before taking their turn.
void prune_dead_slots(const proc::Info* all, int n) {
  for (auto& t : g_early_swap->told) {
    const int32_t v = t.load(std::memory_order_relaxed);
    if (!v) continue;
    const int32_t pid = std::abs(v);
    bool alive = false;
    for (int i = 0; i < n; ++i)
      if (!all[i].exited && all[i].pid == pid) { alive = true; break; }
    if (!alive) {
      int32_t expect = v;
      t.compare_exchange_strong(expect, 0);
    }
  }
}

// One look at every process; `seen[0..*n_seen)` is the watcher's compacted memory of live processes.
void look(EarlySwapSeen (&seen)[proc::kMaxProcs], int* n_seen, uint32_t gen, bool steady) {
  static proc::Info all[proc::kMaxProcs];  // (the one thread's that looks)
  static EarlySwapClient clients[proc::kMaxProcs];
  int64_t pct;
  bool room;
  if (!memory_now(&pct, &room)) return;
  const bool tell = room && pct < g_early_swap_pct;
  const int64_t now = now_ns();
  const int n = proc::procs_matching(1, 0, all, proc::kMaxProcs);
  prune_dead_slots(all, n);
  int due = 0;
  for (int i = 0; i < n; ++i) {
    const int32_t host = all[i].exited ? 0 : proc::host_pid_of(all[i].pid);
    char file[40], text[4096], path[path::kMax];
    uint64_t ticks;
    if (host <= 0) continue;
    snprintf(file, sizeof file, "/proc/%d/stat", host);
    if (!read_text(file, text, sizeof text) || !early_swap_ticks(text, &ticks)) continue;
    int place = -1;
    for (int k = 0; k < *n_seen; ++k)
      if (seen[k].host == host) { place = k; break; }
    if (place < 0) {
      if (*n_seen >= proc::kMaxProcs) continue;
      place = (*n_seen)++;
      seen[place] = {};
    }
    EarlySwapSeen& s = seen[place];
    early_swap_observe(&s, host, ticks, now);
    s.gen = gen;

    bool have_use = false;
    MemoryUse use{};
    auto read_use = [&] {
      if (have_use) return true;
      snprintf(file, sizeof file, "/proc/%d/status", host);
      have_use = read_text(file, text, sizeof text) && memory_use(text, &use);
      return have_use;
    };

    if (s.pending_rest) {
      if (!is_told(all[i].pid)) {
        if (read_use()) early_swap_finish_turn(&s, use.anon, steady);
      } else if (now - s.last_told_ns >= kEarlySwapPendingTimeoutNs) {
        s.pending_rest = false;  // watcher never took it; retry after next idle wait
      }
    }

    if (!early_swap_due(&s, host, ticks, now, steady) || !tell) continue;
    if (!proc::path_of(all[i].pid, path, sizeof path) || early_swap_spares(path)) continue;
    if (!read_use() || !early_swap_worth(&s, use.anon, steady)) continue;
    clients[due++] = {all[i].pid, place, use.anon - s.rest_kb, use.anon};
  }
  const int limit = steady ? kEarlySwapSteadyPerLook : kEarlySwapPerTick;
  due = early_swap_choose(clients, due, limit);
  int32_t pids[kEarlySwapPerTick];
  int queued = 0;
  for (int i = 0; i < due; ++i) {
    if (!enqueue_one(clients[i].pid, false)) continue;
    early_swap_told(&seen[clients[i].seen], now, clients[i].anon_kb, steady);
    pids[queued++] = clients[i].pid;
  }
  if (queued) proc::wake_watchers(pids, queued);

  // Drop exited host processes so seen[] never fills up over long sessions.
  for (int k = 0; k < *n_seen;) {
    if (seen[k].gen == gen) ++k;
    else seen[k] = seen[--(*n_seen)];
  }
}

std::atomic<bool> g_watch_over;  // after the first minute, vision_idle may also tell returned services

void* watch(void*) {
  static EarlySwapSeen seen[proc::kMaxProcs];
  int n_seen = 0;
  uint32_t gen = 0;
  const int64_t until = now_ns() + kEarlySwapNs;
  do {
    look(seen, &n_seen, ++gen, false);
    timespec t{1, 0};
    while (nanosleep(&t, &t) != 0) {}
  } while (now_ns() < until);
  const uint64_t first_kb = g_early_swap->kb.load();
  const uint32_t first_turns = g_early_swap->turns.load();
  const uint64_t first_cpu = g_early_swap->cpu_us.load();
  const int e = g_early_swap->error.load();
  char trouble[80] = "";
  if (e) snprintf(trouble, sizeof trouble, "; some could not: %s", strerror(e));
  logf("ikernel: early swap: idle services put %llu MiB out in the first minute, in %u turns and %llu ms of processor time%s",
       static_cast<unsigned long long>(first_kb / 1024), first_turns,
       static_cast<unsigned long long>(first_cpu / 1000), trouble);
  g_watch_over.store(true);
  for (int k = 0; k < n_seen; ++k) early_swap_enter_steady(&seen[k]);

  setpriority(PRIO_PROCESS, static_cast<id_t>(gettid()), 10);
  uint32_t steady_looks = 0, said_turns = first_turns;
  for (;;) {
    timespec t{kEarlySwapSteadyEveryS, 0};
    while (nanosleep(&t, &t) != 0) {}
    look(seen, &n_seen, ++gen, true);
    ++steady_looks;
    // Log 2 min after the first minute (t = 180 s), and then every 10 min if any turns ran.
    if (steady_looks == 120 / kEarlySwapSteadyEveryS || steady_looks % (600 / kEarlySwapSteadyEveryS) == 0) {
      const uint32_t turns = g_early_swap->turns.load();
      if (turns == said_turns) continue;
      said_turns = turns;
      const int se = g_early_swap->error.load();
      char st[80] = "";
      if (se) snprintf(st, sizeof st, "; some could not: %s", strerror(se));
      logf("ikernel: early swap: resting services put %llu MiB out after the first minute, in %u turns and %llu ms of processor time%s",
           static_cast<unsigned long long>((g_early_swap->kb.load() - first_kb) / 1024), turns - first_turns,
           static_cast<unsigned long long>((g_early_swap->cpu_us.load() - first_cpu) / 1000), st);
    }
  }
  return nullptr;
}

void early_swap_own(bool from_idle) {
  const int64_t begun = now_ns(CLOCK_THREAD_CPUTIME_ID);
  const int stack_marker = 0;
  // What went is counted, not what was asked for: a page shared since a fork stays, for one.
  auto swapped_kb = [] {
    char text[4096];
    MemoryUse use;
    return read_text("/proc/self/status", text, sizeof text) && memory_use(text, &use) ? use.swap : 0;
  };
  const int fd = open("/proc/self/pagemap", O_RDONLY | O_CLOEXEC);
  int e = fd < 0 ? errno : 0;
  if (!e) {
    const int64_t before = swapped_kb();
    const auto spans = own_spans(reinterpret_cast<uint64_t>(&stack_marker),
                                 reinterpret_cast<uint64_t>(&g_early_swap));
    e = own_pages(fd, spans, [](uint64_t from, uint64_t to) {
      for (; from < to; from += std::min(kChunk, to - from))
        madvise(reinterpret_cast<void*>(from), std::min(kChunk, to - from), MADV_PAGEOUT);
    });
    const uint64_t moved = static_cast<uint64_t>(std::max<int64_t>(swapped_kb() - before, 0));
    if (from_idle) g_early_swap->idle_kb.fetch_add(moved);
    else g_early_swap->kb.fetch_add(moved);
    close(fd);
  }
  if (e) g_early_swap->error.store(e);
  if (!from_idle) {
    g_early_swap->turns.fetch_add(1);
    g_early_swap->cpu_us.fetch_add((now_ns(CLOCK_THREAD_CPUTIME_ID) - begun) / 1000);
  }
}

}  // namespace

void early_swap_init() {
  if (!identity::vision() || g_early_swap_pct <= 0 || idroids_way(kPolicySwap)) return;
  g_early_swap_own = early_swap_own;
  g_early_swap = shm::make<EarlySwapShared>();
}

void early_swap_watch() {
  if (!g_early_swap) return;
  pthread_t thread;
  if (create_host_thread(&thread, nullptr, watch, nullptr) == 0) pthread_detach(thread);
  else logf("ikernel: early swap: no thread for it");
}

bool early_swap_may_tell() {
  int64_t pct;
  bool room;
  return g_early_swap && g_watch_over.load() && memory_now(&pct, &room) && room;
}

void early_swap_tell(const int32_t* pids, int n) {
  if (!g_early_swap || n <= 0) return;
  int32_t woke[kEarlySwapPerTick];
  int queued = 0;
  for (int i = 0; i < n && queued < kEarlySwapPerTick; ++i)
    if (enqueue_one(pids[i], true)) woke[queued++] = pids[i];
  if (queued) proc::wake_watchers(woke, queued);
}

}  // namespace idroid::vision
