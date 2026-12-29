// SPDX-License-Identifier: GPL-3.0-or-later
//
// Pision's part of gpu.cpp: the token of a shared texture, the GPU's events for one who watches them
// (event_watch.h), and the purge of a surface's memory. gpu.cpp includes this file once, inside namespace
// idroid::gpu and before method(). It is not compiled by itself: it uses the connections to the GPU's host
// that gpu.cpp keeps to itself.

namespace {

constexpr int32_t kIOReturnTimeout = static_cast<int32_t>(0xE00002D6);

// Shared textures' Export (ctx, id, token) and Import (ctx, id, resource id, token): the token
// an IOSurfaceID the caller must hold.
constexpr uint32_t kRgfxSelSharedTextureExport = 23;
constexpr uint32_t kRgfxSelSharedTextureImport = 24;

// The token of a shared texture's export, held until the host answered.
struct ExportToken {
  shm::QuiesceGuard quiesce;
  const uint32_t id;
  const bool held;
  explicit ExportToken(uint32_t token) : id(token), held(iosurface::token_for_export(token)) {}
  ~ExportToken() {
    if (held) iosurface::unhold(id);
  }
};

// method()'s look at the token of an export or an import; false where the caller may not name it. (Always
// inline: so the compiler makes of it what it made of these lines in method().)
[[gnu::always_inline]] inline bool shared_texture_token(const uint32_t& selector, const std::span<const uint64_t>& in,
                                                        std::optional<ExportToken>& exported) {
  // The token is the capability (the Mac kext looks it up in the caller's task): a surface
  // this process does not hold names nothing it may export or open.
  if ((selector == kRgfxSelSharedTextureExport && in.size() == 3) ||
      (selector == kRgfxSelSharedTextureImport && in.size() == 4)) {
    const uint64_t token = in[in.size() - 1];
    if (token > UINT32_MAX) return false;
    const uint32_t id = static_cast<uint32_t>(token);
    if (selector == kRgfxSelSharedTextureExport) exported.emplace(id);
    if (exported ? !exported->held : !iosurface::held_here(id)) return false;
  }
  return true;
}

}  // namespace

bool event_wait_for(uint64_t name, uint64_t value, uint32_t timeout_ms, uint64_t* now, int kick) {
  uint64_t seen = 0;
  const int32_t r = any_call(gpulink::kEventWait, {name, value, timeout_ms}, &seen, kick);
  *now = r == 0 || r == kIOReturnTimeout ? seen : 0;
  return r == 0;
}

Waited event_wait_any(std::span<const gpulink::EventAsk> asks, uint32_t timeout_ms, std::span<uint64_t> now,
                      int kick) {
  if (g_host.empty() || asks.size() > gpulink::kEventAsksMax || now.size() != asks.size()) return Waited::kNoHost;
  const int fd = take_plain(kick >= 0);
  if (fd < 0) return Waited::kNoHost;
  gpulink::Request rq{};
  rq.magic = gpulink::kMagic;
  rq.op = gpulink::kEventWaitAny;
  rq.scalars_in = 1;
  rq.in[0] = timeout_ms;
  rq.struct_in_size = static_cast<uint32_t>(asks.size_bytes());
  rq.struct_out_max = now.size_bytes();
  gpulink::Reply rp{};
  std::vector<uint8_t> bytes;
  const bool answered = exchange(fd, rq, asks.data(), rp, bytes, nullptr, nullptr, false, kick);
  give_plain(fd, answered);
  if (!answered) {
    pollfd p{kick, POLLIN, 0};
    return poll(&p, 1, 0) > 0 ? Waited::kKicked : Waited::kNoHost;
  }
  if (rp.result == kIOReturnUnsupported) return Waited::kUnsupported;
  if ((rp.result && rp.result != kIOReturnTimeout) || bytes.size() != now.size_bytes()) return Waited::kNoHost;
  if (!bytes.empty()) memcpy(now.data(), bytes.data(), bytes.size());
  return Waited::kAnswered;
}

void event_signal_for(uint64_t name, uint64_t value) { any_call(gpulink::kEventSignal, {name, value}); }

bool surface_purge(uint32_t id, uint64_t at, uint64_t length, Purged* out) {
  const int fd = g_host.empty() ? -1 : take_plain();
  if (fd < 0) return false;
  gpulink::Request rq{};
  rq.magic = gpulink::kMagic;
  rq.op = gpulink::kSurfacePurge;
  rq.scalars_in = rq.scalars_out = 3;
  rq.in[0] = id, rq.in[1] = at, rq.in[2] = length;
  gpulink::Reply rp{};
  std::vector<uint8_t> bytes;
  const bool ok = exchange(fd, rq, nullptr, rp, bytes);
  give_plain(fd, ok);
  if (!ok || rp.result || rp.scalars_out != 3) return false;
  *out = {rp.out[0], rp.out[1], rp.out[2]};
  return true;
}

void texture_unname(uint32_t id) { any_call(gpulink::kTextureUnname, {id}); }
