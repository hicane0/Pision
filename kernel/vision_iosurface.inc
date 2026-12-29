// SPDX-License-Identifier: GPL-3.0-or-later
//
// Pision's part of iosurface.cpp: surfaces whose memory may be taken (purgeable.h), IOSurface's shared
// events as the GPU's (event_watch.h), the creation properties Metal looks for, and the token surface of an
// exported texture. iosurface.cpp includes this file once, inside namespace idroid::iosurface and before
// method(). It is not compiled by itself: it uses the table of surfaces that iosurface.cpp keeps to itself.

namespace {

// ---- Purgeable (Pision) --------------------------------------------------------------------------
// purgeable.h has the states. The contents go with no lock held, so the surface is claimed for it (as
// for its retirement) and holds a reference: nobody else empties it, its slot and pages stay its own,
// and a change of its state waits until it is known whether they went.

struct Claim {
  uint32_t id;
  bool in_ram;
  uint64_t ram_at, len;
};

bool thread_gone(uint64_t who) {
  return syscall(SYS_tgkill, who >> 32, static_cast<uint32_t>(who), 0) != 0 && errno == ESRCH;
}

Claim claim(Surface& s) {  // g->lock held
  s.emptier = (static_cast<uint64_t>(getpid()) << 32) | static_cast<uint32_t>(gettid());
  ++s.refs;
  count_holder(s, 1);
  return {s.id, s.in_ram, s.ram_at, s.ram_len};
}

// Throws the claimed surface's contents away and ends the claim. False, with nothing done, where the GPU
// works on it now.
bool empty(const Claim& c, gpu::Purged* back) {
  bool done = false;
  if (c.in_ram) {
    done = gpu::surface_purge(c.id, c.ram_at + kStatePage, c.len - kStatePage, back);
  } else {
    char f[path::kMax + 64];
    file_of(c.id, f, sizeof f);
    const int fd = open(f, O_RDWR | O_CLOEXEC);
    struct stat before = {}, after = {};
    done = fd >= 0 && fstat(fd, &before) == 0 &&
           fallocate(fd, FALLOC_FL_PUNCH_HOLE | FALLOC_FL_KEEP_SIZE, static_cast<off_t>(kStatePage),
                     static_cast<off_t>(c.len - kStatePage)) == 0;
    if (done && fstat(fd, &after) == 0 && before.st_blocks > after.st_blocks)
      back->pages = static_cast<uint64_t>(before.st_blocks - after.st_blocks) * 512;
    if (fd >= 0) close(fd);
  }
  {
    shm::Hold h(g->lock);
    if (Surface* s = find(c.id)) {
      s->emptier = 0;
      if (done) s->purge.now = purgeable::kEmpty;
    }
  }
  drop_global(c.id, true);
  return done;
}

uint64_t now_ns() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return static_cast<uint64_t>(t.tv_sec) * 1'000'000'000 + static_cast<uint64_t>(t.tv_nsec);
}

int32_t set_purgeable(uint32_t id, uint64_t asked, uint64_t* old) {
  if (!purgeable::valid(asked)) return kIOReturnBadArgument;
  shm::QuiesceGuard quiesce;
  for (;;) {
    bool empties = false;
    Claim c;
    {
      shm::Hold h(g->lock);
      Surface* s = find(id);
      if (!s) return kIOReturnBadArgument;
      if ((asked & 3) == purgeable::kKeepCurrent || !s->emptier || thread_gone(s->emptier)) {
        *old = purgeable::change(s->purge, asked, now_ns(), &empties);
        if (!empties) return 0;
        c = claim(*s);
      }
    }
    if (empties) {
      // (Where the GPU works on it, its memory stays, and what it holds is still nobody's promise.)
      gpu::Purged back = {};
      empty(c, &back);
      return 0;
    }
    usleep(200);
  }
}

// Method 20 of the root: set the purgeable state(id, state) -> the state before. (This and the three
// below are cases of method() and trap(): always inline, so the compiler makes of them what it made of
// their lines there.)
[[gnu::always_inline]] inline int32_t purgeable_method(const std::vector<uint64_t>& in, std::vector<uint64_t>& out) {
  if (in.size() < 2) return kIOReturnBadArgument;
  uint64_t old = 0;
  const int32_t r = set_purgeable(static_cast<uint32_t>(in[0]), in[1], &old);
  if (!r) out.assign(1, old);
  return r;
}

}  // namespace

// IOSurface.framework's IOSurfaceSharedEvent (as its -initWithOptions:, -initWithMachPort:,
// -setSignaledValue: and -waitUntilSignaledValue:timeoutMS: call the root): method 36 makes one
// (options) -> its port and the address of its value; method 38 opens the one a port names
// (port) -> one word, the address of its value in the caller, its trace id and its flags (bit
// 0: it may roll back); trap 6 waits for a value (port, value, timeout ms) and trap 7 sets it
// (port, value). The framework reads signaledValue from that address itself. CompositorServices
// carries a swapchain's Metal shared events this way, and those are the GPU's ('RGSE' ports,
// kernel/gpu.h): a port of theirs opens here, its value the host's. As XNU's page does, the
// page follows the event as the GPU moves it (kernel/event_watch.h), besides the open, a wait or a
// set storing what it saw. A compositor that polls signaledValue (visionOS's wakeboardd takes a
// client's frame only once its render event is past the frame's value) otherwise never sees a
// frame finish.
uint64_t gpu_event_of(uint64_t port) {
  uint64_t data = 0;
  if (ipc::kobject_of(static_cast<uint32_t>(port), &data) != mig::Kobj::kIoConnect || !(data & gpu::kEventPortTag))
    return 0;
  return data & ~gpu::kEventPortTag;
}

namespace {

constexpr int32_t kIOReturnTimeout = static_cast<int32_t>(0xe00002d6);

// Method 38: open a shared event(port) -> one word, its value's address, its trace id, its flags.
[[gnu::always_inline]] inline int32_t shared_event_method(const std::vector<uint64_t>& in, std::vector<uint64_t>& out) {
  if (in.size() != 1) return kIOReturnBadArgument;
  const uint64_t name = gpu_event_of(in[0]);
  if (!name) {
    ILOG(kMissing, "IOSurface shared event: port %#llx is no GPU event's", (unsigned long long)in[0]);
    return kIOReturnBadArgument;
  }
  std::atomic<uint64_t>* v = eventwatch::open(static_cast<uint32_t>(in[0]), name);
  if (!v) return kIOReturnNoMemory;
  uint64_t now = 0;
  gpu::event_wait_for(name, 0, 0, &now);
  eventwatch::seen(name, now);
  out.assign(4, 0);
  out[1] = reinterpret_cast<uint64_t>(v);
  out[2] = name;
  return 0;
}

// Trap 6: wait for a shared event(port, value, timeout ms).
[[gnu::always_inline]] inline uint64_t shared_event_wait(const uint64_t* p) {
  const uint64_t name = gpu_event_of(p[0]);
  if (!name) return static_cast<uint32_t>(kIOReturnBadArgument);
  uint64_t now = 0;
  const bool reached = gpu::event_wait_for(name, p[1], static_cast<uint32_t>(std::min<uint64_t>(p[2], UINT32_MAX)), &now);
  eventwatch::seen(name, now);
  return reached ? 0 : static_cast<uint32_t>(kIOReturnTimeout);
}

// Trap 7: set a shared event(port, value).
[[gnu::always_inline]] inline uint64_t shared_event_set(const uint64_t* p) {
  const uint64_t name = gpu_event_of(p[0]);
  if (!name) return static_cast<uint32_t>(kIOReturnBadArgument);
  gpu::event_signal_for(name, p[1]);
  eventwatch::seen(name, p[1]);
  return 0;
}

}  // namespace

// XNU's IOSurface keeps a surface's creation dictionary as its value "CreationProperties"
// (kIOSurfaceCreationProperties; measured: IOSurfaceCopyValue and IOSurfaceCopyAllValues on
// macOS 27.2). Metal finds the device of a shared texture's handle there, under the key
// kMetalRegistryID that the driver put in the token surface's creation properties
// (-[MTLSharedTextureHandle initWithIOSurface:label:] and -initWithCoder: answer nil without
// it). Kept here only for a dictionary that names that key: a value is a file of its own, which
// every other surface's creation would then write for no reader.
void keep_creation_properties(uint32_t id, const std::string& serialized) {
  if (serialized.find("kMetalRegistryID") == std::string::npos) return;
  const auto* buf = reinterpret_cast<const uint8_t*>(serialized.data());
  uint32_t magic = 0;
  if (serialized.size() < 8 || (memcpy(&magic, buf, 4), magic != 0x000000d3u && magic != 0x000000d4u)) return;
  size_t off = 4;
  OssDecode state;
  OssVal root;
  bool end = false;
  if (!oss_decode_one(buf, serialized.size(), off, 0, state, root, &end) || root.type != 1) return;
  std::vector<KvEntry> updates;
  updates.push_back({"CreationProperties", oss_serialize_standalone(root)});
  uint32_t seed = 0;
  if (merge_values(id, updates, &seed))
    logf("ikernel: IOSurface %u: its creation properties were not kept", id);
}

void empty_volatile(uint64_t need) {
  if (!g) return;
  shm::QuiesceGuard quiesce;
  gpu::Purged all = {};
  uint64_t after = 0;
  int emptied = 0, busy = 0;
  while (all.pages + all.images < need) {
    Claim c;
    {
      shm::Hold h(g->lock);
      Surface* oldest = nullptr;
      for (auto& s : g->s)
        if (s.used && s.purge.now == purgeable::kVolatile && s.purge.since > after && !retiring(s) &&
            (!s.emptier || thread_gone(s.emptier)) && (!oldest || s.purge.since < oldest->purge.since))
          oldest = &s;
      if (!oldest) break;
      after = oldest->purge.since;
      c = claim(*oldest);
    }
    gpu::Purged back = {};
    if (!empty(c, &back)) {
      ++busy;
      continue;
    }
    ++emptied;
    all.pages += back.pages, all.images += back.images, all.held += back.held;
  }
  if (emptied || busy)
    logf("ikernel: memory: %d volatile surfaces emptied, %llu KiB of their pages and %llu KiB of the GPU's images; "
         "the GPU holds %llu KiB of them still; %d busy",
         emptied, (unsigned long long)(all.pages >> 10), (unsigned long long)(all.images >> 10),
         (unsigned long long)(all.held >> 10), busy);
}

bool held_here(uint32_t id) {
  Local l;
  return local(id, &l);
}

bool token_for_export(uint32_t id) {
  std::lock_guard<std::mutex> hold(g_local_lock);
  for (auto& l : g_local) {
    if (l.id != id || l.refs <= 0) continue;
    {
      shm::Hold h(g->lock);
      Surface* s = find(id);
      if (!s) return false;
      ++s->refs;
      count_holder(*s, 1);
      s->names_texture = true;
    }
    ++l.refs;
    return true;
  }
  return false;
}
