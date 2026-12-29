// SPDX-License-Identifier: GPL-3.0-or-later

// Host test of the rules of services that may be ended while they are idle (kernel/idle_exit.h).
//   scripts/test-host.sh
#include <cstdio>

#include "../../kernel/idle_exit.h"
#include "../../kernel/vision_idle.h"
#include "../../kernel/vision_policy.h"

namespace {

using namespace idroid::idle_exit;

int failures;

void check(bool ok, const char* what) {
  printf("%s %s\n", ok ? "ok" : "FAIL", what);
  if (!ok) ++failures;
}

}  // namespace

int main() {
  {
    const Service all[] = {{1, 1, true, 30, 0, "/a"}, {2, 2, true, 10, 0, "/b"}, {3, 3, true, 20, 0, "/c"}};
    const Service* c[] = {&all[0], &all[1], &all[2]};
    longest_first(c, 3);
    check(c[0]->pid == 2 && c[1]->pid == 3 && c[2]->pid == 1, "the longest idle first");
  }
  {
    const Early e;
    constexpr int64_t s = 1'000'000'000, up = 90 * s;
    const Terms rest = terms(24, 0, 8, e, up), critical = terms(8, 3 * s, 8, e, up);
    check(rest.budget == 2 && rest.idle_ns == 30 * s && rest.stay_ns == 300 * s && terms(25, 0, 8, e, up).budget == 0, "from a little before a warning on, slowly");
    check(terms(16, 0, 8, e, up).budget == 2 && terms(16, 0, 8, e, up).idle_ns == rest.idle_ns && terms(16, 0, 8, e, up).stay_ns == rest.stay_ns,
          "a warning ends nobody sooner");
    check(terms(8, 3 * s - 1, 8, e, up).budget == 2, "nor does critical for less than 3 s");
    check(critical.budget == 8 && critical.idle_ns == 10 * s && critical.stay_ns == 10 * s, "after that more go, and sooner");
    check(terms(24, 0, 8, {0, 2}, up).budget == 0 && terms(8, 3 * s, 8, {0, 2}, up).budget == 8, "only when critical");
    check(terms(24, 0, 0, e, up).budget == 0 && terms(8, 3 * s, 0, e, up).budget == 0, "never");
    const Terms first = terms(24, 0, 8, e, up - 1);
    check(first.start && first.budget == 4 && first.idle_ns == 10 * s && first.stay_ns == rest.stay_ns, "a start goes faster");
    check(!rest.start, "for 90 s");
    check(terms(25, 0, 8, e, 0).budget == 0 && !terms(8, 3 * s, 8, e, 0).start, "only while it is short, and not when critical");
    check(!terms(24, 0, 8, {25, 2, 300, 0}, 0).start && terms(24, 0, 8, {25, 8}, 0).budget == 8, "off, and never slower");
    check(idroid::vision::asked_again_in_a_start("/usr/libexec/dasd") && !idroid::vision::asked_again_in_a_start("/usr/libexec/dasd2") &&
              !idroid::vision::asked_again_in_a_start("/dasd/financed") && !idroid::vision::asked_again_in_a_start(""), "who is asked again");
  }
  {
    check(given_back_kb("1000-2000 ---p 0 0 0 [rollup]\nRss: 99 kB\nPrivate_Dirty:      40 kB\nSwapPss:   7 kB\n",
                        "Name:\tx\nVmPTE:\t     300 kB\n") == 347, "what an end gives back");
    check(given_back_kb("", "") == 0, "unknown is nothing");
  }
  {
    static History h;
    constexpr int64_t s = 1'000'000'000;
    check(h.may_end("/a", 100 * s, 20 * s), "never ended before");
    h.ended("/a", 100 * s);
    check(!h.may_end("/a", 119 * s, 20 * s) && h.may_end("/a", 120 * s, 20 * s) && h.may_end("/b", 101 * s, 20 * s), "20 s for the same program");
    h.came_back("/a", 90 * s);
    check(h.may_end("/a", 120 * s, 20 * s), "another process of before says nothing");
    h.came_back("/a", 219 * s);
    check(!h.may_end("/a", 818 * s, 20 * s) && h.may_end("/a", 819 * s, 20 * s), "back within two minutes: left alone for ten");
    h.ended("/a", 1000 * s);
    h.came_back("/a", 1120 * s);
    check(h.may_end("/a", 1121 * s, 20 * s), "back later than that: like any other");
    h.came_back("/b", 1121 * s);
    check(h.may_end("/b", 1121 * s, 20 * s), "nothing about who was never ended");
    h.ended("/a", 5000 * s);
    check(!h.swap_once("/a", 4999 * s) && !h.swap_once("/b", 6000 * s) && h.swap_once("/a", 5001 * s) && !h.swap_once("/a", 5001 * s) &&
              h.swap_once("/a", 5002 * s) && !h.swap_once("/a", 5001 * s), "each that came back is told once to swap");
    check(h.returned("/a", 5000 * s) && !h.returned("/a", 4999 * s) && !h.returned("/b", 5000 * s), "who came back");
  }
  {
    int p = g_critical_pace;
    check(p == 8, "the usual pace");
    check(parse_pace("0", &p) && p == 0, "off");
    check(parse_pace("16", &p) && p == 16, "another");
    check(!parse_pace("", &p) && !parse_pace("2,16", &p) && !parse_pace("-1", &p) && !parse_pace("65", &p) && p == 16, "none");
    Early e;
    check(parse_early("30", &e) && e.pct == 30 && e.per_second == 2 && parse_early("20,1", &e) && e.per_second == 1, "earlier");
    check(e.stay_s == 300 && parse_early("20,1,30", &e) && e.stay_s == 30, "and how long one stays");
    check(!parse_early("20,1,", &e) && !parse_early("20,1,29", &e) && !parse_early("20,1;40", &e) && !parse_early("20;1", &e) &&
              !parse_early("20,1,40,", &e) && e.stay_s == 30, "nor these");
    check(e.start_s == 90 && parse_early("20,1,30,0", &e) && e.start_s == 0, "and how long a start is");
    check(!parse_early("20,1,30,", &e) && !parse_early("20,1,30,601", &e) && !parse_early("20,1,30;9", &e) && !parse_early("20,1,30,9,", &e), "nor these");
    check(!parse_early("91", &e) && !parse_early("20,0", &e) && !parse_early("20,", &e) && e.pct == 20, "neither");
  }
  {
    using namespace idroid::vision;
    uint32_t p = 0;
    check(parse_policy("pause,swap", &p) && p == (kPolicyPause | kPolicySwap), "iDroid's ways by name");
    check(!parse_policy("idle,", &p) && !parse_policy("idlers", &p) && !parse_policy(",idle", &p) && p == (kPolicyPause | kPolicySwap), "no others");
    check(parse_policy("none", &p) && !p, "none of them");
  }
  printf("idleexittest: %s\n", failures ? "FAILED" : "ok");
  return failures != 0;
}
