#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare pass timings and attachment operations in gpu-host logs made with M2V_TRACE_PASSES=1.

Counts describe the recorded attachments, once per aspect and encoder. Restarts can add
unlabelled stores and loads. A resolve marker means a requested colour resolve. Neither
a store nor a Memoryless descriptor says how many bytes reached memory. Timings include
stalls. R includes tile work T, which in turn includes its dispatches C. Never add the rows.
"""

import argparse
import re
import statistics
import sys
from collections import Counter, defaultdict

# metal2vulkan-runtime/src/pass_trace.rs, Trace::line. The duration inside each span
# can be known even when the command buffer lacks a calibrated GPU start time.
HEADER = re.compile(r"m2v-passes start=[\d?]+ ns=[\d?]+ truncated=(true|false) recording=\d+ "
                    r"commit=(\d+) scheduled=\d+ retiring=\d+ (.*)")
SPAN = re.compile(r"(\S+?)@(\d+)=(\d+|\?)(?:\{([^}]*)\})?(?: |$)")
TARGET = re.compile(r"([0-7ds])#\d+,([^>]+)>(\d+)\+(\d+)(\^\d+)?")
DRAW = re.compile(r"(.+)\*(\d+):\d+\+?(?:~(\d+|\?))?")


def parse(span, by_draws):
    label, interrupts, duration, draws = span.groups()
    counts = Counter(spans=1, restarts=int(interrupts))
    names = []
    if draws:
        for item in draws.split(";"):
            draw = DRAW.fullmatch(item)
            if not draw:
                raise ValueError(item)
            names.append(draw[1])
            counts["draws"] += int(draw[2])
            if draw[3] is not None and draw[3] != "?":
                # A query pool can run out even partway through one name's draws.
                counts["reports"] += 1
                counts["runs"] += int(draw[3])

    description, *masks = label.split("~")
    shape, *targets = description.split("/")
    if not re.fullmatch(r"R\d+x\d+(?:x\d+)?(?:s\d+)?|C(?:\d+x\d+x\d+|indirect)|T\d+B", shape):
        raise ValueError(shape)
    if shape.startswith("T"):
        counts["tile_B"] = int(shape[1:-1])
        shape = "T"
    # A late discard mask overrides the initial STORE. Depth and stencil have
    # separate bits even when both refer to one image.
    colours, aspects = 0, ""
    for mask in masks:
        if not re.fullmatch(r"[0-9a-f]+(?::(?:d|s|ds))?", mask):
            raise ValueError(mask)
        bits, _, ds = mask.partition(":")
        colours |= int(bits, 16)
        aspects += ds
    for target in targets:
        attachment = TARGET.fullmatch(target)
        if not attachment:
            raise ValueError(target)
        slot, desc, load, store, resolve = attachment.groups()
        discard = slot in aspects if slot in ("d", "s") else colours & (1 << int(slot))
        if discard:
            store = "1"
        # Vulkan LOAD/CLEAR/DONT_CARE and STORE/DONT_CARE. Keep unfamiliar
        # opcodes visible in the grouping, without charging them as stores.
        counts[{"0": "load", "1": "clear", "2": "skip"}.get(load, "other_load")] += 1
        counts[{"0": "store", "1": "discard"}.get(store, "other_store")] += 1
        counts["resolve"] += bool(resolve)
        fmt = ",".join(desc.split(",")[:2])
        shape += f"/{slot},{fmt}>{load}+{store}" + ("^" if resolve else "")
    if int(interrupts):
        shape += " interrupted"
    if by_draws and names:
        shape += " " + ",".join(sorted(names))
    return shape, counts, None if duration == "?" else int(duration)


def read(lines, by_draws=False, begin=0, end=None):
    """Select command buffers by their monotonic commit times in ns, [begin, end)."""
    stats = Counter()
    groups = defaultdict(Counter)
    times = defaultdict(list)
    for line in lines:
        if "m2v-passes start=" not in line:
            continue
        header = HEADER.search(line.rstrip())
        if not header:
            stats["malformed"] += 1
            continue
        commit = int(header[2])
        if commit < begin or (end is not None and commit >= end):
            continue
        if header[1] == "true":
            stats["truncated"] += 1
            continue
        # Reject a broken log record as a unit, including its valid prefix.
        body = header[3]
        spans = []
        pos = 0
        while pos < len(body):
            span = SPAN.match(body, pos)
            if not span:
                break
            try:
                spans.append(parse(span, by_draws))
            except ValueError:
                break
            pos = span.end()
        if pos != len(body):
            stats["malformed"] += 1
            continue
        stats["buffers"] += 1
        for key, counts, ns in spans:
            groups[key].update(counts)
            if ns is not None:
                times[key].append(ns)
    return stats, groups, times


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=argparse.FileType("r", errors="replace"))
    parser.add_argument("--begin", type=int, default=0, help="first commit time in ns, inclusive")
    parser.add_argument("--end", type=int, help="last commit time in ns, exclusive")
    parser.add_argument("--draws", action="store_true", help="also group by the set of draw names")
    args = parser.parse_args()
    stats, groups, times = read(args.log, args.draws, args.begin, args.end)
    print(f"buffers {stats['buffers']}, skipped truncated {stats['truncated']}, malformed {stats['malformed']}")
    if not groups:
        sys.exit("no complete passes in range, use gpu-host -v --env M2V_TRACE_PASSES=1")
    print("Counts are totals. Timings overlap (R includes T, T includes C). "
          "Targets show >load+store after final discard, ^ for a colour resolve request.")
    columns = "spans restarts draws load clear skip store discard resolve tile_B".split()
    if any(group["reports"] for group in groups.values()):
        print("Fragment queries perturb timings. Runs sum the available per-name reports only.")
        columns.extend(("reports", "runs"))
    print(*columns, "timed p50_ms p95_ms sum_ms pass")
    for key in sorted(groups, key=lambda k: -sum(times[k])):
        values = sorted(times[key])
        timing = ("?", "?", "?")
        if values:
            p95 = values[(95 * len(values) - 1) // 100]
            timing = tuple(f"{v / 1e6:.4f}" for v in (statistics.median(values), p95, sum(values)))
        print(*(groups[key][c] for c in columns), len(values), *timing, key)


if __name__ == "__main__":
    main()
