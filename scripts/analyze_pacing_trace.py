#!/usr/bin/env python3
"""Summarize a CCCaster netplay pacing trace (cccaster/pacing_trace.csv).

Record one with CCCASTER_PACING_TRACE=1 set in the environment of the game.
Usage: python3 scripts/analyze_pacing_trace.py pacing_trace.csv
"""

import csv
import sys

NORMAL, RERUN = 0, 1
POLL_BOUNDS_MS = (0, 1, 2, 3, 5, 7, 10)
MODES = {0: "Current Caster", 1: "Original game", 2: "Deadline + high-res timer", 3: "Deadline + Sleep"}


def read_sessions(path):
    sessions, rows, frequency = [], None, None
    with open(path, newline="") as handle:
        for line in handle:
            if line.startswith("# session"):
                frequency = int(line.split("qpc_frequency=")[1])
                rows = []
                sessions.append((frequency, rows))
            elif line.startswith("kind,"):
                header = line.strip().split(",")
            elif line.strip() and rows is not None:
                rows.append(dict(zip(header, map(int, next(csv.reader([line]))))))
    return sessions


def percentile(values, fraction):
    if not values:
        return float("nan")
    ordered = sorted(values)
    position = (len(ordered) - 1) * fraction
    low = int(position)
    high = min(low + 1, len(ordered) - 1)
    return ordered[low] + (ordered[high] - ordered[low]) * (position - low)


def describe(label, values, unit):
    if not values:
        print(f"  {label}: no samples")
        return
    print(f"  {label}: n={len(values)} median={percentile(values, 0.5):.3f}{unit} "
          f"p95={percentile(values, 0.95):.3f}{unit} p99={percentile(values, 0.99):.3f}{unit} "
          f"max={max(values):.3f}{unit}")


def analyze(frequency, rows):
    ms = 1000.0 / frequency
    normal = [r for r in rows if r["kind"] == NORMAL]
    rerun = [r for r in rows if r["kind"] == RERUN]
    rollback_window = max((r["rollback"] for r in normal), default=0)
    modes = sorted({r["limiter_mode"] for r in normal if r["limiter_enter"]})

    print(f"Frames: {len(normal)} normal, {len(rerun)} re-run; "
          f"delay {sorted({r['delay'] for r in normal})}, rollback window {rollback_window}; "
          f"limiter {', '.join(MODES.get(m, str(m)) for m in modes) or 'not traced (Original game)'}")

    print("Input wait loop (frame start to end of polling):")
    describe("duration", [(r["poll_end"] - r["start"]) * ms for r in normal if r["poll_end"]], " ms")
    waited = sum(r["waited"] for r in normal)
    print(f"  frames that found the peer not ready at least once: {waited} ({100.0 * waited / max(len(normal), 1):.2f}%)")
    describe("polls per frame", [r["polls"] for r in normal if r["polls"]], "")

    # Offset of the peer's input for this frame relative to this frame's start.
    # <= 0 means it was already here when the frame started.
    offsets = [(r["arrival"] - r["start"]) * ms for r in normal if r["arrival"]]
    unknown = len(normal) - len(offsets)
    print("Peer input arrival, relative to frame start:")
    if offsets:
        early = sum(1 for o in offsets if o <= 0)
        print(f"  already here at frame start: {early} of {len(offsets)} ({100.0 * early / len(offsets):.2f}%); "
              f"arrival unknown for {unknown} frames")
        describe("late arrivals (after frame start)", [o for o in offsets if o > 0], " ms")

        print("  What a poll that stops as soon as this frame's input is here would do,")
        print("  if the peer's timing did not change (it would: treat as a first estimate):")
        print("    bound   mean wait   frames with input still missing at the bound")
        for bound in POLL_BOUNDS_MS:
            waits = [min(max(o, 0.0), bound) for o in offsets]
            missing = sum(1 for o in offsets if o > bound)
            print(f"    {bound:>3} ms  {sum(waits) / len(waits):7.3f} ms   {missing:>7} ({100.0 * missing / len(offsets):.2f}%)")
        actual = [(r["poll_end"] - r["start"]) * ms for r in normal if r["arrival"] and r["poll_end"]]
        missing_now = sum(1 for r in normal if r["arrival"] and r["poll_end"] and r["arrival"] > r["poll_end"])
        print(f"    current: mean wait {sum(actual) / max(len(actual), 1):.3f} ms, "
              f"input still missing after the poll: {missing_now} frames")
    else:
        print(f"  no arrivals recorded ({unknown} frames)")

    rollbacks = [r["rollback_depth"] for r in normal if r["rollback_depth"]]
    print(f"Rollbacks: {len(rollbacks)} ({100.0 * len(rollbacks) / max(len(normal), 1):.2f}% of normal frames)")
    describe("depth", rollbacks, " frames")

    print("Rollback state saves:")
    describe("normal frames", [r["save_ticks"] * ms * 1000 for r in normal if r["save_ticks"]], " us")
    describe("re-run frames", [r["save_ticks"] * ms * 1000 for r in rerun if r["save_ticks"]], " us")

    print("Game frame (end of polling to the real Present: update, drawing, overlay):")
    work = [(r["present_start"] - r["poll_end"]) * ms for r in normal if r["present_start"] and r["poll_end"]]
    describe("duration", work, " ms")

    print("Real IDirect3DDevice9::Present call:")
    presents = [(r["present_end"] - r["present_start"]) * ms for r in rows if r["present_start"] and r["present_end"]]
    describe("duration", presents, " ms")
    if presents:
        blocked = sum(1 for p in presents if p >= 4.0)
        print(f"  calls of 4 ms or more: {blocked} ({100.0 * blocked / len(presents):.2f}%). Present should return "
              "in well under a millisecond with immediate presents; regular blocks close to a refresh period "
              "mean something (driver setting, game setting, compositor) is enforcing vsync.")
    print("Frame limiter (after Present):")
    describe("wait", [(r["limiter_exit"] - r["limiter_enter"]) * ms for r in normal if r["limiter_exit"]], " ms")

    starts = [r["start"] for r in normal]
    intervals = [(b - a) * ms for a, b in zip(starts, starts[1:]) if 0 < (b - a) * ms < 100]
    describe("Normal frame start-to-start interval", intervals, " ms")


STATES = {4: "character select", 8: "in game"}  # NetplayState values


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    sessions = read_sessions(sys.argv[1])
    for number, (frequency, rows) in enumerate(sessions, 1):
        # Older traces have no state column; their rows are all in game
        for state in sorted({r.get("state", 8) for r in rows}):
            part = [r for r in rows if r.get("state", 8) == state]
            print(f"=== Session {number}, {STATES.get(state, f'state {state}')} ({len(part)} rows, QPC {frequency} Hz)")
            analyze(frequency, part)
            print()
    return 0


if __name__ == "__main__":
    sys.exit(main())
