# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise gpu-host's real surface_purge: when it empties a surface, in which order, and what it leaves."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SOURCE = (ROOT / 'gpu/host/gpu-host.cpp').read_text()


def method(source):
    start = source.index('  int32_t surface_purge(')
    opening = source.index('{', start)
    depth, end = 1, opening + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end]


PREAMBLE = r"""
#include <cassert>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>
#include <vector>
#include "gpu/host/surface_writes.hpp"
using idroid::SurfaceWrites;
#define VERBOSE(...) ((void)0)
constexpr int32_t kIOReturnSuccess = 0, kIOReturnBadArgument = 1, kIOReturnBusy = 2;
constexpr uint64_t kPage = 16384, kSurfaceGenAt = 16;
constexpr int RVG_OK = 0;
struct SurfaceBlock {
  uint64_t offset = 0, ram_offset = 0, length = 0, cpu_gen = 0;
  bool making = false, releasing = false, syncing = false, written = false;
  SurfaceWrites::List writes;
};
struct Host;
Host* at;
int rvg_graphics_device_purge_surface(void*, uint64_t offset, uint64_t* bytes, uint64_t* held, const char** why);
uint64_t surface_ram_empty(int, uint64_t from, uint64_t length);
struct Host {
  bool surfaces_in_place_ = true;
  uint64_t ram_size_ = 64 * kPage;
  int ram_fd_ = 3;
  void* device_ = nullptr;
  uint8_t* region_ = nullptr;
  std::mutex surface_lock_, lock_;
  std::condition_variable surface_changed_;
  std::map<uint32_t, SurfaceBlock> surfaces_;
  SurfaceWrites surface_writes_;
  bool runs = false;
  const char* refuses = nullptr;
  std::string did;
  void store64(uint8_t*, uint64_t gen) { did += " gen" + std::to_string(gen); }
  bool still_runs(uint64_t, uint64_t) { return runs; }
"""
TESTS = r"""
};
int rvg_graphics_device_purge_surface(void*, uint64_t, uint64_t* bytes, uint64_t* held, const char** why) {
  assert(at->surfaces_.at(1).syncing && "a lock waits while the device forgets");
  assert(at->surface_lock_.try_lock());
  at->surface_lock_.unlock();
  at->did += " device";
  *why = at->refuses;
  if (!*why) *bytes = 7, *held = 9;
  return RVG_OK;
}
uint64_t surface_ram_empty(int, uint64_t from, uint64_t length) {
  at->did += " pages" + std::to_string(from / kPage) + "+" + std::to_string(length / kPage);
  return length;
}
int main() {
  auto open = [](Host& h) -> SurfaceBlock& {
    at = &h;
    SurfaceBlock& b = h.surfaces_[1];
    b.ram_offset = 2 * kPage, b.length = 4 * kPage, b.cpu_gen = 5, b.written = true;
    h.surface_writes_.add(b.writes, 8, 3);
    return b;
  };
  {
    Host h;
    SurfaceBlock& b = open(h);
    uint64_t out[3] = {};
    assert(h.surface_purge(1, 2 * kPage, 4 * kPage, out) == kIOReturnSuccess);
    assert(h.did == " device pages2+4 gen6" && "the device forgets, the pages go, then the generation moves");
    assert(out[0] == 4 * kPage && out[1] == 7 && out[2] == 9);
    assert(!b.written && b.writes.empty() && !b.syncing && "no copy lands on the pages after it");
  }
  for (int busy = 0; busy < 4; ++busy) {
    Host h;
    SurfaceBlock& b = open(h);
    (busy == 0 ? b.making : busy == 1 ? b.releasing : busy == 2 ? b.syncing : h.runs) = true;
    uint64_t out[3] = {};
    const int32_t r = h.surface_purge(1, 2 * kPage, 4 * kPage, out);
    assert(r == kIOReturnBusy && h.did.empty() && "a surface in use is left alone");
    assert(b.written && b.writes.size() == 1);
  }
  {
    Host h;
    SurfaceBlock& b = open(h);
    h.refuses = "busy";
    uint64_t out[3] = {};
    assert(h.surface_purge(1, 2 * kPage, 4 * kPage, out) == kIOReturnBusy);
    assert(h.did == " device" && b.written && b.cpu_gen == 5 && !b.syncing && "refused, it keeps its picture");
  }
  Host h;
  at = &h;
  uint64_t out[3] = {};
  assert(h.surface_purge(2, 0, kPage, out) == kIOReturnSuccess && h.did == " pages0+1" && "one the GPU never had");
  h.did.clear();
  assert(h.surface_purge(2, 1, kPage, out) == kIOReturnBadArgument);
  assert(h.surface_purge(2, 64 * kPage, kPage, out) == kIOReturnBadArgument);
  assert(h.surface_purge(2, kPage, 64 * kPage, out) == kIOReturnBadArgument && h.did.empty());
  open(h);
  assert(h.surface_purge(1, 3 * kPage, 4 * kPage, out) == kIOReturnBadArgument && "not another surface's pages");
}
"""


class SurfacePurge(unittest.TestCase):
    def run_harness(self, source):
        return self.compile_and_run(PREAMBLE + method(source) + TESTS)

    def compile_and_run(self, code):
        with tempfile.TemporaryDirectory() as temporary:
            binary = str(Path(temporary) / 'surface-purge')
            subprocess.run([os.environ.get('CXX', 'c++'), '-x', 'c++', '-std=c++20', '-O1', '-UNDEBUG', '-pthread',
                            '-Wall', '-Wextra', '-Werror', '-I', str(ROOT), '-', '-o', binary],
                           input=code, text=True, check=True, timeout=60)
            return subprocess.run([binary], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=10)

    def test_dump_can_run_during_purge(self):
        # Keep the real lock scopes. A purge with the surface lock held must be
        # able to take the queue lock at either of the dump's other snapshots.
        start = SOURCE.index('  void dump() {')
        stop = SOURCE.index('    for (auto& [id, c] : clients_)', start)
        dump = SOURCE[start:stop].replace('std::mutex', 'Lock')
        dump = dump.replace('for (const auto&', 'for ([[maybe_unused]] const auto&')
        dump = dump.replace('uint64_t total_pool', '[[maybe_unused]] uint64_t total_pool')
        result = self.compile_and_run(r"""
#include <cassert>
#include <map>
#include <mutex>
#define say(...) ((void)0)
struct Lock {
  bool held = false;
  Lock* queue = nullptr;
  void lock() { assert(!held && (!queue || !queue->held)); held = true; }
  void unlock() { held = false; }
};
struct Host {
  Lock lock_, present_lock_{false, &lock_}, surface_lock_{false, &lock_};
  struct Event { int exported, display_obj; };
  std::map<int, Event> events_;
  std::map<int,int> waiters_, presents_, surfaces_;
  struct Piece { unsigned long length; };
  Lock pool_lock_{false, &lock_};
  std::map<int, Piece> pool_pieces_;
""" + dump + r"""
    assert(lock_.held && "the client list is still protected");
  }
};
int main() { Host().dump(); }
""")
        self.assertEqual(result.returncode, 0, result.stdout)

    def test_a_surface_is_emptied_whole_or_left_alone(self):
        result = self.run_harness(SOURCE)
        self.assertEqual(result.returncode, 0, result.stdout)

    def test_a_running_writer_not_looked_at_is_detected(self):
        look = 'if (still_runs(queue, seqno)) return kIOReturnBusy;'
        self.assertEqual(SOURCE.count(look), 1)
        result = self.run_harness(SOURCE.replace(look, '(void)queue, (void)seqno;'))
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('a surface in use is left alone', result.stdout)


if __name__ == '__main__':
    unittest.main()
