#!/usr/bin/env python3
"""LHSync QPro: replays every recording with lhsync_replay --metrics and compares the metrics with a baseline.

Usage:
  python tools/bench.py [--replay <lhsync_replay>] [--recordings <folder>]... [--legacy-calib <calib.json>]
                        [--out <folder>] [--baseline <file>] [--write] [--jobs <n>] [--only <text>]
                        [--flag <replay option>]... [--no-front] [--detail]

--replay        default build/windows/bin/Release/lhsync_replay.exe.
--recordings    folders of recordings (*.lhrec, format 2; qlhs-*.txt, format 1); default %LOCALAPPDATA%\\LHSync\\recordings,
                %LOCALAPPDATA%\\LHSync\\recordings-kept (moved there so LHSync's retention doesn't delete them) and
                %LOCALAPPDATA%\\QuestLHSync\\recordings.
--legacy-calib  calibration for format 1 recordings; default %LOCALAPPDATA%\\QuestLHSync\\calib.json.
--out           folder of the run's metrics and events; default build/bench/run.
--baseline      default build/bench/baseline.json.
--write         writes this run's metrics as the baseline.
--jobs          replays at once; default 3.
--only          only recordings whose file name holds this text.
--flag          an extra lhsync_replay option, e.g. --flag=--no-lock (repeatable). Always given: --learn-timing, and
                --front unless --no-front.
--no-front      replays without the front cameras' dots.
--detail        also prints each recording's residuals by camera and by station, and a head tracker's check.

The metrics stay on this machine (build/ is not in git): they come from the user's recordings.
Exit status: 0, or 1 when a replay failed.
"""

import argparse
import concurrent.futures
import json
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LOCAL = os.environ.get("LOCALAPPDATA", "")

# (column title, metric key or "counts.<key>", digits, lower is better)
COLUMNS = (
    ("res", "residual_med_deg", 3, True),
    ("fast", "residual_fast_med_deg", 3, True),
    ("front", "residual_front_med_deg", 3, True),
    ("hind", "hindsight_med_cm", 3, True),
    ("hind90", "hindsight_p90_cm", 3, True),
    ("locked", "locked_share", 4, False),
    ("acq", "acquisitions", 0, True),
    ("wrong", "replaced_10cm", 0, True),
    ("carried", "counts.pose_break_carried", 0, None),
    ("undone", "counts.jump_undone", 0, True),
    ("dly_sd", "pose_delay_sd10_ms", 2, True),
)


def recordings(folders, only):
    out = []
    for d in folders:
        if not os.path.isdir(d):
            continue
        for n in sorted(os.listdir(d)):
            if not (n.endswith(".lhrec") or (n.startswith("qlhs-") and n.endswith(".txt"))):
                continue
            if only and only not in n:
                continue
            out.append(os.path.join(d, n))
    return out


def run_one(replay, rec, calib, out, flags, front=True):
    name = os.path.basename(rec)
    state = tempfile.mkdtemp(prefix="bench-")
    try:
        cmd = [replay, rec, "--dir", state, "--learn-timing"] + (["--front"] if front else []) + [
               "--metrics", os.path.join(out, name + ".metrics.json"),
               "--events", os.path.join(out, name + ".events.txt")] + list(flags)
        if not rec.endswith(".lhrec"):
            cmd += ["--legacy-calib", calib]
        p = subprocess.run(cmd, capture_output=True, text=True)
        if p.returncode != 0:
            return name, None, (p.stderr or p.stdout).strip()[-400:]
        with open(os.path.join(out, name + ".metrics.json"), encoding="utf-8") as f:
            return name, json.load(f), ""
    finally:
        shutil.rmtree(state, ignore_errors=True)


def value(m, key):
    if m is None:
        return None
    if key.startswith("counts."):
        return (m.get("counts") or {}).get(key[7:], 0)
    return m.get(key)


def fmt(v, digits):
    if v is None:
        return "-"
    return ("%." + str(digits) + "f") % v if digits else "%d" % v


def table(runs, base):
    """Lines of a table: per recording the run's value and, with a baseline, the change."""
    names = sorted(runs)
    head = "%-28s" % "recording" + "".join("%16s" % c[0] for c in COLUMNS)
    lines = [head]
    for n in names:
        row = "%-28s" % n[:28]
        for _, key, digits, _lower in COLUMNS:
            v = value(runs[n], key)
            b = value(base.get(n), key) if base else None
            cell = fmt(v, digits)
            if v is not None and b is not None and v != b:
                d = v - b
                cell += " (%s%s)" % ("+" if d > 0 else "", fmt(d, digits))
            row += "%16s" % cell
        lines.append(row)
    # Totals: the mean over the recordings that have the value.
    row = "%-28s" % "mean"
    for _, key, digits, _lower in COLUMNS:
        vs = [value(runs[n], key) for n in names if value(runs[n], key) is not None]
        bs = [value(base.get(n), key) for n in names if base and value(base.get(n), key) is not None]
        v = sum(vs) / len(vs) if vs else None
        b = sum(bs) / len(bs) if bs else None
        cell = fmt(v, max(digits, 2) if v is not None else digits)
        if v is not None and b is not None and abs(v - b) > 1e-9:
            d = v - b
            cell += " (%s%s)" % ("+" if d > 0 else "", fmt(d, max(digits, 2)))
        row += "%16s" % cell
    lines.append(row)
    return lines


def detail(name, m):
    lines = [name]
    for group in ("by_camera", "by_station", "by_station_front", "by_speed"):
        g = m.get(group) or {}
        if not g:
            continue
        cells = []
        for k, v in sorted(g.items()):
            cells.append("%s n=%d med=%s dx=%s dy=%s" % (k, v.get("n", 0), fmt(v.get("med_deg"), 3),
                                                          fmt(v.get("dx_px"), 2), fmt(v.get("dy_px"), 2)))
        lines.append("  %-17s %s" % (group, "; ".join(cells)))
    h = m.get("head_tracker") or {}
    if h.get("found") and h.get("fit"):  # LHSync QPro: a tracker worn on the headset
        f = h["fit"]
        lines.append("  %-17s device %s n=%d rms %s -> %s mm, yaw %s tilt %s deg, shift %s mm, lag %s ms" % (
            "head_tracker", h.get("device"), h.get("n", 0), fmt(f.get("rms_as_is_mm"), 1), fmt(f.get("rms_fitted_mm"), 1),
            fmt(f.get("turn_yaw_deg"), 3), fmt(f.get("turn_tilt_deg"), 3), f.get("shift_mm"), fmt(f.get("lag_ms"), 1)))
        cells = ["%s n=%d r=%s u=%s f=%s" % (k, v.get("n", 0), fmt(v.get("right_mm"), 1), fmt(v.get("up_mm"), 1),
                                             fmt(v.get("forward_mm"), 1)) for k, v in sorted(h.get("by_facing", {}).items())]
        lines.append("  %-17s %s" % ("by_facing (mm)", "; ".join(cells)))
    return lines


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--replay", default=os.path.join(ROOT, "build", "windows", "bin", "Release", "lhsync_replay.exe"))
    ap.add_argument("--recordings", action="append")
    ap.add_argument("--legacy-calib", default=os.path.join(LOCAL, "QuestLHSync", "calib.json"))
    ap.add_argument("--out", default=os.path.join(ROOT, "build", "bench", "run"))
    ap.add_argument("--baseline", default=os.path.join(ROOT, "build", "bench", "baseline.json"))
    ap.add_argument("--write", action="store_true")
    ap.add_argument("--jobs", type=int, default=3)
    ap.add_argument("--only", default="")
    ap.add_argument("--flag", action="append", default=[])
    ap.add_argument("--no-front", action="store_true")
    ap.add_argument("--detail", action="store_true")
    a = ap.parse_args(argv)

    folders = a.recordings or [os.path.join(LOCAL, "LHSync", "recordings"),
                               os.path.join(LOCAL, "LHSync", "recordings-kept"),
                               os.path.join(LOCAL, "QuestLHSync", "recordings")]
    recs = recordings(folders, a.only)
    if not recs:
        print("no recordings in " + ", ".join(folders), file=sys.stderr)
        return 1
    if not os.path.isfile(a.replay):
        print("no lhsync_replay at " + a.replay, file=sys.stderr)
        return 1
    os.makedirs(a.out, exist_ok=True)
    base = {}
    if os.path.isfile(a.baseline) and not a.write:
        with open(a.baseline, encoding="utf-8") as f:
            base = json.load(f).get("recordings", {})

    runs, failed = {}, []
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, a.jobs)) as ex:
        futs = [ex.submit(run_one, a.replay, r, a.legacy_calib, a.out, a.flag, not a.no_front) for r in recs]
        for fu in concurrent.futures.as_completed(futs):
            name, m, err = fu.result()
            if m is None:
                failed.append(name)
                print("FAILED %s: %s" % (name, err), file=sys.stderr)
            else:
                runs[name] = m
                print("done %s" % name, file=sys.stderr)

    for line in table(runs, base):
        print(line)
    if a.detail:
        for n in sorted(runs):
            for line in detail(n, runs[n]):
                print(line)
    with open(os.path.join(a.out, "summary.json"), "w", encoding="utf-8") as f:
        json.dump({"flags": a.flag, "front": not a.no_front, "recordings": runs}, f, indent=1)
    if a.write:
        os.makedirs(os.path.dirname(os.path.abspath(a.baseline)), exist_ok=True)
        with open(a.baseline, "w", encoding="utf-8") as f:
            json.dump({"flags": a.flag, "front": not a.no_front, "recordings": runs}, f, indent=1)
        print("baseline written: " + a.baseline, file=sys.stderr)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
