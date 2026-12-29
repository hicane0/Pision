// SPDX-License-Identifier: GPL-3.0-or-later
//
// Pision's functions of proc.h that read or change proc.cpp's own table: who may do what (installed_app,
// entitled), services with nothing to do (idle_exit.h) and the memory limits of a process. proc.cpp
// includes this file once, at the end of namespace idroid::proc. It is not compiled by itself: g, Proc,
// Wakes and the kill helpers are proc.cpp's, and no header gives them out.

void wake_watchers(const int32_t* pids, int n) {
  if (!g || n <= 0) return;
  Wakes w;
  {
    shm::Hold h(g->lock);
    for (int i = 0; i < n; ++i)
      if (const Proc* p = by_pid(pids[i])) w.add(*p);
    w.bump();
  }
  w.send();
}

bool installed_app() { return strstr(self().path, kAppsDir) != nullptr; }

bool outside_firmware(const char* path) {
  constexpr char kData[] = "/System/Volumes/Data";
  if (!strncmp(path, kData, sizeof kData - 1)) path += sizeof kData - 1;
  if (strncmp(path, "/private/var/", 13) && strncmp(path, "/var/", 5)) return false;
  // Of the apps there, some are the firmware's: fwprep, which put them there, lists their containers.
  const char* app = strstr(path, kAppsDir);
  if (!app) return true;
  app += sizeof kAppsDir - 1;
  constexpr size_t kUuid = 36;
  if (strnlen(app, kUuid + 1) <= kUuid || app[kUuid] != '/' || memchr(app, '\n', kUuid)) return true;
  char host[path::kMax];
  if (path::resolve("/System/Library/Caches/idroid/firmware-apps", true, host) != 0) return true;
  const int fd = open(host, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return true;
  char list[256 * (kUuid + 1)];
  const ssize_t n = read(fd, list, sizeof list);
  close(fd);
  for (ssize_t at = 0; at + static_cast<ssize_t>(kUuid) < n; at += kUuid + 1)
    if (!memcmp(list + at, app, kUuid) && list[at + kUuid] == '\n') return false;
  return true;
}

bool entitled(std::initializer_list<const char*> keys) {
  if (cred().euid == 0) return true;
  if (outside_firmware(self().path)) return false;
  char value[16];
  for (const char* key : keys)
    if (trap::entitlement(self().path, key, value, sizeof value)) return true;
  return false;
}

bool idle_state(int32_t pid, DirtyState* out) {
  if (!g) return false;
  shm::Hold h(g->lock);
  const Proc* p = by_pid(pid);
  if (!p) return false;
  *out = p->dirty;
  return true;
}

namespace {
// Whether a service has nothing to do, by its own word and RunningBoard's: as is_reapable_idle_exit asks.
bool may_exit(const Proc& p) {
  constexpr uint32_t kBoth = DirtyState::kTracked | DirtyState::kIdleExit;
  return (p.dirty.flags & (kBoth | DirtyState::kLaunching)) == kBoth && !p.dirty.dirty() && p.memstat.in_idle_band() &&
         !p.memstat.has_assertion();
}
}  // namespace

int idle_services(idle_exit::Service* out) {
  if (!g) return 0;
  int n = 0;
  shm::Hold h(g->lock);
  for (const auto& p : g->procs) {
    if (!p.used || p.exited || p.killed || p.host_pid <= 0 || p.pid == 1 || !(p.dirty.flags & DirtyState::kTracked)) continue;
    out[n] = {p.pid, p.host_pid, may_exit(p), p.dirty.clean_at_ns, p.dirty.tracked_at_ns, {}};
    snprintf(out[n].path, sizeof out[n].path, "%s", p.path);
    ++n;
  }
  return n;
}

bool service_awaited(const idle_exit::Service& s) {
  if (!g) return false;
  int task = -1;
  {
    shm::Hold h(g->lock);
    const Proc* p = by_pid(s.pid);
    if (p && !p->exited && p->host_pid == s.host) task = p->task;
  }
  return ipc::task_awaited(task, s.pid);
}

// It looks once more and kills in one hold of the lock, as shed_picked: to take up work a service needs the lock, too.
bool end_idle_service(const idle_exit::Service& s) {
  if (!g) return false;
  shm::Hold h(g->lock);
  Proc* p = by_pid(s.pid);
  if (!p || p->exited || p->host_pid != s.host || p->dirty.clean_at_ns != s.since_ns || !may_exit(*p)) return false;
  const int32_t before = p->killed_by;
  p->killed_by = kKilledForIdleness;  // first, as sigkill_from
  if (::kill(s.host, SIGKILL) == 0) return true;
  p->killed_by = before;
  return false;
}

bool jetsam_ended(int32_t pid, uint32_t* cause) {
  if (!g) return false;
  shm::Hold h(g->lock);
  const Proc* p = by_pid(pid);
  if (!p || p->killed_by >= 0 || !WIFSIGNALED(p->status)) return false;
  if (p->killed_by == kKilledForIdleness) *cause = idle_exit::kReasonIdleExit;
  else *cause = idle_exit::kReasonGeneric;
  return true;
}

// A process's limits, which iDroid keeps in MemoryStatus and only gives back. -1: the system's own, 0: none, else MiB.
bool get_memlimits(int32_t pid, SpawnLimits* out) {
  if (!g) return false;
  shm::Hold h(g->lock);
  const Proc* p = by_pid(pid);
  if (!p || p->exited) return false;
  const bool set = p->memstat.state & MemoryStatus::kMemlimitSet;
  *out = set ? SpawnLimits{p->memstat.memlimit_active, p->memstat.memlimit_inactive} : SpawnLimits{-1, -1};
  return true;
}

// The commands about limits that iDroid's memorystatus_control does not know, and the longer layout of the one it does
// (visionOS's libsystem_kernel and RunningBoard use them). They are answered as XNU does (bsd/kern/kern_memorystatus.c;
// layouts: bsd/sys/kern_memorystatus.h): for root or the entitlement only (EPERM), then EINVAL for no pid, no buffer or a
// wrong size, ESRCH for no such process. The attributes are 0, not fatal, as nothing here ends a process for passing
// its limit. False: iDroid's to answer.
bool memlimit_control(uint32_t cmd, int32_t pid, uint32_t flags, uint64_t buffer, uint64_t size, trap::Sys* out) {
  using namespace memorystatus;
  constexpr uint32_t kSet = MemoryStatus::kCmdSetMemlimitProperties;
  if (cmd != kCmdSetHighWaterMark && cmd != kCmdGetMemlimitProperties && cmd != kCmdGetMemlimitExcess &&
      cmd != kCmdConvertMemlimitMb && !(cmd == kSet && size == sizeof(MemlimitProperties2)))
    return false;
  auto answer = [out](int error) {
    *out = error ? trap::Sys::fail(error) : trap::Sys::ok(0);
    return true;
  };
  if (!entitled({"com.apple.private.memorystatus"})) return answer(d::EPERM_);
  const int32_t def_mb = static_cast<int32_t>(mig::task_limit_bytes() >> 20);
  const int32_t mem_mb = static_cast<int32_t>(mig::memsize_bytes() >> 20);
  if (cmd == kCmdSetHighWaterMark || cmd == kSet) {
    MemlimitProperties2 want{};
    if (cmd == kSet) {
      if (pid <= 0 || !buffer) return answer(d::EINVAL_);
      if (!trap::copy_in(&want, buffer, sizeof want)) return answer(d::EFAULT_);
    } else {
      if (pid <= 0 || buffer || size) return answer(d::EINVAL_);
      want.active_mb = want.inactive_mb = static_cast<int32_t>(flags);
    }
    if (want.active_mb < -1 || want.inactive_mb < -1) return answer(d::EINVAL_);
    shm::Hold h(g->lock);
    Proc* p = by_pid(pid);
    if (!p || p->exited) return answer(d::ESRCH_);
    if (pid == 1) return answer(d::EPERM_);
    p->memstat.memlimit_active = want.active_mb;
    p->memstat.memlimit_inactive = want.inactive_mb;
    p->memstat.state |= MemoryStatus::kMemlimitSet;
    return answer(0);
  }
  if (cmd == kCmdConvertMemlimitMb) {
    const int32_t mb = static_cast<int32_t>(flags);
    SpawnLimits has;
    if (pid <= 0 || buffer || size || mb < -1) return answer(d::EINVAL_);
    if (!get_memlimits(pid, &has)) return answer(d::ESRCH_);
    *out = trap::Sys::ok(static_cast<uint64_t>(resolve_mb(mb, def_mb, mem_mb)));
    return true;
  }
  const bool excess = cmd == kCmdGetMemlimitExcess;
  if (pid == 0 || !buffer ||
      (excess ? size != 8 || flags != 0 : size != sizeof(MemlimitProperties2) && size != sizeof(MemlimitProperties2) - 8))
    return answer(d::EINVAL_);
  const int32_t host = pid == self_pid() ? 0 : pid > 0 ? host_pid_of(pid) : -1;
  SpawnLimits has;
  if (host < 0 || !get_memlimits(pid, &has)) return answer(d::ESRCH_);
  const MemlimitProperties2 now{resolve_mb(has.active_mb, def_mb, mem_mb), 0, resolve_mb(has.inactive_mb, def_mb, mem_mb), 0, 0, 0};
  if (!excess) return answer(trap::copy_out(buffer, &now, size) ? 0 : d::EFAULT_);
  const uint64_t limit = static_cast<uint64_t>(now.inactive_mb) << 20, used = mig::task_footprint_bytes(host);
  const uint64_t over = used > limit ? used - limit : 0;
  return answer(trap::copy_out(buffer, &over, sizeof over) ? 0 : d::EFAULT_);
}

uint32_t self_exec_gen() { return g_exec_gen.load(std::memory_order_relaxed); }

uint64_t update_footprint_peak(int32_t pid, uint64_t fp) {
  if (!g || pid <= 0) return fp;
  shm::Hold h(g->lock);
  Proc* p = by_pid(pid);
  if (!p || p->exited) return fp;
  uint64_t prev = p->footprint_peak.load(std::memory_order_relaxed);
  while (fp > prev && !p->footprint_peak.compare_exchange_weak(prev, fp, std::memory_order_relaxed)) {}
  return prev > fp ? prev : fp;
}
