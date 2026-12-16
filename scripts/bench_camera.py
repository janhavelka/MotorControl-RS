"""Bench camera: independent shaft angle of the ESS drives on the wired bench.

A mono global-shutter USB camera (OpenCV index 1, MJPG 1280x800, about 115 fps)
faces the three shaft ends. Each shaft carries a white pointer. Seen from the
camera, left to right: drives 2, 1 and 4. Method from the MotorControl-CAN
camera campaigns (December 2026), extended to three shafts and with an angle
correction table per shaft.

Commands (DIR holds calib.json and the track CSVs):
  snap DIR NAME                  save one frame as DIR/NAME.png
  calib DIR SECONDS SHAFT...     record while each named shaft turns at least
                                 one revolution, fit the swept ellipse, store
                                 the background rings in DIR/calib.json
  track DIR SECONDS TAG          log until SECONDS elapse or DIR/STOP exists:
                                 DIR/track-TAG.csv (host epoch time per frame)
  linearize DIR CSV SHAFT T0 T1  constant-speed window -> angle correction table
  sum CSV [T0 T1]                motion segments and standstill spread per shaft
  compare DIR CSV SESSION [--steps-per-turn N]
                                 camera against the drive's standstill position
                                 reads in a bench session.jsonl

Angles are degrees counter-clockwise as seen facing the shaft end. "cum" is
unwrapped, so cum/360 counts turns; tracking is valid while the pointer moves
less than 180 degrees per frame (about 3000 rpm at 115 fps, less with blur).
The camera clock is the host's time.time() after each frame read, so it
includes the USB and decode latency; durations within one track cancel it.
Neither DSHOW nor MSMF reports a capture time for this camera. A host gap over
MAX_GAP means late or dropped frames: speed and ramp values from such a window
are not reliable, and the unwrapped turn count is checked against the drive.
OpenCV and numpy are needed for snap, calib and track only; the analysis
commands are plain Python.
"""
import argparse
import bisect
import csv
import datetime
import json
import math
import os
import pathlib
import sys
import time

SHAFTS = {"2": (408, 400), "1": (728, 385), "4": (1043, 378)}   # approximate shaft centres, full frame
HALF = 110                                                         # crop half size around them
RINGS = (0.78, 0.83, 0.88, 0.93)                                   # ring scales of the fitted sweep ellipse
MIN_PEAK = 25                                                      # weaker pointer signal: frame lost
WIDTH, HEIGHT = 1280, 800
RUNNING = 4                                                        # ESS motion word bit
MAX_GAP = 0.021                                                    # s, 2.5 frame periods; above it timing is unreliable


# ---------------------------------------------------------------- camera I/O

def _cv():
    import cv2
    import numpy
    return cv2, numpy


def open_camera(index=1):
    cv2, _ = _cv()
    mjpg = cv2.VideoWriter_fourcc(*"MJPG")
    for _ in range(8):
        cap = cv2.VideoCapture(index, cv2.CAP_DSHOW, [cv2.CAP_PROP_FOURCC, mjpg, cv2.CAP_PROP_FRAME_WIDTH, WIDTH,
                                                      cv2.CAP_PROP_FRAME_HEIGHT, HEIGHT, cv2.CAP_PROP_FPS, 120])
        ok, frame = cap.read()
        if ok and frame is not None and frame.shape[0] == HEIGHT:
            return cap
        cap.release()
        time.sleep(1.0)
    raise SystemExit(f"camera index {index} did not open at {WIDTH}x{HEIGHT}")


def grey(cap):
    cv2, _ = _cv()
    ok, frame = cap.read()
    now = time.time()
    if not ok or frame is None:
        return None, now
    return cv2.cvtColor(frame, cv2.COLOR_BGR2GRAY), now


def crop_origin(centre):
    return max(int(centre[0]) - HALF, 0), max(int(centre[1]) - HALF, 0)


# ------------------------------------------------------- calibration and angle

def fit_sweep(stack, origin):
    """Background and swept ellipse from crops of one turning shaft.

    Frames whose difference to the previous one exceeds (p10 + p95) / 2 are
    moving; their per-pixel median is the background and their 98th
    percentile the swept area, whose outer contour is fitted with an ellipse.
    Returns None when nothing turned.
    """
    cv2, np = _cv()
    stack = np.asarray(stack)
    diff = np.abs(np.diff(stack.astype(np.int16), axis=0)).mean(axis=(1, 2))
    threshold = (np.percentile(diff, 10) + np.percentile(diff, 95)) / 2
    moving = np.r_[False, diff > threshold]
    if moving.sum() >= 40:
        stack = stack[moving]
    q = max(1, len(stack) // 50)
    low = np.median(stack, axis=0).astype(np.uint8)
    high = np.partition(stack, len(stack) - 1 - q, axis=0)[len(stack) - 1 - q]
    sweep = ((high.astype(np.int16) - low) > 60).astype(np.uint8)
    sweep = cv2.morphologyEx(sweep, cv2.MORPH_CLOSE, np.ones((9, 9), np.uint8))
    contours, _ = cv2.findContours(sweep, cv2.RETR_EXTERNAL, cv2.CHAIN_APPROX_NONE)
    contour = max(contours, key=cv2.contourArea) if contours else None
    if contour is None or cv2.contourArea(contour) < 2000 or len(contour) < 5:
        return None
    points = contour.reshape(-1, 2)
    h, w = sweep.shape
    points = points[(points[:, 0] > 2) & (points[:, 0] < w - 3) & (points[:, 1] > 2) & (points[:, 1] < h - 3)]
    (ex, ey), (aw, ah), phi = cv2.fitEllipse(points.reshape(-1, 1, 2).astype(np.int32))
    x0, y0 = origin
    shaft = {"ellipse": [[ex + x0, ey + y0], [aw, ah], phi], "frames": int(len(stack)),
             "area": float(cv2.contourArea(contour))}
    xs, ys = ring_maps(shaft)
    full = np.zeros((HEIGHT, WIDTH), np.uint8)
    full[y0:y0 + low.shape[0], x0:x0 + low.shape[1]] = low
    shaft["bg"] = cv2.remap(full, xs, ys, cv2.INTER_LINEAR).astype(int).tolist()
    return shaft


def ring_maps(shaft):
    """Full-frame sample coordinates of the rings, shape (len(RINGS), 360)."""
    _, np = _cv()
    (ex, ey), (w, h), phi = shaft["ellipse"]
    t = np.deg2rad(np.arange(360.0))
    p = np.deg2rad(phi)
    xs, ys = [], []
    for k in RINGS:
        a, b = k * w / 2, k * h / 2
        xs.append(ex + a * np.cos(t) * np.cos(p) - b * np.sin(t) * np.sin(p))
        ys.append(ey + a * np.cos(t) * np.sin(p) + b * np.sin(t) * np.cos(p))
    return np.array(xs, np.float32), np.array(ys, np.float32)


def profile_angle(profile):
    """Peak bin (degrees, image orientation) and strength of a 360-bin profile:
    15-bin circular smoothing for the peak, then the positive-weight centroid
    within +-20 bins."""
    _, np = _cv()
    profile = np.asarray(profile, float)
    smooth = np.convolve(np.r_[profile[-7:], profile, profile[:7]], np.ones(15) / 15, "valid")
    i = int(np.argmax(smooth))
    idx = np.arange(i - 20, i + 21) % 360
    weights = np.clip(profile[idx], 0, None)
    if weights.sum() <= 0:
        return float(i), float(smooth[i])
    return (i + (np.arange(-20, 21) * weights).sum() / weights.sum()) % 360.0, float(smooth[i])


def frame_angles(frame, maps):
    """Counter-clockwise angle and peak per shaft; angle None below MIN_PEAK."""
    cv2, np = _cv()
    out = {}
    for name, (xs, ys, bg) in maps.items():
        profile = (cv2.remap(frame, xs, ys, cv2.INTER_LINEAR).astype(np.float32) - bg).max(0)
        a, peak = profile_angle(profile)
        out[name] = ((-a) % 360.0 if peak >= MIN_PEAK else None, peak)   # image y points down
    return out


def load_calibration(folder):
    path = pathlib.Path(folder) / "calib.json"
    return json.loads(path.read_text()) if path.exists() else {}


def calibrate(folder, seconds, names, index=1):
    _, np = _cv()
    folder = pathlib.Path(folder)
    folder.mkdir(parents=True, exist_ok=True)
    cap = open_camera(index)
    crops, start, n = {s: [] for s in names}, time.time(), 0
    while time.time() - start < seconds:
        frame, _ = grey(cap)
        n += 1
        if frame is not None and n > 90 and n % 3 == 0:    # skip the exposure-settling frames after opening
            for s in names:
                x0, y0 = crop_origin(SHAFTS[s])
                crops[s].append(frame[y0:y0 + 2 * HALF, x0:x0 + 2 * HALF].copy())
    cap.release()
    cal = load_calibration(folder)
    for s in names:
        shaft = fit_sweep(np.stack(crops[s]), crop_origin(SHAFTS[s])) if crops[s] else None
        if shaft is None:
            print(f"calib {s}: no swept area (shaft did not turn), {len(crops[s])} frames")
            continue
        shaft["correction"] = cal.get(s, {}).get("correction")
        cal[s] = shaft
        (ex, ey), (w, h), phi = shaft["ellipse"]
        print(f"calib {s} frames={shaft['frames']} centre=({ex:.1f},{ey:.1f}) axes=({w:.1f},{h:.1f}) phi={phi:.1f}")
    (folder / "calib.json").write_text(json.dumps(cal))


def track(folder, seconds, tag, index=1):
    _, np = _cv()
    folder = pathlib.Path(folder)
    cal = load_calibration(folder)
    maps = {s: ring_maps(cal[s]) + (np.array(cal[s]["bg"], np.float32),) for s in SHAFTS if s in cal}
    if not maps:
        raise SystemExit("no calibrated shaft")
    stop = folder / "STOP"
    if stop.exists():
        stop.unlink()
    path = folder / f"track-{tag}.csv"
    if os.name == "nt":          # a starved reader gets frames late and in bursts
        import ctypes
        ctypes.windll.kernel32.SetPriorityClass(ctypes.windll.kernel32.GetCurrentProcess(), 0x80)
    cap = open_camera(index)
    previous, cum = {}, {s: 0.0 for s in maps}
    start, n, lost = time.time(), 0, 0
    with open(path, "w", buffering=1 << 16) as f:
        f.write("t,frame," + ",".join(f"ang{s},cum{s},pk{s}" for s in maps) + "\n")
        while time.time() - start < seconds and not stop.exists():
            frame, now = grey(cap)
            if frame is None:
                lost += 1
                continue
            n += 1
            row = [f"{now:.4f}", str(n)]
            for s, (a, peak) in frame_angles(frame, maps).items():
                if a is None:
                    row += ["", "", f"{peak:.0f}"]
                    continue
                if s in previous:
                    cum[s] += ((a - previous[s] + 180.0) % 360.0) - 180.0
                previous[s] = a
                row += [f"{a:.2f}", f"{cum[s]:.2f}", f"{peak:.0f}"]
            f.write(",".join(row) + "\n")
    cap.release()
    elapsed = time.time() - start
    print(f"track {tag} frames={n} lost={lost} {elapsed:.1f}s {n / max(elapsed, 1e-9):.1f} fps -> {path}")


def snap(folder, name, index=1):
    cv2, _ = _cv()
    folder = pathlib.Path(folder)
    folder.mkdir(parents=True, exist_ok=True)
    cap = open_camera(index)
    frame = None
    for _ in range(30):
        frame, _ = grey(cap)
    cap.release()
    cv2.imwrite(str(folder / f"{name}.png"), frame)
    print("saved", folder / f"{name}.png")


# ------------------------------------------------------------ analysis (plain)

def load_track(path):
    """Per shaft: list of (t, angle, cum) for frames with a valid angle, and the frame count."""
    with open(path, newline="") as f:
        rows = list(csv.DictReader(f))
    names = [k[3:] for k in (rows[0] if rows else {}) if k.startswith("cum")]
    out = {s: [] for s in names}
    for r in rows:
        for s in names:
            if r["cum" + s] != "":
                out[s].append((float(r["t"]), float(r["ang" + s]), float(r["cum" + s])))
    return out, len(rows)


def max_gap(samples, t0, t1):
    """Largest time between consecutive samples inside [t0, t1], seconds."""
    ts = [s[0] for s in samples if t0 <= s[0] <= t1]
    return max((b - a for a, b in zip(ts, ts[1:])), default=float("inf"))


def correction_at(table, angle):
    """Periodic linear interpolation of a correction table (degrees per equal bin)."""
    if not table:
        return 0.0
    n = len(table)
    x = (angle % 360.0) / (360.0 / n)
    i = int(x) % n
    frac = x - int(x)
    return table[i] * (1 - frac) + table[(i + 1) % n] * frac


def corrected(samples, table):
    return [(t, a, c - correction_at(table, a)) for t, a, c in samples]


def linear_fit(xs, ys):
    n = len(xs)
    mx, my = sum(xs) / n, sum(ys) / n
    sxx = sum((x - mx) ** 2 for x in xs)
    slope = sum((x - mx) * (y - my) for x, y in zip(xs, ys)) / sxx if sxx else 0.0
    return my - slope * mx, slope


def correction_table(samples, bins=72, passes=3):
    """Angle error per angle bin from a constant-speed window: the unwrapped
    angle is fitted as a straight line in time, the residual is averaged per
    raw-angle bin and circularly smoothed. Repeated so the fit uses corrected
    angles. Returns (table, residual RMS before, after) in degrees."""
    table = [0.0] * bins
    rms = []
    for _ in range(passes + 1):
        fixed = corrected(samples, table)
        a, b = linear_fit([t for t, _, _ in fixed], [c for _, _, c in fixed])
        residual = [(ang, c - (a + b * t)) for t, ang, c in fixed]
        rms.append(math.sqrt(sum(r * r for _, r in residual) / len(residual)))
        if len(rms) > passes:
            break
        sums, counts = [0.0] * bins, [0] * bins
        for ang, r in residual:
            k = int((ang % 360.0) / (360.0 / bins)) % bins
            sums[k] += r
            counts[k] += 1
        step = [sums[k] / counts[k] if counts[k] else 0.0 for k in range(bins)]
        step = [(step[k - 1] + 2 * step[k] + step[(k + 1) % bins]) / 4 for k in range(bins)]
        mean = sum(step) / bins
        table = [table[k] + step[k] - mean for k in range(bins)]
    return table, rms[0], rms[-1]


def value_at(samples, t, half=0.05):
    """Median corrected cum within +-half seconds of t; None without samples."""
    window = sorted(c for ts, _, c in samples if abs(ts - t) <= half)
    return window[len(window) // 2] if window else None


def segments(samples, threshold_rpm=3.0, baseline=0.1):
    """Motion segments (start, end, turns, peak rpm) and the largest standstill spread (degrees)."""
    if len(samples) < 3:
        return [], 0.0
    t = [s[0] for s in samples]
    c = [s[2] for s in samples]
    rate = len(t) / max(t[-1] - t[0], 1e-9)
    k = max(1, int(round(baseline * rate)))
    v = [0.0] * len(c)
    for i in range(k, len(c)):
        v[i] = (c[i] - c[i - k]) / max(t[i] - t[i - k], 1e-6) / 6.0
    moving = [abs(x) > threshold_rpm for x in v]
    out, spread, i = [], 0.0, 0
    while i < len(c):
        j = i
        while j + 1 < len(c) and moving[j + 1] == moving[i]:
            j += 1
        if moving[i]:
            a = max(i - k, 0)
            peak = max(abs(x) for x in v[i:j + 1])
            out.append((t[a], t[j], (c[j] - c[a]) / 360.0, math.copysign(peak, c[j] - c[a])))
        elif j - i > 2 * k:
            part = c[i + k:j + 1]
            spread = max(spread, max(part) - min(part))
        i = j + 1
    return out, spread


def speed_profile(samples, half=3, smooth=7):
    """(t, rpm) from a +-half-frame central difference and a moving average."""
    t = [s[0] for s in samples]
    c = [s[2] for s in samples]
    raw = []
    for i in range(half, len(c) - half):
        raw.append((t[i], (c[i + half] - c[i - half]) / max(t[i + half] - t[i - half], 1e-6) / 6.0))
    out = []
    for i in range(len(raw)):
        part = raw[max(0, i - smooth // 2):i + smooth // 2 + 1]
        out.append((raw[i][0], sum(v for _, v in part) / len(part)))
    return out


def transition(profile, low, high, sustained=12):
    """Time of the first crossing of `low` and of `high` (rpm magnitudes) after
    which the magnitude stays beyond the level for `sustained` samples."""
    def first(level):
        for i in range(len(profile) - sustained):
            if all(abs(v) >= level for _, v in profile[i:i + sustained]):
                return profile[i][0]
        return None
    return first(low), first(high)


def epoch(utc):
    return datetime.datetime.fromisoformat(utc).timestamp()


def state_reads(session):
    """(t, address, signed position, motion word, speed word) of every successful state read."""
    out = []
    with open(session, encoding="utf-8") as f:
        for line in f:
            try:
                item = json.loads(line)
            except ValueError:
                continue
            r = item.get("response")
            if item.get("event") != "reply" or not isinstance(r, dict) or r.get("read_kind") != "state" or not r.get("ok"):
                continue
            fields = {}
            for block in r.get("state_blocks", []):
                fields.update(block)
            words = fields.get("position_words")
            if not words or "raw_motion" not in fields:
                continue
            position = (words[0] << 16) | words[1]
            if position >= 1 << 31:
                position -= 1 << 32
            out.append((epoch(item["utc"]), r.get("address"), position, fields["raw_motion"], fields.get("raw_speed", 0)))
    return out


def compare(track_samples, reads, steps_per_turn=1000, shaft_of=None, settle=0.3):
    """Camera against the drive at standstill reads, per address.

    A read counts when it and the reads of the same address within `settle`
    seconds before it report not RUNNING, speed 0 and the same position. The
    camera value is the median within +-50 ms. Returns per address: read
    count, fitted slope (camera degrees per reported degree; +1 means a
    positive position turns the shaft counter-clockwise as seen), offset-free
    residual max and RMS in degrees, and per position change the camera and
    drive turns. A change whose interval holds a frame gap over MAX_GAP also
    carries `gap_ms`: a moving shaft may then have turned 180 degrees or more
    between samples, and its camera turns may be off by whole turns (soak,
    16 December 2026: a 40.6 ms gap at about 650 rpm lost one turn)."""
    shaft_of = shaft_of or {}
    result = {}
    by_address = {}
    for t, address, position, motion, speed in reads:
        by_address.setdefault(address, []).append((t, position, motion, speed))
    for address, items in sorted(by_address.items(), key=lambda x: str(x[0])):
        shaft = shaft_of.get(address, str(address))
        samples = track_samples.get(shaft)
        if not samples:
            continue
        points = []
        for i, (t, position, motion, speed) in enumerate(items):
            if motion & RUNNING or speed:
                continue
            earlier = [x for x in items[:i] if t - x[0] <= settle]
            if not earlier or any(x[2] & RUNNING or x[3] or x[1] != position for x in earlier):
                continue
            camera = value_at(samples, t)
            if camera is not None:
                points.append((t, position * 360.0 / steps_per_turn, camera))
        entry = {"shaft": shaft, "reads": len(points)}
        if len(points) >= 2 and len({p[1] for p in points}) >= 2:
            _, slope = linear_fit([p[1] for p in points], [p[2] for p in points])
            sign = 1.0 if slope >= 0 else -1.0
            offsets = [p[2] - sign * p[1] for p in points]
            middle = sorted(offsets)[len(offsets) // 2]
            residual = [o - middle for o in offsets]
            entry.update(slope=round(slope, 5), sign=int(sign),
                         residual_max=round(max(abs(r) for r in residual), 2),
                         residual_rms=round(math.sqrt(sum(r * r for r in residual) / len(residual)), 2))
            changes = []
            times = [x[0] for x in samples]
            for a, b in zip(points, points[1:]):
                if a[1] != b[1]:
                    change = {"t": round(b[0], 3), "drive_turns": round((b[1] - a[1]) / 360.0, 4),
                              "camera_turns": round(sign * (b[2] - a[2]) / 360.0, 4)}
                    window = times[bisect.bisect_left(times, a[0]):bisect.bisect_right(times, b[0])]
                    gap = max((y - x for x, y in zip(window, window[1:])), default=0.0)
                    if gap > MAX_GAP:
                        change["gap_ms"] = round(gap * 1000.0, 1)
                    changes.append(change)
            entry["changes"] = changes
        result[address] = entry
    return result


# ------------------------------------------------------------------- commands

def summarize(path, t0=None, t1=None):
    samples, frames = load_track(path)
    for s, items in samples.items():
        if t0 is not None:
            items = [x for x in items if t0 <= x[0] <= t1]
        if len(items) < 3:
            print(f"{s}: no valid samples")
            continue
        segs, spread = segments(items)
        print(f"shaft {s}: {len(items)} samples {items[0][0]:.2f}..{items[-1][0]:.2f}, "
              f"net {(items[-1][2] - items[0][2]) / 360:+.3f} turns, segments {len(segs)}, standstill p-p {spread:.1f} deg")
        for a, b, turns, peak in segs[:20]:
            print(f"   move {a:.2f}..{b:.2f} ({b - a:.2f} s) {turns:+.3f} turns peak {peak:+.0f} rpm")
        if len(segs) > 20:
            print(f"   ... {len(segs) - 20} more")
    print(f"frames {frames}")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--index", type=int, default=1, help="OpenCV camera index")
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("snap"); p.add_argument("dir"); p.add_argument("name")
    p = sub.add_parser("calib"); p.add_argument("dir"); p.add_argument("seconds", type=float); p.add_argument("shafts", nargs="+", choices=sorted(SHAFTS))
    p = sub.add_parser("track"); p.add_argument("dir"); p.add_argument("seconds", type=float); p.add_argument("tag")
    p = sub.add_parser("linearize"); p.add_argument("dir"); p.add_argument("csv"); p.add_argument("shaft"); p.add_argument("t0", type=float); p.add_argument("t1", type=float)
    p = sub.add_parser("sum"); p.add_argument("csv"); p.add_argument("t0", type=float, nargs="?"); p.add_argument("t1", type=float, nargs="?")
    p = sub.add_parser("compare"); p.add_argument("dir"); p.add_argument("csv"); p.add_argument("session"); p.add_argument("--steps-per-turn", type=int, default=1000)
    args = parser.parse_args(argv)
    if args.command == "snap":
        snap(args.dir, args.name, args.index)
    elif args.command == "calib":
        calibrate(args.dir, args.seconds, args.shafts, args.index)
    elif args.command == "track":
        track(args.dir, args.seconds, args.tag, args.index)
    elif args.command == "linearize":
        samples, _ = load_track(args.csv)
        window = [x for x in samples[args.shaft] if args.t0 <= x[0] <= args.t1]
        table, before, after = correction_table(window)
        cal = load_calibration(args.dir)
        cal[args.shaft]["correction"] = [round(x, 3) for x in table]
        (pathlib.Path(args.dir) / "calib.json").write_text(json.dumps(cal))
        print(f"shaft {args.shaft}: {len(window)} samples, residual RMS {before:.2f} -> {after:.2f} deg, "
              f"correction p-p {max(table) - min(table):.2f} deg")
    elif args.command == "sum":
        summarize(args.csv, args.t0, args.t1)
    elif args.command == "compare":
        cal = load_calibration(args.dir)
        samples, _ = load_track(args.csv)
        samples = {s: corrected(v, (cal.get(s) or {}).get("correction")) for s, v in samples.items()}
        print(json.dumps(compare(samples, state_reads(args.session), args.steps_per_turn), indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
