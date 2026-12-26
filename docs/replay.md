# Replays, metrics and the benchmark

A recording holds everything the engine read in a session: head poses, camera spots, clock pings, lighthouse devices
and station snapshots. `lhsync_replay` runs it through the same engine code, so solver and timing changes can be
judged on real sessions without a headset. Nothing the engine applies feeds back into what it reads: for solver and
timing logic a replay gives what the live run gave. It can't vouch for the headset part, threads and load inside
SteamVR, or the app.

## Recordings

- **Format 2** (`*.lhrec`): written by LHSync while Settings → Record every session is on, to `recordings` in the
  data folder (`%LOCALAPPDATA%\LHSync`), about 1.8 MB per minute. Starting one deletes the oldest beyond the 10 newest, or beyond 8 GB for the earlier
  ones together (`service/recordings.h`): move a recording worth keeping elsewhere, e.g. `recordings-kept` in the data
  folder, which the benchmark reads too.
- **Format 1** (`qlhs-*.txt`): LHSync QPro 1.x (`%LOCALAPPDATA%\QuestLHSync\recordings`); needs the camera calibration
  the 1.x driver used, `--legacy-calib %LOCALAPPDATA%\QuestLHSync\calib.json`.
- **Save report** (Status tab) writes `reports\LHSync-report-<time>.zip`; its `recording.lhrec` is the last 10 minutes
  (format 2, with the engine's state at its start), replayable like any recording.

Recordings and the calibration are the user's data: they stay on the machine, never in git.

## lhsync_replay

```
lhsync_replay <recording> [options]
lhsync_replay <recording> --gravity [--out <file>] [--metrics <file>]
lhsync_replay --list-headsets
```

| Option | |
|---|---|
| `--dir <folder>` | data folder of the replay's engine (room.json, state files). **Use an empty folder**: the replay writes there. Never a live data folder. |
| `--legacy-calib <file>` | camera calibration for a format 1 recording |
| `--learn-timing` | learn the pose delay as the live engine does (a format 2 recording's own engine settings already say so) |
| `--front` | use the front cameras' dots (G lines), as the live setting does |
| `--no-lock` | the alignment lock off |
| `--no-refine` | station refinement off |
| `--events <file>` | the engine's events, one line each, with the recording's time |
| `--metrics <file>` | the metrics below, one JSON object |
| `--xf <file>` | the applied transform every 5th tick: `t_ns qw qx qy qz tx ty tz` |
| `--lights <file>` | the light map at the end: `x y z sightings rms` per light, headset space |
| `--out <file>`, `--digest <file>`, `--record <file>` | lines as text, engine digests, a recording of the replay |
| `--stop <s>` | stop this many seconds after the first input (`--start <s>`: format 1 only) |
| `--pose-delay <ms>` | a fixed pose delay, learning off |
| `--pose-delay-file <file>` | `<s> <ms>` lines: the pose delay forced from each time on (s after the first input), learning off |
| `--station-offset <key>,<x>,<y>,<z>` | a station's place moved (reference frame, cm); repeatable |
| `--front-fit`, `--front-dt <ms>` | experiments: the front dots in the running fit too; their frames' time moved |

`lhsync_replay --list-headsets` prints the built-in headset modules.

## Metrics (`--metrics`)

Without ground truth: every measure compares the engine with itself or with its own sightings. "Locked" below means
the engine's tracking lock (two stations with fitting sightings), not the alignment lock.

| Key | Meaning |
|---|---|
| `recording_s`, `stations_listed_s`, `lock_s`, `locked_share` | length; when two stations were listed; time to lock after that; share of the time locked |
| `acquisitions`, `replaced_10cm`, `replaced_10cm_s` | new alignments; those that replaced one over 10 cm away (not across a pose break), and how long the replaced one stood |
| `residual_n`, `residual_med_deg`, `residual_p90_deg` | bright side-camera sightings within 2 deg of a station after lock, against the next step's fit: count, median, p90 |
| `residual_fast_med_deg` | the same at a head turn of 30-60 deg/s: what timing errors show in |
| `hindsight_n`, `hindsight_med_cm`, `hindsight_p90_cm` | every 10 s while locked, the applied alignment against a fit of the rays 150 s on both sides, at a point 2 m ahead of the head |
| `jitter_p95_mm` | spread of the applied alignment over 1 s windows |
| `clock_step_max_ms` | largest step of the headset-to-PC clock mapping |
| `pose_delay_ms`, `pose_delay_learned_ms`, `pose_delay_learned_s` | pose delay at the end; the first learned one and when |
| `pose_delay_estimates`, `pose_delay_p10_ms`, `pose_delay_p90_ms`, `pose_delay_sd10_ms` | the `timing.estimate` events: count, spread, median standard deviation per 10 minutes |
| `level_s`, `level_step_max_deg`, `level_source` | camera levelling: first step after two stations, its largest step |
| `residual_front_n`, `residual_front_med_deg`, `residual_front_p90_deg` | the front cameras' dots, as the side cameras' residuals |
| `counts` | events: `pose_break_carried`, `pose_break_uncarried`, `jump_undone`, `acquired`, `locked`, `candidate_refused.<reason>`, `unlocked.<reason>` |

### Breakdowns

Each group: `n`, `med_deg`, `p90_deg`, and `dx_px`, `dy_px`, the median miss in pixels (where the fit puts the
station minus where the spot was), signed per image axis. A constant `dx`/`dy` is a bias; noise has a median near 0.

| Key | Grouped by |
|---|---|
| `by_camera` | camera id (0, 1 front; 2 left, 3 right on the Quest Pro) |
| `by_station`, `by_station_front` | station, side and front cameras apart |
| `by_station_camera` | `<station>@<camera>` |
| `by_region` | `<camera>:r<row>c<col>`, a 4 x 3 grid of each camera's image |
| `by_speed` | head turn rate, deg/s |
| `by_npx`, `by_peak` | spot size (pixels) and brightest pixel |

### Fits

- `timefit_camera`, `timefit_station_camera`: the miss as a constant offset plus a time offset,
  `miss = (bias_x_px, bias_y_px) - flow * tau`, where flow is how fast the spot crosses the image. `tau_ms` is the time
  offset left in that camera's sightings; `flow_med_pxs` the median flow.
- `timefit_minutes`: per minute of side-camera sightings, `tau_ms` and the applied delay `applied_ms`. The true delay is
  about `applied_ms - tau_ms` (checked by replaying with a fixed delay: the per-minute true delays come out the same).
- `station_offset`: per station, the median of its sightings' misses as a 3D offset (reference frame, cm), side
  (`side_cm`) and front (`front_cm`) cameras apart, and the side cameras' median miss before and after moving the
  station by `side_cm`. Both groups showing the same offset means the station's place, not a camera.

### A tracker on the headset (`head_tracker`)

Ground truth for the alignment: a lighthouse tracker fixed to the headset. Recordings already hold every lighthouse
device's position (`B` lines, 10 a second). The replay puts each one in headset space with the transform the driver
applies; a device that stays within 3 cm (median) of one place in the head's frame, under 40 cm from the head, is the
head's. Only positions while the head turns slower than 30 deg/s count, of one alignment (the one with the most of
them: a realignment, say after the lighthouse room changed, starts another), trimmed of misses over 3 times the median.
`pitch_p5_deg` ... `roll_p95_deg`: a vertical shift tells from the mount only if the head pitched or rolled.

- `devices`: every device's distance from the head and spread in the head's frame (controllers: tens of cm).
- `fit`: one least squares fit of the correction the transform needs to keep the tracker still on the head: a turn
  (`turn_yaw_deg`, `turn_tilt_deg`), a shift (`shift_mm`, about the tracker's mean place), the tracker's time against
  the head's (`lag_ms`) and its place on the headset (`mount_cm`, head frame). `rms_as_is_mm` and `rms_fitted_mm`: how
  far it wanders without and with the correction. A perfect alignment: no turn, no shift, both rms alike.
- `by_facing`: where the tracker appears against its mount with the transform as it is, by where the head faced
  (45 deg bins of the reference frame, `stations` gives their bearings), in the head's frame: right, up, forward (mm).
  This is what the controllers near the head show as a bias in that facing.
- `by_minute`: the same miss per minute, reference frame (mm): whether it drifts.

The tracker's own tracking (occlusion, its calibration) counts as truth here: what the fit finds is the alignment
against the lighthouse system, which is what the controllers follow. Checked by adding a synthetic head tracker to a
recording: exact, the fit finds nothing (0.6 mm rms); moved by 1 deg and 1 cm, it finds -1.006 deg and the mount.
First real one (2026-12-26 18:06, 4.5 min after openhouse's room change): 4.8 mm rms as is, a correction of 0.3 deg
and 4-5 mm would take it to 3.5 mm.

## tools/bench.py

Replays every recording (both formats) and prints the key figures against a baseline:

```
python tools/bench.py --write              # this build's figures become the baseline
python tools/bench.py                      # a later build against it
python tools/bench.py --flag=--no-refine   # with an extra replay option
python tools/bench.py --no-front --detail  # without the front cameras; per camera and station
```

Defaults: recordings from `%LOCALAPPDATA%\LHSync\recordings`, `%LOCALAPPDATA%\LHSync\recordings-kept` and
`%LOCALAPPDATA%\QuestLHSync\recordings`, results in
`build\bench\run` (each recording's metrics and events, and `summary.json`), the baseline `build\bench\baseline.json`,
3 replays at once. `--replay` takes another `lhsync_replay` (copy one aside to compare two builds while rebuilding);
`--only <text>` limits the recordings. A recording without a lock has no figures. Results stay under `build\`.

To compare two runs directly:

```
python -c "import json,sys; sys.path.insert(0,'tools'); import bench; a=json.load(open('build/bench/A/summary.json'))['recordings']; b=json.load(open('build/bench/B/summary.json'))['recordings']; print('\n'.join(bench.table(b, a)))"
```

## Simulator scenarios

`python tools/run_scenarios.py --sim <lhsync_sim>` runs `tests/scenarios/scenarios.py` on each rig and compares with
`tests/scenarios/baseline.json` (`--only <text>`, `--write` to update; with `--only` only those entries change). Has
ground truth (`error_*_cm`). LHSync QPro additions:

- Host event `trickle`: `rate_hz` nearly still head poses a second for `duration_s` (a streamer whose stream is down),
  then the real pose again with the moves made meanwhile.
- Commands `lock_off` / `lock_on` (the alignment lock) and `refine_off` / `refine_on` (station refinement).

## Recipes

- **Is a change better?** `bench.py --write` on the old build, `bench.py` on the new one; scenarios must match.
- **Lock or refinement on and off:** `--no-lock`, `--no-refine`; compare `--xf` files to see how far the applied
  alignment moved.
- **Pose delay:** replay with `--pose-delay 15` and read `timefit_minutes` (true delay = 15 - `tau_ms`); write those as
  a `--pose-delay-file` to replay with the true delay per minute (an upper bound of what better timing can give).
- **A station's place:** `station_offset` shows it; `--station-offset` replays with it moved; take one session's
  offsets into another to see whether they hold.
- **Is the alignment right?** Record with a tracker fixed to the headset; `head_tracker` (or `bench.py --detail`)
  gives the error by facing and the correction that would remove it.
- **A moment the user felt:** a format 2 recording's name is its start time (`20261224-212730`: 21:27:30); events
  and metrics count from its first input, so a clock time is that many seconds in. `--stop` ends the replay there; the
  `--events` lines around it show what the engine did.
