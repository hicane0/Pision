// SPDX-License-Identifier: GPL-3.0-or-later
//
// TEMPORARY (Pision), for test packages, out again before the merge into dev: names every call to the
// GPU's host that is not answered within a second. gpu.cpp includes this file once, before exchange().
// A build with PISION_RELEASE has none of it.
//
// A line comes while the call still waits, after 1, 10 and 60 s, so that one which never returns is
// named too, and one when it ends. It says what the call is, what it waits for, whether iDroid 0.13.0
// had it on the shared lane, how many calls that lane answered meanwhile and how many wait for it. A call that had to wait while others got through is one the lane would have held them up for.
//
// Left out: WaitCompletions and the waits for events, which wait as long as there is nothing to say.

namespace waits {

#ifndef PISION_RELEASE

constexpr uint32_t kLinesMax = 200;  // of one process
std::atomic<uint32_t> g_lines{0}, g_lane_answers{0}, g_before_lane{0};

uint64_t now_ms() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC_COARSE, &t);  // read in a spin: without a system call
  return static_cast<uint64_t>(t.tv_sec) * 1000 + static_cast<uint64_t>(t.tv_nsec) / 1000000;
}

const char* kind_of(gpulink::Op op, uint32_t selector, uint32_t type) {
  if (op == gpulink::kEventExport) return "EventExport";
  if (op == gpulink::kEventImport) return "EventImport";
  if (op != gpulink::kMethod) return "another operation";
  switch (selector) {
    case kRgfxSelDoorbell: return "Doorbell";
    case kRgfxSelFeatures: return "Features";
    case kRgfxSelSubmitBatch: return "SubmitBatch";
    case kRgfxSelTakeAnswers: return "TakeAnswers";
    case kRgfxSelSurfaceBlockRelease: return "SurfaceBlockRelease";
    case kRgfxSelSurfaceRetire: return "SurfaceRetire";
    case kRgfxSelPoolTake: return "PoolTake";
    case kRgfxSelPoolGive: return "PoolGive";
    case kRgfxSelSharedTextureExport: return "SharedTextureExport";
    case kRgfxSelSharedTextureImport: return "SharedTextureImport";
    case kRgfxSelOpenContext: return "OpenContext";
    case kRgfxSelAlloc: return "Alloc";
    case kRgfxSelFree: return "Free";
    case kRgfxSelQueueCreate: return "QueueCreate";
    case kRgfxSelQueueDestroy: return "QueueDestroy";
    case kRgfxSelSurfaceBlock: return "SurfaceBlock";
    case kRgfxSelDeviceInfo: return "DeviceInfo";
    default: break;
  }
  if (selector != kRgfxSelSubmit) return "a call";
  switch (type) {
    case kRgfxCmdObjectDestroy: return "Submit: object destroy";
    case kRgfxCmdBufferAtOffset: return "Submit: buffer at offset";
    case kRgfxCmdTextureFromBuffer: return "Submit: texture from buffer";
    case kRgfxCmdTextureFromIOSurface: return "Submit: texture from IOSurface";
    case kRgfxCmdLibraryCreate: return "Submit: library";
    case kRgfxCmdRenderPipelineCreate: return "Submit: render pipeline";
    case kRgfxCmdComputePipelineCreate: return "Submit: compute pipeline";
    case kRgfxCmdLibraryFromRegion: return "Submit: library from region";
    case kRgfxCmdLibraryLookup: return "Submit: library lookup";
    case kRgfxCmdArgumentLayout: return "Submit: argument layout";
    case kRgfxCmdLinearTextureFromBuffer: return "Submit: linear texture from buffer";
    case kRgfxCmdIcbWrite: return "Submit: ICB write";
    case kRgfxCmdIcbSlots: return "Submit: ICB slots";
    case kRgfxCmdMeshRenderPipelineCreate: return "Submit: mesh render pipeline";
    case kRgfxCmdFunctionHandleCreate: return "Submit: function handle";
    case kRgfxCmdFunctionTableCreate: return "Submit: function table";
    case kRgfxCmdDynamicLibraryCreate: return "Submit: dynamic library";
    case kRgfxCmdIcbSlotsInPages: return "Submit: ICB slots in pages";
    case kRgfxCmdHeapOverPool: return "Submit: heap over pool";
    case kRgfxCmdTileRenderPipelineCreate: return "Submit: tile render pipeline";
    case kRgfxCmdRenderFunctionHandleCreate: return "Submit: render function handle";
    default: return "Submit";
  }
}

class Call;
thread_local Call* t_call = nullptr;

// One call of host_method(), from before it takes a connection until it ends.
class Call {
 public:
  Call(gpulink::Op op, uint32_t selector, const std::string& struct_in, bool pooled, bool once_on_lane)
      : op_(op), selector_(selector), pooled_(pooled), once_on_lane_(once_on_lane),
        named_(selector != kRgfxSelWaitCompletions || op != gpulink::kMethod), start_(now_ms()),
        lane_answers_(g_lane_answers.load(std::memory_order_relaxed)) {
    if (selector == kRgfxSelSubmit && struct_in.size() >= sizeof type_)
      memcpy(&type_, struct_in.data(), sizeof type_);
    if (!pooled_) g_before_lane.fetch_add(1, std::memory_order_relaxed);
    if (named_) t_call = this;
  }
  Call(const Call&) = delete;
  Call& operator=(const Call&) = delete;
  ~Call() {
    if (!pooled_) {
      if (!on_lane_) g_before_lane.fetch_sub(1, std::memory_order_relaxed);
      else g_lane_answers.fetch_add(1, std::memory_order_relaxed);
    }
    if (!named_) return;
    t_call = nullptr;
    if (now_ms() - start_ >= kSteps[0]) say(true);
  }
  // The calls before it on the lane have ended: it is this one's now.
  void has_lane() {
    on_lane_ = true;
    g_before_lane.fetch_sub(1, std::memory_order_relaxed);
    from_ = now_ms();  // it could write nothing until now, and its answer has only now been asked for
    waits_for("its answer");
  }
  void waits_for(const char* what) { what_ = what; }
  // Milliseconds until the next line of the wait it is in; -1: there will be none.
  int next() const {
    if (step_ == std::size(kSteps)) return -1;
    const uint64_t waited = now_ms() - from_;
    // The coarse clock can be a tick behind.
    return waited >= kSteps[step_] ? 0 : static_cast<int>(kSteps[step_] - waited) + 1;
  }
  void look() {
    if (next() != 0) return;
    say(false);
    const uint64_t waited = now_ms() - from_;
    while (step_ < std::size(kSteps) && waited >= kSteps[step_]) ++step_;
  }

 private:
  static constexpr uint64_t kSteps[] = {1000, 10000, 60000};

  void say(bool ended) const {
    const uint32_t line = g_lines.fetch_add(1, std::memory_order_relaxed);
    if (line > kLinesMax) return;
    const char* base = strrchr(g_exe_path, '/');
    base = base ? base + 1 : g_exe_path;
    if (line == kLinesMax) {
      logf("gpu wait: %s: no more lines from this process", base);
      return;
    }
    const uint64_t waited = now_ms() - start_;
    char before[48] = "";
    if (from_ - start_ >= 100)
      snprintf(before, sizeof before, ", %.1f s of it before the lane", static_cast<double>(from_ - start_) / 1e3);
    logf("gpu wait: %s, pid %d: %s (%#x %u) %s %.1f s%s%s, %s; 0.13.0 had it on %s; meanwhile the lane "
         "answered %u, %u wait for it now",
         base, static_cast<int>(getpid()), kind_of(op_, selector_, type_), selector_, type_,
         ended ? "ended after" : "waits", static_cast<double>(waited) / 1e3, ended ? "" : " for ",
         ended ? before : what_, pooled_ ? "own connection" : "on the lane",
         pooled_ && !once_on_lane_ ? "its own" : "the lane",
         g_lane_answers.load(std::memory_order_relaxed) - lane_answers_,
         g_before_lane.load(std::memory_order_relaxed));
  }

  const gpulink::Op op_;
  const uint32_t selector_;
  uint32_t type_ = 0;
  const bool pooled_, once_on_lane_, named_;
  bool on_lane_ = false;
  const uint64_t start_;
  uint64_t from_ = start_;
  const uint32_t lane_answers_;
  size_t step_ = 0;
  const char* what_ = "the lane";
};

// For exchange(): until the answer can be read; the lines come meanwhile. False: the thread ends.
bool readable(int fd) {
  while (t_call) {
    const int timeout = t_call->next();
    if (timeout < 0) return true;  // no line left to write: the caller's own wait
    pollfd p{fd, POLLIN, 0};
    const int n = poll(&p, 1, timeout);
    if (n > 0) return true;
    if (n < 0 && (errno != EINTR || thread_ending())) return errno != EINTR;
    if (n == 0) t_call->look();
  }
  return true;
}

// For shm_rpc_exchange(), which asks this between its waits of 50 ms.
bool stopping() {
  if (t_call) t_call->look();
  return thread_ending();
}

// After a fork the other threads' calls are not in the child.
void reset() {
  t_call = nullptr;
  g_lines = g_before_lane = 0;
}

#else

struct Call {
  Call(gpulink::Op, uint32_t, const std::string&, bool, bool) {}
  void has_lane() {}
  void waits_for(const char*) {}
};
constexpr bool readable(int) { return true; }
inline bool stopping() { return thread_ending(); }
inline void reset() {}

#endif

}  // namespace waits
