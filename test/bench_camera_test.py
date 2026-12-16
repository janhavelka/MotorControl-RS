"""Bench camera analysis (no camera, no OpenCV): correction table, gaps,
segments, speed profile, state reads and the camera/drive comparison."""
import json
import math
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import bench_camera as cam  # noqa: E402

FPS = 120.0


def track(rpm_of_t, seconds, error=None, start=1000.0):
    """Synthetic (t, angle, cum) samples; error(true_angle) is the camera's angle error."""
    out, cum = [], 0.0
    for i in range(int(seconds * FPS)):
        t = start + i / FPS
        if i:
            cum += rpm_of_t(t) * 6.0 / FPS
        seen = cum + (error(cum % 360.0) if error else 0.0)
        out.append((t, seen % 360.0, seen))
    return out


def state_line(t, address, position, motion=0, speed=0):
    import datetime
    utc = datetime.datetime.fromtimestamp(t, datetime.timezone.utc).isoformat(timespec="milliseconds")
    words = [(position >> 16) & 0xFFFF, position & 0xFFFF]
    return json.dumps({"event": "reply", "utc": utc, "response": {
        "ok": True, "read_kind": "state", "address": address,
        "state_blocks": [{"raw_motion": motion, "raw_alarm": 0}, {"raw_speed": speed, "position_words": words}]}})


class CorrectionTable(unittest.TestCase):
    def test_removes_periodic_error(self):
        error = lambda a: 4.0 * math.sin(math.radians(a)) + 1.5 * math.cos(math.radians(2 * a))  # noqa: E731
        samples = track(lambda t: 30.0, 6.0, error)
        table, before, after = cam.correction_table(samples)
        self.assertGreater(before, 2.0)
        self.assertLess(after, 0.3)
        self.assertEqual(len(table), 72)
        self.assertAlmostEqual(sum(table) / len(table), 0.0, places=6)

    def test_interpolation_is_periodic(self):
        table = [float(k) for k in range(72)]
        self.assertEqual(cam.correction_at(table, 0.0), 0.0)
        self.assertAlmostEqual(cam.correction_at(table, 2.5), 0.5)
        self.assertAlmostEqual(cam.correction_at(table, 357.5), 71 * 0.5)   # wraps to bin 0
        self.assertEqual(cam.correction_at(None, 123.0), 0.0)


class Gaps(unittest.TestCase):
    def test_largest_gap_inside_window(self):
        samples = [(0.0, 0, 0), (0.01, 0, 0), (0.05, 0, 0), (0.06, 0, 0), (1.0, 0, 0)]
        self.assertAlmostEqual(cam.max_gap(samples, 0.0, 0.1), 0.04)
        self.assertEqual(cam.max_gap(samples, 2.0, 3.0), float("inf"))


class Segments(unittest.TestCase):
    def test_one_move_and_standstill(self):
        rpm = lambda t: 60.0 if 1001.0 <= t < 1003.0 else 0.0  # noqa: E731
        segs, spread = cam.segments(track(rpm, 5.0))
        self.assertEqual(len(segs), 1)
        start, end, turns, peak = segs[0]
        self.assertAlmostEqual(turns, 2.0, delta=0.02)
        self.assertAlmostEqual(peak, 60.0, delta=1.0)
        self.assertLess(spread, 0.01)

    def test_speed_profile_and_transition(self):
        rpm = lambda t: min(300.0, max(0.0, (t - 1000.5) * 600.0))  # noqa: E731
        prof = cam.speed_profile(track(rpm, 3.0), half=2, smooth=5)
        cruise = [v for t, v in prof if t > 1002.0]
        self.assertAlmostEqual(sum(cruise) / len(cruise), 300.0, delta=1.0)
        low, high = cam.transition(prof, 30.0, 270.0)
        self.assertAlmostEqual(high - low, 0.4, delta=0.05)


class Compare(unittest.TestCase):
    def test_standstill_reads_against_camera(self):
        # 1000 steps per turn: +2000 steps, then -500, at 60 rpm; the camera agrees.
        def rpm(t):
            if 1001.0 <= t < 1003.0:
                return 60.0
            if 1004.0 <= t < 1004.5:
                return -60.0
            return 0.0
        samples = {"2": track(rpm, 6.0)}
        lines = []
        for t, p in ((1000.5, 0), (1000.7, 0), (1003.5, 2000), (1003.7, 2000), (1005.5, 1500), (1005.7, 1500)):
            lines.append(state_line(t, 2, p))
        lines.append(state_line(1002.0, 2, 1000, motion=cam.RUNNING, speed=60))   # moving read: ignored
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "session.jsonl"
            path.write_text("\n".join(lines) + "\n", encoding="utf-8")
            reads = cam.state_reads(path)
        self.assertEqual(len(reads), 7)
        result = cam.compare(samples, reads)[2]
        self.assertEqual(result["reads"], 3)     # the first read of each pair has no earlier stopped read
        self.assertEqual(result["sign"], 1)
        self.assertAlmostEqual(result["slope"], 1.0, delta=0.01)
        self.assertLess(result["residual_max"], 1.0)
        self.assertEqual([c["drive_turns"] for c in result["changes"]], [2.0, -0.5])
        for c in result["changes"]:
            self.assertAlmostEqual(c["camera_turns"], c["drive_turns"], delta=0.005)

    def test_frame_gap_marks_the_change(self):
        # A 40 ms hole while moving at 60 rpm: that change carries gap_ms, the other not.
        rpm = lambda t: 60.0 if 1001.0 <= t < 1003.0 or 1004.0 <= t < 1004.5 else 0.0  # noqa: E731
        samples = {"2": [x for x in track(rpm, 6.0) if not 1002.00 < x[0] < 1002.04]}
        lines = [state_line(t, 2, p) for t, p in ((1000.5, 0), (1000.7, 0), (1003.5, 2000), (1003.7, 2000),
                                                  (1005.5, 2500), (1005.7, 2500))]
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "session.jsonl"
            path.write_text("\n".join(lines) + "\n", encoding="utf-8")
            changes = cam.compare(samples, cam.state_reads(path))[2]["changes"]
        self.assertGreater(changes[0]["gap_ms"], cam.MAX_GAP * 1000.0)
        self.assertNotIn("gap_ms", changes[1])

    def test_negative_position_words(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "session.jsonl"
            path.write_text(state_line(1.0, 4, -101278) + "\n", encoding="utf-8")
            self.assertEqual(cam.state_reads(path)[0][2], -101278)


class TrackFile(unittest.TestCase):
    def test_load_track_skips_lost_angles(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "track-x.csv"
            path.write_text("t,frame,ang2,cum2,pk2,ang1,cum1,pk1\n"
                            "1.0,1,10.00,10.00,90,20.00,20.00,80\n"
                            "1.01,2,,,12,21.00,21.00,81\n", encoding="utf-8")
            samples, frames = cam.load_track(path)
        self.assertEqual(frames, 2)
        self.assertEqual(samples["2"], [(1.0, 10.0, 10.0)])
        self.assertEqual(len(samples["1"]), 2)


if __name__ == "__main__":
    unittest.main()
