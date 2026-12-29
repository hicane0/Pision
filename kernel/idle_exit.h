// SPDX-License-Identifier: GPL-3.0-or-later

// A service that has nothing to do may be ended when memory is short, and launchd starts it again
// when somebody asks for it. It says itself whether it has: launchd's job properties
// EnablePressuredExit and EnableTransactions make libxpc enrol the process with the kernel
// (proc_track_dirty), and each open transaction makes it "dirty" (proc_set_dirty) until the last one
// ends. A clean one keeps nothing that is not written down, by its own word. iDroid keeps what it says
// (proc.h's DirtyState and MemoryStatus); here is only who of them goes, and when.
//
// iDroid has rules for that too, made for a phone (proc.h's idle_exit_policy): vision_policy.h's switch says which work.
//
// Who is ended, and when, is not the services' to say. From a little before a memory warning on pid 1 ends
// the clean ones, the longest idle first, a few each second, so that it stops as soon as there is enough: XNU
// ends one each second on macOS, and on iOS one after the other until enough is available. One that has just
// become idle is left alone for a while. Any program that has come back stays for minutes, and so does one whose
// start would cost much. A warning changes none of this. While memory is critical (memory_notes.h), and has been
// for a few seconds, more go, and sooner. Whatever the level, one that was back soon after its end is in use, and
// one that somebody waits for is not ended.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace idroid::idle_exit {

// The cause of an end by jetsam, as its exit reason has it (JETSAM_REASON_*, in the namespace
// OS_REASON_JETSAM of bsd/sys/reason.h): 1 generic, 2 memory-highwater, 4 memory-vmpage-shortage,
// 9 idle-exit.
inline constexpr uint32_t kReasonNamespace = 1, kReasonGeneric = 1, kReasonIdleExit = 9;

// How many may be ended each second when memory is critical (--idle-exit N). 0: none, and none before that either.
inline int g_critical_pace = 8;
// For so long without a break the share has to have been under critical's mark. The headset's cameras take about
// 800 MiB for one second again and again (memory_notes.h), and an end would give nothing back in that time.
inline constexpr int64_t kCriticalNs = 3'000'000'000;
// Before that, and at a warning as well, below this share of memory available, in percent: opening a few windows
// takes 1.5 GB in 17 s, and what a service gives back is a few MiB, so the room has to be there already
// (--idle-early PCT[,PER_SECOND[,STAY[,START]]]). 0: only when critical.
struct Early {
  long pct = 25;
  int per_second = 2;
  int stay_s = 300;  // how long one that stays (below) has to have been idle; most are asked again after 10 to 120 s
  int start_s = 90;  // for so long from the start it goes faster (kStartPerSecond), 0: not at all
};
// A start brings about 240 programs up within 30 s, and half of them have nothing to do after that. The least memory is
// available just then, so they are not to wait: but for those that are asked again in every start (Terms::start).
inline constexpr int kStartPerSecond = 4, kStartIdleS = 10;
inline Early g_early{};
// One that has used this much processor time, in seconds, stays like one that has come back: it would use much again.
inline constexpr double kDearCpu = 1.0;

// What applies now: how many each second, how long one has to have been idle, how long the same program is left
// alone after its last end, and how long one that stays has to have been idle: that came back, or is dear.
struct Terms {
  int budget;
  int64_t idle_ns, wait_ns, stay_ns;
  bool start;  // the faster pace of a start: whoever will be asked again soon is left out
};
// `critical_ns`: for how long the share has been under critical's mark; `up_ns`: since the start.
inline Terms terms(long pct, int64_t critical_ns, int critical_pace, const Early& early, int64_t up_ns) {
  constexpr int64_t s = 1'000'000'000;
  if (!critical_pace) return {};
  // (XNU's ageing: 2 to 10 s, the longer the sooner it came back before.)
  if (critical_ns >= kCriticalNs) return {critical_pace, 10 * s, 20 * s, 10 * s, false};
  // What would be back within the minute costs more than it gives.
  if (pct >= early.pct) return {};
  if (up_ns < early.start_s * s)
    return {std::max(early.per_second, kStartPerSecond), kStartIdleS * s, 120 * s, early.stay_s * s, true};
  return {early.per_second, 30 * s, 120 * s, early.stay_s * s, false};
}

// Who was ended, by path. XNU leaves a service that launchd had to start again within 10 s alone for
// longer before the next time, too. In one session on the headset 211 of 343 came back within four
// minutes, at 0.2 s of processor time each, so here it is for much longer. One thread's (pid 1's).
class History {
 public:
  static constexpr int64_t kSoonNs = 120'000'000'000;   // back within this it is in use
  static constexpr int64_t kAloneNs = 600'000'000'000;  // and left alone for this long from then on
  static uint64_t hash(const char* path) {
    uint64_t h = 1469598103934665603ull;
    for (; *path; ++path) h = (h ^ static_cast<uint8_t>(*path)) * 1099511628211ull;
    return h ? h : 1;
  }
  // `wait_ns`: between two ends of one program, at least (Terms).
  bool may_end(const char* path, int64_t now_ns, int64_t wait_ns) const {
    const uint64_t h = hash(path);
    for (const Entry& e : entries_)
      if (e.hash == h) return now_ns - e.at_ns >= wait_ns && now_ns >= e.alone_until_ns;
    return true;
  }
  // Whether a process of `path` that enrolled at `enrolled_ns` was started after the program was ended.
  bool returned(const char* path, int64_t enrolled_ns) const {
    const uint64_t h = hash(path);
    for (const Entry& e : entries_)
      if (e.hash == h) return enrolled_ns >= e.at_ns;
    return false;
  }
  // Whether a process that came back is to put its memory into the swap while it stays: once for each. (Of two of one
  // program only the younger is told.)
  bool swap_once(const char* path, int64_t enrolled_ns) {
    const uint64_t h = hash(path);
    for (Entry& e : entries_)
      if (e.hash == h) {
        if (enrolled_ns < e.at_ns || enrolled_ns <= e.swapped_ns) return false;
        e.swapped_ns = enrolled_ns;
        return true;
      }
    return false;
  }
  // A process of `path` was seen for the first time since its end: it enrolled at `enrolled_ns`.
  void came_back(const char* path, int64_t enrolled_ns) {
    const uint64_t h = hash(path);
    for (Entry& e : entries_)
      if (e.hash == h && enrolled_ns >= e.at_ns && enrolled_ns - e.at_ns < kSoonNs) e.alone_until_ns = enrolled_ns + kAloneNs;
  }
  // `path` is ended now.
  void ended(const char* path, int64_t now_ns) {
    const uint64_t h = hash(path);
    Entry* to = &entries_[0];
    for (Entry& e : entries_) {
      if (e.hash == h) {
        e.at_ns = now_ns;
        return;
      }
      if (to->hash && (!e.hash || e.at_ns < to->at_ns)) to = &e;  // a free entry, or the oldest
    }
    *to = {h, now_ns, 0, 0};
  }

 private:
  struct Entry {
    uint64_t hash;  // 0: free
    int64_t at_ns;
    int64_t alone_until_ns;
    int64_t swapped_ns;  // the enrolment of the last one that swap_once() named
  };
  Entry entries_[512] = {};
};

struct Service {
  int32_t pid, host;
  bool may_exit;
  int64_t since_ns, enrolled_ns;  // DirtyState's clean_at_ns and tracked_at_ns
  char path[256];
};
// The order in which they are ended: the longest idle first.
inline void longest_first(const Service** s, int n) {
  std::sort(s, s + n, [](const Service* a, const Service* b) { return a->since_ns < b->since_ns; });
}

// "8" (--idle-exit), "0" for never; false: neither.
inline bool parse_pace(const char* text, int* out) {
  int critical;
  char more;
  if (sscanf(text, "%d%c", &critical, &more) != 1 || critical < 0 || critical > 64) return false;
  *out = critical;
  return true;
}

// "25", "25,2", "25,2,300" or "25,2,300,90" (--idle-early), "0" for never; false: none of these.
inline bool parse_early(const char* text, Early* out) {
  Early e;
  char comma = ',', comma2 = ',', comma3 = ',', more;
  const int n = sscanf(text, "%ld%c%d%c%d%c%d%c", &e.pct, &comma, &e.per_second, &comma2, &e.stay_s, &comma3, &e.start_s, &more);
  if ((n != 1 && n != 3 && n != 5 && n != 7) || comma != ',' || comma2 != ',' || comma3 != ',' || e.pct < 0 || e.pct > 90 ||
      e.per_second < 1 || e.per_second > 64 || e.stay_s < 30 || e.stay_s > 3600 || e.start_s < 0 || e.start_s > 600)
    return false;
  *out = e;
  return true;
}

// What an end gives back, in KiB, from the texts of /proc/PID/smaps_rollup and status: the pages that are
// this process's alone, and its page tables. (What it shares since a fork stays for the others.)
inline int64_t given_back_kb(const char* rollup, const char* status) {
  auto value = [](const char* text, const char* key) -> int64_t {
    const char* at = strstr(text, key);
    return at ? strtoll(at + strlen(key), nullptr, 10) : 0;
  };
  return value(rollup, "\nPrivate_Dirty:") + value(rollup, "\nSwapPss:") + value(status, "\nVmPTE:");
}

}  // namespace idroid::idle_exit
