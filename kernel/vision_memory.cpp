// SPDX-License-Identifier: GPL-3.0-or-later

#include "vision_memory.h"

#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "identity.h"
#include "log.h"
#include "path.h"
#include "proc.h"
#include "shm.h"
#include "signals.h"
#include "vision_start_cpu.h"
#include "vision_starts.h"
#include "vision_tables.h"

namespace idroid::vision {

namespace {

constexpr char kDirectory[] = "/private/var/idroid";
constexpr char kLog[] = "/private/var/idroid/memory.log";
constexpr char kOlder[] = "/private/var/idroid/memory.old.log";
constexpr off_t kLogCap = 2 << 20;  // about 14 hours, and the file before as much again

char g_file[path::kMax], g_older[path::kMax], g_services[path::kMax];
pid_t g_app;  // the process that started this one

// The whole of a small file of /proc, for its fields.
bool read_text(const char* file, char* out, size_t cap) {
  const int fd = open(file, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return false;
  size_t have = 0;
  while (have + 1 < cap) {
    const ssize_t n = read(fd, out + have, cap - 1 - have);
    if (n <= 0) break;
    have += static_cast<size_t>(n);
  }
  out[have] = 0;
  close(fd);
  return have > 0;
}

bool use_of(int32_t host_pid, MemoryUse* out) {
  char file[40], text[4096];
  if (host_pid <= 0) return false;
  snprintf(file, sizeof file, "/proc/%d/status", host_pid);
  return read_text(file, text, sizeof text) && memory_use(text, out);
}

void write_line(const char* what) {
  struct stat st;
  if (stat(g_file, &st) == 0 && st.st_size > kLogCap) rename(g_file, g_older);
  const int fd = open(g_file, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
  if (fd < 0) return;
  const time_t now = time(nullptr);
  tm utc{};
  gmtime_r(&now, &utc);
  dprintf(fd, "%04d-%02d-%02dT%02d:%02d:%02dZ %s\n", utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday, utc.tm_hour,
          utc.tm_min, utc.tm_sec, what);
  close(fd);
}

void look() {
  static proc::Info all[proc::kMaxProcs];  // (the one thread's that writes)
  MemoryLine m{};
  char text[4096];
  if (!read_text("/proc/meminfo", text, sizeof text)) return;
  auto value = [&text](const char* key) -> int64_t {
    const char* at = strstr(text, key);
    return at ? strtoll(at + strlen(key), nullptr, 10) : 0;
  };
  m.available = value("\nMemAvailable:");
  m.free = value("\nMemFree:");
  m.swapped = value("\nSwapTotal:") - value("\nSwapFree:");
  m.fixed = value("\nUnevictable:");  // on the headset the graphics memory in use is in here
  m.graphics = strstr(text, "\nGfxTotal:") ? value("\nGfxTotal:") : -1;  // PICO's kernel has this line
  const int n = proc::procs_matching(1, 0, all, proc::kMaxProcs);
  for (int i = 0; i < n; ++i) {
    MemoryUse use;
    if (all[i].exited || !use_of(proc::host_pid_of(all[i].pid), &use)) continue;
    ++m.guests;
    m.all.anon += use.anon;
    m.all.swap += use.swap;
    m.all.tables += use.tables;
    const int64_t sum = use.anon + use.swap + use.tables;
    if (sum <= m.biggest_kb) continue;
    m.biggest_kb = sum;
    m.biggest = all[i].comm;
  }
  if (!use_of(g_memory->host.load(std::memory_order_relaxed), &m.host)) m.host.anon = -1;
  if (!use_of(g_app, &m.app)) m.app.anon = -1;
  char line[400];
  memory_text(m, line, sizeof line);
  write_line(line);
}

bool ticks_of(int32_t host_pid, StartTicks* out) {
  char file[40], text[1024];
  if (host_pid <= 0) return false;
  snprintf(file, sizeof file, "/proc/%d/stat", host_pid);
  return read_text(file, text, sizeof text) && start_ticks(text, out);
}

// services.tsv; the seconds count back from now. A process is idle for as long as it has used no processor time, to one look.
void services_table() {
  static proc::Info all[proc::kMaxProcs];  // (the one thread's that writes, as the next)
  static struct {
    int32_t host;
    uint32_t look;
    double cpu;
    int64_t since;
  } seen[proc::kMaxProcs];
  static uint32_t looks = 1;
  ++looks;
  char fresh[path::kMax + 8];
  snprintf(fresh, sizeof fresh, "%s.new", g_services);
  FILE* f = fopen(fresh, "we");
  if (!f) return;
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  const int64_t now = t.tv_sec * 1'000'000'000LL + t.tv_nsec;
  fprintf(f, "pid\thost\tname\tstate\tclean_s\tcpu_s\tidle_s\tmemory_kb\tswapped_kb\ttables_kb\tpath\n");
  const int n = proc::procs_matching(1, 0, all, proc::kMaxProcs);
  for (int i = 0; i < n; ++i) {
    const int32_t host = all[i].exited ? 0 : proc::host_pid_of(all[i].pid);
    MemoryUse use;
    StartTicks ticks;
    proc::DirtyState idle{};
    char path[path::kMax] = "";
    if (!use_of(host, &use) || !ticks_of(host, &ticks) || !proc::idle_state(all[i].pid, &idle)) continue;
    proc::path_of(all[i].pid, path, sizeof path);
    const double cpu = static_cast<double>(ticks.user + ticks.system) / static_cast<double>(sysconf(_SC_CLK_TCK));
    int at = -1, free = 0;
    for (int k = 0; k < proc::kMaxProcs && at < 0; ++k) {
      if (seen[k].host == host) at = k;
      else if (seen[k].look + 1 < looks) free = k;  // of one that has gone
    }
    if (at < 0 || seen[at].cpu != cpu) seen[at < 0 ? at = free : at] = {host, looks, cpu, now};
    seen[at].look = looks;
    const char* state = !(idle.flags & proc::DirtyState::kTracked) ? "-" : idle.dirty() ? "dirty" :
                        idle.flags & proc::DirtyState::kIdleExit ? "clean" : "clean, stays";
    fprintf(f, "%d\t%d\t%s\t%s\t%lld\t%.2f\t%lld\t%lld\t%lld\t%lld\t%s\n", all[i].pid, host, all[i].comm, state,
            idle.flags && !idle.dirty() ? static_cast<long long>((now - idle.clean_at_ns) / 1'000'000'000) : 0LL, cpu,
            static_cast<long long>((now - seen[at].since) / 1'000'000'000), static_cast<long long>(use.anon),
            static_cast<long long>(use.swap), static_cast<long long>(use.tables), path);
  }
  if (fclose(f) == 0) rename(fresh, g_services);
}

bool thread_of(int32_t host_pid, StartThread* out) {
  char file[40], text[128];
  snprintf(file, sizeof file, "/proc/%d/schedstat", host_pid);
  return read_text(file, text, sizeof text) && start_thread(text, out);
}

void look_cpu() {
  static proc::Info all[proc::kMaxProcs];  // (the one thread's that writes, as the next two)
  static StartSeen seen;
  static struct {
    int32_t host;
    StartThread thread;
  } before[kStartWaitedCount];
  StartCpuLine l{};
  cpu_set_t cpus;
  if (sched_getaffinity(0, sizeof cpus, &cpus) == 0) l.cpus = CPU_COUNT(&cpus);
  const int n = proc::procs_matching(1, 0, all, proc::kMaxProcs);
  for (int i = 0; i < n; ++i) {
    const int32_t host = all[i].exited ? 0 : proc::host_pid_of(all[i].pid);
    StartTicks now;
    if (!ticks_of(host, &now)) continue;
    l.guest(all[i].comm, seen.since(host, now));
    for (int k = 0; k < kStartWaitedCount; ++k) {
      StartThread t;
      if (strcmp(all[i].comm, kStartWaited[k]) != 0 || !thread_of(host, &t)) continue;
      const StartThread was = before[k].host == host ? before[k].thread : StartThread{0, 0};
      before[k] = {host, t};
      l.waited[k] = {true, {t.ran - was.ran, t.waited - was.waited}};
    }
  }
  const int32_t gpu = g_memory->host.load(std::memory_order_relaxed);
  StartTicks now;
  if (ticks_of(gpu, &now)) l.host = seen.since(gpu, now);
  char line[600];
  start_cpu_text(l, static_cast<double>(sysconf(_SC_CLK_TCK)), line, sizeof line);
  write_line(line);
}

void* record(void*) {
  setpriority(PRIO_PROCESS, static_cast<id_t>(gettid()), 10);
  uint32_t said = 0, looks = 0;
  write_line("visionOS starts; all in MiB; a page that several processes share counts in each");
  for (;;) {
    timespec t{kMemoryEveryMs / 1000, kMemoryEveryMs % 1000 * 1'000'000};
    while (nanosleep(&t, &t) != 0) {}
    memory_kills(&said, write_line);
    look();
    tables_look();
    if (g_services_log) services_table();
    if (looks < kStartCpuForMs / kMemoryEveryMs) look_cpu();
    if (++looks % (60'000 / kMemoryEveryMs) == 0) starts_often(write_line);
  }
  return nullptr;
}

}  // namespace

void memory_init() {
  if (!identity::vision()) return;
  g_memory = shm::make<MemoryShared>();
  g_starts = shm::make<StartsShared>();
}

void memory_record() {
  if (!g_memory) return;
  g_app = getppid();
  char directory[path::kMax];
  if (path::resolve(kDirectory, true, directory) == 0) mkdir(directory, 0755);
  if (path::resolve(kLog, false, g_file) != 0 || path::resolve(kOlder, false, g_older) != 0) return;
  if (path::resolve("/private/var/idroid/services.tsv", false, g_services) != 0) g_services_log = false;
  pthread_t thread;
  if (create_host_thread(&thread, nullptr, record, nullptr) == 0) pthread_detach(thread);
  else logf("ikernel: visionOS's memory is not written down");
}

}  // namespace idroid::vision
