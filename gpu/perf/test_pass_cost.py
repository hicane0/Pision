# SPDX-License-Identifier: GPL-3.0-or-later

import subprocess
import sys
import unittest
from pathlib import Path

from pass_cost import read

MAIN = ("R2016x1712x2s4/0#9,BGRA8UnormSRGB,Memoryless,Clear+MultisampleResolve>1+0^42"
        "/d#17,Depth32FloatStencil8,Memoryless>1+0/s#17,Depth32FloatStencil8,Memoryless>0+0")
HEADER = "m2v-passes start=? ns=? truncated=false recording=1 commit=2 scheduled=3 retiring=100 "


class PassCosts(unittest.TestCase):
    def test_final_mask_and_resolve(self):
        stats, groups, times = read(["log " + HEADER + MAIN + "~1:d@0=3200000{frag*2:36;g*1:0+}"])
        self.assertEqual(stats, {"buffers": 1})
        key, = groups
        self.assertEqual(key, "R2016x1712x2s4/0,BGRA8UnormSRGB,Memoryless>1+1^"
                         "/d,Depth32FloatStencil8,Memoryless>1+1/s,Depth32FloatStencil8,Memoryless>0+0")
        self.assertEqual(groups[key], dict(spans=1, draws=3, restarts=0, load=1, clear=2,
                                           store=1, discard=2, resolve=1))
        self.assertEqual(times[key], [3200000])

    def test_drawable_skips_load_but_stores(self):
        line = HEADER + "R20x10/0#22,BGRA8Unorm,Private,DontCare+Store>2+0@0=10"
        _, groups, _ = read([line])
        counts, = groups.values()
        self.assertEqual(counts["skip"], 1)
        self.assertEqual(counts["clear"], 0)
        self.assertEqual(counts["store"], 1)

    def test_continued_and_nested(self):
        line = HEADER + "R4x2/7#8,continued>0+0~80@1=100 T256B@0=89 C2x2x1@0=? Cindirect@0=0"
        _, groups, times = read([line])
        key = "R4x2/7,continued>0+1 interrupted"
        self.assertEqual(groups[key]["restarts"], 1)
        self.assertEqual(groups["T"]["tile_B"], 256)
        self.assertEqual(times[key], [100])
        self.assertEqual(times["T"], [89])
        self.assertEqual(groups["C2x2x1"]["spans"], 1)
        self.assertEqual(times["C2x2x1"], [])
        self.assertEqual(times["Cindirect"], [0])

    def test_group_across_ids_but_separate_restarts_and_draw_sets(self):
        first = HEADER + MAIN + "@0=40{g*1:3~?;f*2:6~42}"
        lines = [first, HEADER + MAIN.replace("#9", "#5") + "@0=42{f*1:3;g*1:3}",
                 first.replace("@0", "@1"), HEADER + MAIN + "@0=10"]
        _, groups, times = read(lines, by_draws=True)
        self.assertEqual(len(groups), 3)
        self.assertEqual(next(t for k, t in times.items() if k.endswith(" f,g") and " interrupted" not in k), [40, 42])
        self.assertEqual(len(read(lines)[1]), 2)

    def test_run_counts_only_cover_reported_queries(self):
        line = HEADER + MAIN + "@0=40{f*2:6~81;g*1:3~?;h*1:3}"
        _, groups, _ = read([line])
        counts, = groups.values()
        self.assertEqual(counts["runs"], 81)
        self.assertEqual(counts["draws"], 4)
        self.assertEqual(counts["reports"], 1)

    def test_exclude_incomplete_and_bound_by_commit(self):
        line = HEADER + "C1x1x1@0=10"
        stats, groups, _ = read([line, line.replace("false", "true"), line + " R3x3@1=",
                                 line.replace("commit=2", "commit=3")], begin=2, end=3)
        self.assertEqual(stats, {"buffers": 1, "truncated": 1, "malformed": 1})
        self.assertEqual(groups["C1x1x1"]["spans"], 1)

    def test_cli_missing_times_do_not_reduce_median(self):
        lines = [HEADER + "Cindirect@0=" + ns for ns in ("?", "1000000", "3000000")]
        result = subprocess.check_output([sys.executable, Path(__file__).with_name("pass_cost.py"), "-"],
                                         input="\n".join(lines), text=True)
        self.assertIn("2 2.0000 3.0000 4.0000 Cindirect", result)
