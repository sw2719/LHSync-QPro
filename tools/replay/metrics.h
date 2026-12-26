// Replay metrics without ground truth (lhsync_replay --metrics): lock, acquisitions, sighting residuals, the applied
// transform against a fit of the rays on both sides, jitter, clock mapping steps, pose delay, level.
// LHSync QPro: and the residuals broken down by camera, station, image region, head turn speed, spot size and peak,
// with the miss in pixels (predicted minus seen); the front cameras' dots apart; counts of pose breaks, undone jumps,
// refused candidates and unlocks by reason; the spread of the pose delay estimates; a tracker on the headset against
// the applied transform (head_tracker).
#pragma once
#include <map>
#include <string>
#include <vector>

#include "core/engine/probe.h"
#include "core/engine/transform.h"
#include "core/util/json.h"
#include "core/util/event.h"

namespace lhsync {

class ReplayMetrics {
 public:
  explicit ReplayMetrics(EngineCore *core);
  void OnStations(double t, size_t count);
  void OnClockSample(double headset_s);
  void OnEvent(const Event &e);
  // After each Tick at t; step: the Tick ran a solver step; xf: the transform the Tick gave the lighthouse devices.
  void OnTick(double t, bool step, const Transform &xf);
  // LHSync QPro: a lighthouse device's raw position at t (as Engine::OnBodyPose gets it), for head_tracker.
  void OnBody(int dev, double t, V3 raw);
  // Computes the metrics and writes them as one JSON object. t0, t1: first and last input time of the recording.
  bool Write(const std::string &path, double t0, double t1);

 private:
  struct Ray {
    double t;
    V3 o, d;
    bool bright;
    double w;
    int cam = 0;           // LHSync QPro: the rest
    float px = 0, py = 0;  // pixel (CameraRig::Ray's)
    int npx = 0, peak = 0;
    bool front = false;
    M3 R_head;
    float vx = 0, vy = 0;  // image flow (px/s)
  };
  struct Tick { double t; bool locked, applied; X4 x; bool head; V3 at; double delay = 0; };  // delay: pose delay (s)
  struct Step {
    double t;
    bool has_x, locked;
    X4 x;
    int resets, brk;
    std::vector<V3> S, Z;
    std::vector<std::string> keys;  // LHSync QPro: the stations' keys, as S
  };
  EngineCore *core_;
  std::vector<Ray> rays_;
  std::vector<Tick> ticks_;
  std::vector<Step> steps_;
  double t_two_ = -1;      // first time two or more stations were listed
  double t_clock0_ = -1;   // first clock sample
  double clock_max_ms_ = -1;
  bool clock_has_ = false;
  ClockSync clock_prev_;
  double learned_t_ = -1, learned_ms_ = 0;
  double level_t_ = -1, level_step_max_ = 0;
  int level_steps_ = 0;
  // LHSync QPro: event counts (by reason where the event has one) and the pose delay estimates (t, ms).
  std::map<std::string, int> counts_;
  std::vector<std::pair<double, double>> delays_;
  // LHSync QPro, head_tracker: devices' raw positions waiting for the head poses of their time; each one with the head
  // pose (headset space), the head's turn rate (deg/s), the device where the transform put it, the applied alignment.
  struct Body { double t; int dev; V3 raw; };
  struct Trk {
    double t;
    int dev;
    V3 q, p;  // the device and the head, headset space
    M3 R;     // head rotation
    double w;
    X4 x;     // the applied alignment (reference frame to headset space)
    bool has_x;
    int resets;  // the solver's resets() then: one alignment from its acquisition on
  };
  std::vector<Body> body_wait_;
  std::vector<Trk> trk_;
  void WriteHeadTracker(JsonWriter &w) const;
  V3 Target(const Tick *tk) const;
  const Tick *TickAt(double t) const;
};

// Level metrics of a gravity replay from its "I gravity" lines: time from the first W line to the first applied fit,
// the largest step between applied fits (deg), the source at the end.
class GravityMetrics {
 public:
  void OnWindow(double t);
  void OnFit(double t, double tx_deg, double tz_deg, int state);
  bool Write(const std::string &path) const;

 private:
  double t_first_w_ = -1, t_apply_ = -1, step_max_ = 0, last_tx_ = 0, last_tz_ = 0;
  bool have_ = false;
  long fits_ = 0, applied_ = 0;
};

}  // namespace lhsync
