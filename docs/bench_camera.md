# Bench camera

A mono global-shutter USB camera faces the shaft ends of the three ESS drives
on the wired bench. It gives an independent shaft angle that does not come from
the drive's own position report. `scripts/bench_camera.py` records it and
compares it with the drive. The method follows the MotorControl-CAN camera
campaigns (December 2026), extended to three shafts and a per-shaft angle
correction table. Results are in the dated reports, starting with the
[15 December 2026 campaign](reports/2026-12-15_camera_campaign.md) and its
[second day](reports/2026-12-16_camera_campaign_2.md).

## Setup

- Camera: "Global Shutter Camera" (USB VID 32E4, PID 9281), OpenCV index 1,
  DirectShow, MJPG 1280x800, about 115-120 frames per second.
- Seen from the camera, left to right: drives 2, 1 and 4. Each shaft carries a
  white pointer. The drives' status LEDs are not in view.
- Angles are degrees counter-clockwise as seen facing the shaft end. A positive
  ESS position change turns all three shafts counter-clockwise (measured).
- OpenCV and numpy are needed to record (`snap`, `calib`, `track`). The
  analysis commands are plain Python and are tested without a camera
  (`test/bench_camera_test.py`).

## Use

```text
python scripts/bench_camera.py snap build/bench/camera view
python scripts/bench_camera.py calib build/bench/camera 20 2 1 4
python scripts/bench_camera.py track build/bench/camera 3600 TAG
python scripts/bench_camera.py linearize build/bench/camera CSV SHAFT T0 T1
python scripts/bench_camera.py sum CSV [T0 T1]
python scripts/bench_camera.py compare build/bench/camera CSV SESSION_JSONL
```

1. `calib` records while each named shaft turns at least one revolution (run a
   slow move on each drive during it). It fits the swept ellipse and stores the
   background rings in `calib.json`, keeping any correction table.
2. `track` logs every frame to `track-TAG.csv` until the time ends or the file
   `STOP` appears in the folder. It runs at high process priority. Start it
   before the bench script and touch `STOP` after it.
3. `linearize` takes a constant-speed window (several turns at 30-60 rpm) and
   stores a 72-bin correction table for that shaft. It removes the fixed angle
   error of the pointer detection and the oblique view (5-11 degrees peak to
   peak on this bench).
   Rerun `calib` and `linearize` whenever the camera may have moved: on
   16 December 2026 an overnight shift of about 11 px made a 60 rpm run read
   65 rpm with the old tables. Keep the old `calib.json` beside the new one.
4. `compare` matches the camera with standstill state reads in a harness
   `session.jsonl`: slope (camera degrees per reported degree), sign, residual
   and per-change camera and drive turns. A change whose interval holds a frame
   gap over `MAX_GAP` carries `gap_ms`; its camera turns may be off by whole
   turns.

## Limits

- Resolution: standstill spread 1.8-2.3 degrees peak to peak per frame. A
  median over 0.1-0.5 s resolves about 0.2 degrees, enough to see a 1-step
  (0.36 degree) change at subdivision 1000, not a single encoder count.
- Time base: each frame is stamped with the host clock when the read returns.
  Neither DirectShow nor Media Foundation reports a capture time for this
  camera. When the host is busy, frames arrive late and in bursts, or are
  dropped. A window whose largest frame gap exceeds `MAX_GAP` (21 ms, 2.5
  frame periods) gives no speed, ramp or latency value; its turn count is
  checked against the drive instead. Latencies include the camera's own delay.
- Tracking needs less than 180 degrees per frame. In practice 2000 rpm is the
  top: at 3000 rpm (150 degrees per frame) the 16 December runs read 0.34-0.88
  of the speed. The camera read about one turn less than the drive at 1000 rpm
  in a window with an 87 ms gap and at about 650 rpm with a 40.6 ms gap
  on 16 December. `gap_ms` flags the gap without correcting the count.
- Start spread across shafts is resolved to about one frame (8.3 ms); a fixed
  angle threshold delays members that run slower.
- The camera observes rotation only. It does not see torque, current, LEDs,
  wiring, or the moment a drive receives a frame.
