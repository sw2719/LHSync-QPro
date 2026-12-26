#include "tools/replay/metrics.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "core/util/json.h"
#include "core/util/strings.h"

namespace lhsync {

namespace {

constexpr double kReplaced = 0.10;   // m at the target point: a replaced alignment this far off counts as wrong
constexpr double kAhead = 2.0;       // m: the target point lies this far ahead of the head, at head height
constexpr double kHindHalf = 150.0;  // s of rays on each side of a hindsight fit
constexpr double kHindEvery = 10.0;  // s between hindsight fits
constexpr double kClockSkip = 60.0;  // s after the first clock sample before clock steps count
constexpr size_t kJitterTicks = 20;  // ticks of a jitter window (1 s at 20 Hz)
constexpr double kFastLo = 30.0, kFastHi = 60.0;  // deg/s: head turn rates of the fast residual
// LHSync QPro: the breakdowns. Image regions: kRegionCols x kRegionRows of each camera's image. Pose delay spread:
// per kDelayBin s of estimates, their standard deviation; the median of those.
constexpr int kRegionCols = 4, kRegionRows = 3;
constexpr double kDelayBin = 600.0;  // s
const double kSpeedEdges[] = {0, 20, 40, 60};
const int kNpxEdges[] = {1, 4, 9, 17, 1 << 30};
const int kPeakEdges[] = {0, 200, 230, 250, 256};
// LHSync QPro, head_tracker: a lighthouse device worn on the headset. Its positions while the head turns slower than
// kTrkTurn deg/s; a device whose place in the head's frame stays within kTrkSpread m (median) of its median, under
// kTrkNear m from the head, with kTrkMin such positions or more, is the head's. Its speed from the positions on each
// side kTrkVelSpan s apart or less. Facings in kTrkFacing deg bins (reference frame), minutes of kTrkMinute s.
constexpr double kTrkTurn = 30.0;
constexpr double kTrkSpread = 0.03;
constexpr double kTrkNear = 0.4;
constexpr size_t kTrkMin = 100;
constexpr double kTrkVelSpan = 0.3;
constexpr int kTrkFacing = 45;
constexpr double kTrkMinute = 60.0;
// The fit takes the positions of the alignment (solver reset) with the most of them, then kTrkRounds times drops those
// missing by more than kTrkTrim times the median miss (at least kTrkTrimMin m) and fits again.
constexpr int kTrkRounds = 4;
constexpr double kTrkTrim = 3.0;
constexpr double kTrkTrimMin = 0.005;

V3 ApplyX(const X4 &x, V3 p) { return Ry(x[0]) * p + V3{x[1], x[2], x[3]}; }
V3 InvX(const X4 &x, V3 q) { return Ry(-x[0]) * (q - V3{x[1], x[2], x[3]}); }
// Distance (m) between where b and a put the point that a puts at q.
double DiffAt(const X4 &a, const X4 &b, V3 q) { return norm(ApplyX(b, InvX(a, q)) - q); }

// Nearest-rank percentile; NaN when empty.
double Pct(std::vector<double> v, double p) {
  if (v.empty()) return NAN;
  size_t k = (size_t)std::min<double>((double)(v.size() - 1), std::floor(p * (double)(v.size() - 1) + 0.5));
  std::nth_element(v.begin(), v.begin() + (long)k, v.end());
  return v[k];
}

const std::string *FieldOf(const Event &e, const char *key) {
  for (const Field &f : e.fields)
    if (f.key && std::strcmp(f.key, key) == 0) return &f.value;
  return nullptr;
}

void NumOrNull(JsonWriter &w, const char *key, double v, double scale = 1e3) {
  w.Key(key);
  if (std::isfinite(v)) w.Num(std::round(v * scale) / scale);
  else w.Null();
}

bool WriteFile(const std::string &path, const std::string &text) {
  FILE *f = std::fopen(path.c_str(), "wb");
  if (!f) return false;
  std::fwrite(text.data(), 1, text.size(), f);
  std::fputc('\n', f);
  std::fclose(f);
  return true;
}

}  // namespace

ReplayMetrics::ReplayMetrics(EngineCore *core) : core_(core) {
  rays_.reserve(1 << 18);
  EngineProbe::OnSighting(*core_, [this](const ProbeSighting &s) {
    Ray r{s.t, s.o, s.d, s.bright, s.head_deg_s};
    r.cam = s.cam;
    r.px = (float)s.px;
    r.py = (float)s.py;
    r.npx = s.npx;
    r.peak = s.peak;
    r.front = s.front;
    r.R_head = s.R_head;
    r.vx = (float)s.vx;
    r.vy = (float)s.vy;
    rays_.push_back(r);
  });
}

void ReplayMetrics::OnStations(double t, size_t count) {
  if (t_two_ < 0 && count >= 2) t_two_ = t;
}

void ReplayMetrics::OnClockSample(double hs) {
  ClockSync now = EngineProbe::Clock(*core_);
  double pc_now, pc_prev;
  if (!now.Map(hs, pc_now)) return;
  if (t_clock0_ < 0) t_clock0_ = pc_now;
  // The mapping's change since the previous sample, at this sample's headset time.
  if (clock_has_ && pc_now - t_clock0_ >= kClockSkip && clock_prev_.Map(hs, pc_prev))
    clock_max_ms_ = std::max(clock_max_ms_, std::fabs(pc_now - pc_prev) * 1e3);
  clock_prev_ = now;
  clock_has_ = true;
}

void ReplayMetrics::OnEvent(const Event &e) {
  if (!e.code) return;
  {  // LHSync QPro: counts
    std::string code = e.code;
    if (code == "head.pose_break") {
      const std::string *v = FieldOf(e, "carried");
      counts_[v && *v == "true" ? "pose_break_carried" : "pose_break_uncarried"]++;
    } else if (code == "align.jump_undone" || code == "align.acquired" || code == "align.locked") {
      counts_[code.substr(6)]++;
    } else if (code == "align.candidate_refused" || code == "align.unlocked") {
      const std::string *v = FieldOf(e, "reason");
      counts_[code.substr(6) + "." + (v ? *v : std::string("none"))]++;
    } else if (code == "timing.estimate") {
      if (const std::string *v = FieldOf(e, "pose_delay_ms")) delays_.push_back({e.t, std::atof(v->c_str())});
    }
  }
  if (std::strcmp(e.code, "timing.estimate") == 0 && learned_t_ < 0) {
    learned_t_ = e.t;
    if (const std::string *v = FieldOf(e, "pose_delay_ms")) learned_ms_ = std::atof(v->c_str());
  } else if (std::strcmp(e.code, "level.step") == 0) {
    if (level_t_ < 0) level_t_ = e.t;
    level_steps_++;
    if (const std::string *v = FieldOf(e, "step_deg")) level_step_max_ = std::max(level_step_max_, std::fabs(std::atof(v->c_str())));
  }
}

void ReplayMetrics::OnBody(int dev, double t, V3 raw) { body_wait_.push_back({t, dev, raw}); }

void ReplayMetrics::OnTick(double t, bool step, const Transform &xf) {
  Tick tk{};
  tk.t = t;
  tk.locked = EngineProbe::Locked(*core_);
  tk.applied = EngineProbe::Applied(*core_, tk.x);
  tk.delay = EngineProbe::PoseDelay(*core_);
  double th;
  const PoseHistory &ph = EngineProbe::poses(*core_);
  V3 head;
  if (ph.Latest(head, &th)) {
    M3 R;
    V3 p;
    if (ph.At(th, R, p)) {
      V3 fw = R * V3{0, 0, -1};
      double n = std::hypot(fw.x, fw.z);
      tk.at = n > 1e-6 ? head + V3{fw.x / n * kAhead, 0, fw.z / n * kAhead} : head + V3{0, 0, -kAhead};
      tk.head = true;
    }
  }
  ticks_.push_back(tk);
  // LHSync QPro: devices' positions whose head poses have come, where the transform puts them
  if (!body_wait_.empty()) {
    double tl;
    V3 hl;
    bool have = ph.Latest(hl, &tl);
    size_t keep = 0;
    for (const Body &b : body_wait_) {
      if (have && b.t > tl) {
        body_wait_[keep++] = b;
        continue;
      }
      M3 R;
      V3 p;
      double w;
      if (!have || !xf.active || !ph.At(b.t, R, p) || !ph.Speed(b.t, w)) continue;
      trk_.push_back({b.t, b.dev, ToM3(xf.q) * b.raw + xf.t, p, R, w, tk.x, tk.applied,
                      EngineProbe::solver(*core_).resets()});
    }
    body_wait_.resize(keep);
  }
  if (!step) return;
  const Solver &s = EngineProbe::solver(*core_);
  Step st;
  st.t = t;
  st.has_x = s.has_x();
  st.x = s.x();
  st.locked = tk.locked;
  st.resets = s.resets();
  st.brk = EngineProbe::PoseBreaks(*core_);
  s.Stations(st.keys, st.S, st.Z);
  steps_.push_back(std::move(st));
}

const ReplayMetrics::Tick *ReplayMetrics::TickAt(double t) const {
  auto it = std::lower_bound(ticks_.begin(), ticks_.end(), t, [](const Tick &a, double v) { return a.t < v; });
  if (it == ticks_.end()) return ticks_.empty() ? nullptr : &ticks_.back();
  return &*it;
}

V3 ReplayMetrics::Target(const Tick *tk) const {
  if (tk && tk->head) return tk->at;
  return V3{0, 1.6, -kAhead};
}

// LHSync QPro: a tracker worn on the headset, against the applied transform (one alignment: the one with the most
// positions; trimmed, kTrkRounds). The transform puts each lighthouse device
// in headset space; a device fixed to the headset then stays at one place c in the head's frame: q = p + R c. What the
// alignment gets wrong moves it as the head turns. One linear least squares fit over the slow positions: q + w x (q - m)
// + t + tau v = p + R c, w a small turn and t a shift of the transform about m (the positions' mean), tau the device's
// time against the head's (v its speed), c its place on the headset. "fit": w (deg), t (mm), tau (ms), c (cm), the rms
// before (c and tau alone) and after. "by_facing" and "by_minute": the miss q + tau v - p - R c with w = t = 0, the
// first in the head's frame (right, up, forward; mm, medians), by where the head faced (deg in the reference frame,
// from -z toward +x; "stations": their bearings from the head's mean place), the second in the reference frame by
// minute.
void ReplayMetrics::WriteHeadTracker(JsonWriter &w) const {
  w.Key("head_tracker").BeginObject();
  std::map<int, std::vector<size_t>> all;
  for (size_t i = 0; i < trk_.size(); i++) all[trk_[i].dev].push_back(i);
  int best = -1;
  double best_sp = 1e9;
  w.Key("devices").BeginObject();
  for (auto &kv : all) {
    std::vector<double> lx, ly, lz;
    std::vector<V3> ls;
    for (size_t i : kv.second) {
      const Trk &s = trk_[i];
      if (!(s.w < kTrkTurn)) continue;
      V3 l = T(s.R) * (s.q - s.p);
      ls.push_back(l);
      lx.push_back(l.x); ly.push_back(l.y); lz.push_back(l.z);
    }
    if (ls.empty()) continue;
    V3 med{Pct(lx, 0.5), Pct(ly, 0.5), Pct(lz, 0.5)};
    std::vector<double> dev;
    for (V3 l : ls) dev.push_back(norm(l - med));
    double sp = Pct(dev, 0.5);
    w.Key(std::to_string(kv.first).c_str()).BeginObject();
    w.Key("n").Int((int64_t)ls.size());
    NumOrNull(w, "from_head_cm", norm(med) * 100, 10);
    NumOrNull(w, "spread_cm", sp * 100, 10);
    w.EndObject();
    if (ls.size() >= kTrkMin && norm(med) < kTrkNear && sp < kTrkSpread && sp < best_sp) {
      best = kv.first;
      best_sp = sp;
    }
  }
  w.EndObject();
  w.Key("found").Bool(best >= 0);
  if (best < 0) {
    w.EndObject();
    return;
  }
  w.Key("device").Int(best);
  // The slow positions with a speed, of the alignment with the most of them.
  std::map<int, int> per_reset;
  for (size_t i : all.at(best))
    if (trk_[i].w < kTrkTurn && trk_[i].has_x) per_reset[trk_[i].resets]++;
  int reset = -1, most = 0;
  for (auto &kv : per_reset)
    if (kv.second > most) { most = kv.second; reset = kv.first; }
  std::vector<size_t> ix;
  for (size_t i : all.at(best))
    if (trk_[i].resets == reset && trk_[i].has_x) ix.push_back(i);
  std::vector<size_t> use;
  std::vector<V3> vel;
  for (size_t k = 0; k < ix.size(); k++) {
    const Trk &s = trk_[ix[k]];
    if (!(s.w < kTrkTurn) || k == 0 || k + 1 == ix.size()) continue;
    const Trk &a = trk_[ix[k - 1]], &b = trk_[ix[k + 1]];
    if (!(b.t - a.t > 0 && b.t - a.t <= kTrkVelSpan)) continue;
    use.push_back(ix[k]);
    vel.push_back((b.q - a.q) * (1 / (b.t - a.t)));
  }
  w.Key("n").Int((int64_t)use.size());
  if (use.size() < kTrkMin) {
    w.EndObject();
    return;
  }
  V3 m{};
  for (size_t i : use) m += trk_[i].q;
  m = m * (1.0 / (double)use.size());
  // Unknowns w (3), t (3), c (3), tau (1); rows q + w x a + t + tau v - R c = p, a = q - m: -[a]x w + t - R c + tau v =
  // p - q. full: all ten; else c and tau only (the transform as it is).
  std::vector<char> keep(use.size(), 1);
  auto solve = [&](bool full, double out[10]) {
    double N[10][11] = {};
    for (size_t n = 0; n < use.size(); n++) {
      if (!keep[n]) continue;
      const Trk &s = trk_[use[n]];
      V3 a = s.q - m, v = vel[n], rhs = s.p - s.q;
      double ax[3][3] = {{0, -a.z, a.y}, {a.z, 0, -a.x}, {-a.y, a.x, 0}};
      double bv[3] = {rhs.x, rhs.y, rhs.z}, vv[3] = {v.x, v.y, v.z};
      for (int i = 0; i < 3; i++) {
        double row[10] = {};
        for (int j = 0; j < 3; j++) {
          row[j] = full ? -ax[i][j] : 0;
          row[3 + j] = full ? (i == j ? 1.0 : 0.0) : 0;
          row[6 + j] = -s.R.m[i][j];
        }
        row[9] = vv[i];
        for (int r = 0; r < 10; r++) {
          for (int c = 0; c < 10; c++) N[r][c] += row[r] * row[c];
          N[r][10] += row[r] * bv[i];
        }
      }
    }
    for (int r = 0; r < 10; r++) N[r][r] += 1e-9;
    for (int i = 0; i < 10; i++) {  // Gauss-Jordan
      int p = i;
      for (int r = i + 1; r < 10; r++)
        if (std::fabs(N[r][i]) > std::fabs(N[p][i])) p = r;
      for (int c = 0; c < 11; c++) std::swap(N[i][c], N[p][c]);
      for (int r = 0; r < 10; r++) {
        if (r == i || N[i][i] == 0) continue;
        double f = N[r][i] / N[i][i];
        for (int c = 0; c < 11; c++) N[r][c] -= f * N[i][c];
      }
    }
    for (int i = 0; i < 10; i++) out[i] = N[i][i] != 0 ? N[i][10] / N[i][i] : 0;
  };
  auto miss = [&](const double g[10], size_t n) {
    V3 wv{g[0], g[1], g[2]}, tv{g[3], g[4], g[5]}, c{g[6], g[7], g[8]};
    const Trk &s = trk_[use[n]];
    return norm(s.q + cross(wv, s.q - m) + tv + vel[n] * g[9] - s.p - s.R * c);
  };
  auto rms = [&](const double g[10]) {
    double s2 = 0;
    int k = 0;
    for (size_t n = 0; n < use.size(); n++)
      if (keep[n]) { double e = miss(g, n); s2 += e * e; k++; }
    return k ? std::sqrt(s2 / k) : NAN;
  };
  // Trimmed: the misses of the full fit decide which positions count; the fit as it is takes the same ones.
  double g0[10], g[10];
  for (int round = 0; round < kTrkRounds; round++) {
    solve(true, g);
    std::vector<double> e;
    for (size_t n = 0; n < use.size(); n++)
      if (keep[n]) e.push_back(miss(g, n));
    double lim = std::max(kTrkTrim * Pct(e, 0.5), kTrkTrimMin);
    for (size_t n = 0; n < use.size(); n++) keep[n] = miss(g, n) < lim;
  }
  solve(true, g);
  solve(false, g0);
  {
    std::vector<double> pitch, roll;
    int k = 0;
    for (size_t n = 0; n < use.size(); n++) {
      if (!keep[n]) continue;
      const Trk &s = trk_[use[n]];
      V3 fw = s.R * V3{0, 0, -1};
      pitch.push_back(std::asin(std::max(-1.0, std::min(1.0, fw.y))) * kDeg);
      roll.push_back(std::asin(std::max(-1.0, std::min(1.0, s.R.m[1][0]))) * kDeg);
      k++;
    }
    w.Key("kept").Int(k);
    // A vertical shift tells from the mount only as the head pitches or rolls.
    NumOrNull(w, "pitch_p5_deg", Pct(pitch, 0.05), 10);
    NumOrNull(w, "pitch_p95_deg", Pct(pitch, 0.95), 10);
    NumOrNull(w, "roll_p5_deg", Pct(roll, 0.05), 10);
    NumOrNull(w, "roll_p95_deg", Pct(roll, 0.95), 10);
  }
  w.Key("fit").BeginObject();
  NumOrNull(w, "rms_as_is_mm", rms(g0) * 1000, 10);
  NumOrNull(w, "rms_fitted_mm", rms(g) * 1000, 10);
  NumOrNull(w, "turn_yaw_deg", g[1] * kDeg, 1000);
  NumOrNull(w, "turn_tilt_deg", std::hypot(g[0], g[2]) * kDeg, 1000);
  w.Key("shift_mm").BeginArray();
  for (int i = 3; i < 6; i++) w.Num(std::round(g[i] * 1e4) / 10);
  w.EndArray();
  NumOrNull(w, "lag_ms", g[9] * 1000, 10);
  w.Key("mount_cm").BeginArray();
  for (int i = 6; i < 9; i++) w.Num(std::round(g[i] * 1e3) / 10);
  w.EndArray();
  w.EndObject();
  // The misses with the transform as it is (c and tau from the full fit).
  V3 c{g[6], g[7], g[8]};
  struct Bin { std::vector<double> r, u, f; };
  std::map<int, Bin> face;
  std::map<long, Bin> minute;
  V3 pm{};
  int npm = 0;
  double tfirst = trk_[use.front()].t;
  for (size_t n = 0; n < use.size(); n++) {
    const Trk &s = trk_[use[n]];
    V3 e = s.q + vel[n] * g[9] - s.p - s.R * c, h = T(s.R) * e;
    if (!s.has_x || !keep[n]) continue;
    V3 fw = Ry(-s.x[0]) * (s.R * V3{0, 0, -1});
    double ang = std::atan2(fw.x, -fw.z) * kDeg;
    if (ang < 0) ang += 360;
    Bin &b = face[(int)(ang / kTrkFacing) % (360 / kTrkFacing)];
    b.r.push_back(h.x); b.u.push_back(h.y); b.f.push_back(-h.z);
    V3 er = Ry(-s.x[0]) * e;
    Bin &mb = minute[(long)std::floor((s.t - tfirst) / kTrkMinute)];
    mb.r.push_back(er.x); mb.u.push_back(er.y); mb.f.push_back(er.z);
    pm += InvX(s.x, s.p);
    npm++;
  }
  auto mm = [&](const char *k, const std::vector<double> &v) { NumOrNull(w, k, Pct(v, 0.5) * 1000, 10); };
  w.Key("by_facing").BeginObject();
  for (auto &kv : face) {
    w.Key(Fmt("%03d-%03d", kv.first * kTrkFacing, (kv.first + 1) * kTrkFacing).c_str()).BeginObject();
    w.Key("n").Int((int64_t)kv.second.r.size());
    mm("right_mm", kv.second.r);
    mm("up_mm", kv.second.u);
    mm("forward_mm", kv.second.f);
    w.EndObject();
  }
  w.EndObject();
  w.Key("by_minute").BeginArray();
  for (auto &kv : minute) {
    w.BeginObject();
    w.Key("minute").Int(kv.first);
    w.Key("n").Int((int64_t)kv.second.r.size());
    mm("x_mm", kv.second.r);
    mm("y_mm", kv.second.u);
    mm("z_mm", kv.second.f);
    w.EndObject();
  }
  w.EndArray();
  if (npm > 0 && !steps_.empty()) {
    V3 hp = pm * (1.0 / npm);
    const Step &st = steps_.back();
    w.Key("stations").BeginObject();
    for (size_t k = 0; k < st.S.size(); k++) {
      V3 d = st.S[k] - hp;
      double ang = std::atan2(d.x, -d.z) * kDeg;
      if (ang < 0) ang += 360;
      NumOrNull(w, st.keys[k].c_str(), ang, 1);
    }
    w.EndObject();
  }
  w.EndObject();
}

bool ReplayMetrics::Write(const std::string &path, double t0, double t1) {
  // The time two stations were listed; a snapshot from before the first input counts from the start.
  const double two = t_two_ >= 0 ? std::max(t_two_, t0) : -1;
  // Lock.
  double t_lock = NAN, locked_s = 0, listed_s = 0;
  for (auto &s : steps_)
    if (s.locked && two >= 0 && s.t >= two) { t_lock = s.t; break; }
  for (size_t i = 1; i < ticks_.size(); i++) {
    double dt = ticks_[i].t - ticks_[i - 1].t;
    if (two < 0 || ticks_[i].t < two) continue;
    listed_s += dt;
    if (ticks_[i].locked) locked_s += dt;
  }
  // Acquisitions, and replaced alignments over kReplaced away (not across a pose break).
  int acq = 0, wrong = 0;
  double wrong_s = 0, last_reset_t = NAN;
  int last_brk = 0;
  X4 prev{};
  bool have_prev = false;
  for (size_t i = 0; i < steps_.size(); i++) {
    const Step &s = steps_[i];
    bool reset = i == 0 ? s.resets > 0 : s.resets != steps_[i - 1].resets;
    if (reset && s.has_x) {
      acq++;
      if (have_prev && s.brk == last_brk && DiffAt(prev, s.x, Target(TickAt(s.t))) > kReplaced) {
        wrong++;
        wrong_s += s.t - last_reset_t;
      }
      last_reset_t = s.t;
      last_brk = s.brk;
    }
    if (s.has_x) {
      prev = s.x;
      have_prev = true;
    }
  }
  // Sighting residuals after lock: bright sightings within GATE of a station under the fit of the next step. The side
  // cameras' only (the front cameras' dots go to their own figures and the breakdowns).
  CameraRig rig;
  RigTraits traits;
  const bool have_rig = core_->Rig(rig, traits);
  struct Res {
    double t;
    int cam;
    bool front;
    std::string key;
    double ang, w, dx, dy;  // deg, deg/s, px (predicted minus seen; NaN when it doesn't project)
    double vx, vy;          // image flow, px/s
    int region, npx, peak;  // region: row * kRegionCols + col, -1 unknown
  };
  std::vector<Res> all;
  std::vector<double> res, res_fast, res_front;
  // Per station: each sighting's miss as the vector from the station to the nearest point of the ray, turned back
  // into the reference frame (the alignment's yaw undone); for the station offsets below.
  struct Miss {
    V3 e, o, d, P;
    double yaw;
    bool front;
  };
  std::map<std::string, std::vector<Miss>> misses;
  {
    size_t si = 0;
    for (const Ray &a : rays_) {
      if (!a.bright) continue;
      while (si < steps_.size() && steps_[si].t < a.t) si++;
      if (si >= steps_.size()) break;
      const Step &s = steps_[si];
      if (!s.has_x || !s.locked || s.S.size() < 2) continue;
      std::vector<V3> P, Zq;
      Solver::Predict(s.x, s.S, s.Z, P, Zq);
      int k;
      double ang;
      Solver::Nearest(P, Zq, a.o, a.d, k, ang);
      if (!(ang < GATE)) continue;
      {
        V3 P0 = P[(size_t)k];
        V3 e = a.o + a.d * dot(P0 - a.o, a.d) - P0;
        misses[k >= 0 && k < (int)s.keys.size() ? s.keys[(size_t)k] : std::string("?")].push_back(
            {Ry(-s.x[0]) * e, a.o, a.d, P0, s.x[0], a.front});
      }
      if (a.front) res_front.push_back(ang);
      else {
        res.push_back(ang);
        if (a.w >= kFastLo && a.w < kFastHi) res_fast.push_back(ang);
      }
      Res r{a.t, a.cam, a.front, k >= 0 && k < (int)s.keys.size() ? s.keys[(size_t)k] : std::string("?"), ang, a.w, NAN, NAN,
            a.vx, a.vy, -1, a.npx, a.peak};
      if (have_rig && a.cam >= 0 && a.cam < kMaxCam && rig.cams[a.cam].valid) {
        const RigCamera &c = rig.cams[a.cam];
        if (c.w > 0 && c.h > 0) {
          int col = std::min(kRegionCols - 1, std::max(0, (int)(a.px * kRegionCols / c.w)));
          int row = std::min(kRegionRows - 1, std::max(0, (int)(a.py * kRegionRows / c.h)));
          r.region = row * kRegionCols + col;
        }
        V3 dc = T(a.R_head * c.R) * (P[(size_t)k] - a.o);
        if (dc.z > 0.05) {
          double u, v;
          c.lens.Distort(dc.x / dc.z, dc.y / dc.z, u, v);
          r.dx = c.lens.cx + c.lens.fx * u / c.ir_scale - a.px;
          r.dy = c.lens.cy + c.lens.fy * v / c.ir_scale - a.py;
        }
      }
      all.push_back(std::move(r));
    }
  }
  // Jitter of the applied transform: 1 s windows while locked, rms spread of the target point (mm).
  std::vector<double> jit;
  for (size_t i = 0; i + kJitterTicks < ticks_.size(); i += kJitterTicks) {
    bool ok = true;
    for (size_t j = i; j <= i + kJitterTicks && ok; j++) ok = ticks_[j].locked && ticks_[j].applied;
    if (!ok) continue;
    V3 L = InvX(ticks_[i].x, Target(&ticks_[i]));
    V3 m{};
    std::vector<V3> pts;
    for (size_t j = i; j <= i + kJitterTicks; j++) {
      pts.push_back(ApplyX(ticks_[j].x, L));
      m += pts.back();
    }
    m = m * (1.0 / (double)pts.size());
    double s2 = 0;
    for (auto &p : pts) s2 += dot(p - m, p - m);
    jit.push_back(std::sqrt(s2 / (double)pts.size()) * 1000);
  }
  // Hindsight: every kHindEvery s while locked, a fit of the bright rays within kHindHalf s on both sides (same pose
  // segment); the applied transform against it at the target point (cm).
  std::vector<double> hind;
  {
    std::vector<const Ray *> br;
    for (auto &a : rays_)
      if (a.bright && !a.front) br.push_back(&a);  // LHSync QPro: the side cameras' only, as before the front dots
    double last = -1e18;
    for (size_t i = 0; i < steps_.size(); i++) {
      const Step &s = steps_[i];
      if (!s.locked || !s.has_x || s.t - last < kHindEvery || s.S.size() < 2) continue;
      last = s.t;
      double a0 = s.t - kHindHalf, a1 = s.t + kHindHalf;
      for (size_t j = i; j-- > 0;)
        if (steps_[j].brk != s.brk) { a0 = std::max(a0, steps_[j].t); break; }
      for (size_t j = i; j < steps_.size(); j++)
        if (steps_[j].brk != s.brk) { a1 = std::min(a1, steps_[j].t - 1); break; }
      std::vector<V3> O, D;
      auto lo = std::lower_bound(br.begin(), br.end(), a0, [](const Ray *r, double t) { return r->t < t; });
      for (auto it = lo; it != br.end() && (*it)->t <= a1; ++it) {
        O.push_back((*it)->o);
        D.push_back((*it)->d);
      }
      X4 h;
      bool cond = false;
      if (!EngineProbe::FitRays(*core_, O, D, s.x, s.S, s.Z, h, cond) || !cond) continue;
      const Tick *tk = TickAt(s.t);
      if (tk && tk->applied) hind.push_back(DiffAt(h, tk->x, Target(tk)) * 100);
    }
  }

  JsonWriter w(1);
  w.BeginObject();
  NumOrNull(w, "recording_s", t1 - t0, 1e1);
  NumOrNull(w, "stations_listed_s", two >= 0 ? two - t0 : NAN, 1e2);
  NumOrNull(w, "lock_s", two >= 0 ? t_lock - two : NAN, 1e2);
  NumOrNull(w, "locked_share", listed_s > 0 ? locked_s / listed_s : NAN, 1e4);
  w.Key("acquisitions").Int(acq);
  w.Key("replaced_10cm").Int(wrong);
  NumOrNull(w, "replaced_10cm_s", wrong_s, 1e1);
  w.Key("residual_n").Int((int64_t)res.size());
  NumOrNull(w, "residual_med_deg", Pct(res, 0.5), 1e4);
  NumOrNull(w, "residual_p90_deg", Pct(res, 0.9), 1e4);
  NumOrNull(w, "residual_fast_med_deg", Pct(res_fast, 0.5), 1e4);
  w.Key("hindsight_n").Int((int64_t)hind.size());
  NumOrNull(w, "hindsight_med_cm", Pct(hind, 0.5), 1e3);
  NumOrNull(w, "hindsight_p90_cm", Pct(hind, 0.9), 1e3);
  NumOrNull(w, "jitter_p95_mm", Pct(jit, 0.95), 1e3);
  NumOrNull(w, "clock_step_max_ms", clock_max_ms_ >= 0 ? clock_max_ms_ : NAN, 1e3);
  NumOrNull(w, "pose_delay_ms", EngineProbe::PoseDelay(*core_) * 1e3, 1e2);
  NumOrNull(w, "pose_delay_learned_ms", learned_t_ >= 0 ? learned_ms_ : NAN, 1e2);
  NumOrNull(w, "pose_delay_learned_s", learned_t_ >= 0 ? learned_t_ - t0 : NAN, 1e1);
  NumOrNull(w, "level_s", level_t_ >= 0 && two >= 0 ? level_t_ - two : NAN, 1e1);
  NumOrNull(w, "level_step_max_deg", level_steps_ ? level_step_max_ : NAN, 1e3);
  w.Key("level_source").Str(level_steps_ ? "cameras" : "none");

  // LHSync QPro: the front cameras' dots, the breakdowns, the counts and the pose delay spread.
  w.Key("residual_front_n").Int((int64_t)res_front.size());
  NumOrNull(w, "residual_front_med_deg", Pct(res_front, 0.5), 1e4);
  NumOrNull(w, "residual_front_p90_deg", Pct(res_front, 0.9), 1e4);
  // A group of residuals: n, median, p90, and the median miss in pixels (signed, each axis).
  auto group = [&](const std::vector<const Res *> &g) {
    std::vector<double> a, dx, dy;
    for (const Res *r : g) {
      a.push_back(r->ang);
      if (std::isfinite(r->dx)) { dx.push_back(r->dx); dy.push_back(r->dy); }
    }
    w.BeginObject();
    w.Key("n").Int((int64_t)a.size());
    NumOrNull(w, "med_deg", Pct(a, 0.5), 1e4);
    NumOrNull(w, "p90_deg", Pct(a, 0.9), 1e4);
    NumOrNull(w, "dx_px", Pct(dx, 0.5), 1e2);
    NumOrNull(w, "dy_px", Pct(dy, 0.5), 1e2);
    w.EndObject();
  };
  auto by = [&](const char *name, auto keyof) {
    std::map<std::string, std::vector<const Res *>> m;
    for (const Res &r : all) {
      std::string k = keyof(r);
      if (!k.empty()) m[k].push_back(&r);
    }
    w.Key(name).BeginObject();
    for (auto &kv : m) {
      w.Key(kv.first.c_str());
      group(kv.second);
    }
    w.EndObject();
  };
  auto side = [](const Res &r) { return !r.front; };
  by("by_camera", [](const Res &r) { return std::to_string(r.cam); });
  by("by_station", [&](const Res &r) { return side(r) ? r.key : std::string(); });
  by("by_station_front", [](const Res &r) { return r.front ? r.key : std::string(); });
  by("by_region", [](const Res &r) {
    if (r.region < 0) return std::string();
    char b[32];
    std::snprintf(b, sizeof b, "%d:r%dc%d", r.cam, r.region / kRegionCols, r.region % kRegionCols);
    return std::string(b);
  });
  by("by_station_camera", [](const Res &r) { return r.key + "@" + std::to_string(r.cam); });
  by("by_speed", [&](const Res &r) {
    for (size_t i = 0; i + 1 < sizeof kSpeedEdges / sizeof *kSpeedEdges; i++)
      if (side(r) && r.w >= kSpeedEdges[i] && r.w < kSpeedEdges[i + 1])
        return Fmt("%02.0f-%02.0f", kSpeedEdges[i], kSpeedEdges[i + 1]);
    return std::string();
  });
  by("by_npx", [&](const Res &r) {
    for (size_t i = 0; i + 1 < sizeof kNpxEdges / sizeof *kNpxEdges; i++)
      if (side(r) && r.npx >= kNpxEdges[i] && r.npx < kNpxEdges[i + 1])
        return i + 2 < sizeof kNpxEdges / sizeof *kNpxEdges ? Fmt("%02d-%02d", kNpxEdges[i], kNpxEdges[i + 1] - 1)
                                                            : Fmt("%02d+", kNpxEdges[i]);
    return std::string();
  });
  by("by_peak", [&](const Res &r) {
    for (size_t i = 0; i + 1 < sizeof kPeakEdges / sizeof *kPeakEdges; i++)
      if (side(r) && r.peak >= kPeakEdges[i] && r.peak < kPeakEdges[i + 1])
        return Fmt("%03d-%03d", kPeakEdges[i], kPeakEdges[i + 1] - 1);
    return std::string();
  });
  // Per camera (and station at a camera): the miss as a constant offset (bx, by) plus a time offset tau, miss = (bx,
  // by) - flow * tau, by least squares, again without the points over 3 times the median distance from the first fit.
  // Offset (bx, by) and time offset tau of a group of residuals, as timefit below; false with under 30.
  auto solve3 = [&](std::vector<const Res *> g, double sol[3]) {
    sol[0] = sol[1] = sol[2] = NAN;
    for (int pass = 0; pass < 2 && g.size() >= 30; pass++) {
      double A[3][4] = {};
      for (const Res *r : g) {
        double jx[3] = {1, 0, -r->vx}, jy[3] = {0, 1, -r->vy};
        for (int i = 0; i < 3; i++) {
          for (int j = 0; j < 3; j++) A[i][j] += jx[i] * jx[j] + jy[i] * jy[j];
          A[i][3] += jx[i] * r->dx + jy[i] * r->dy;
        }
      }
      for (int i = 0; i < 3; i++) {
        int p = i;
        for (int j = i + 1; j < 3; j++)
          if (std::fabs(A[j][i]) > std::fabs(A[p][i])) p = j;
        if (std::fabs(A[p][i]) < 1e-12) return false;
        for (int j = 0; j < 4; j++) std::swap(A[i][j], A[p][j]);
        for (int j = 0; j < 3; j++) {
          if (j == i) continue;
          double f = A[j][i] / A[i][i];
          for (int l = 0; l < 4; l++) A[j][l] -= f * A[i][l];
        }
      }
      for (int i = 0; i < 3; i++) sol[i] = A[i][3] / A[i][i];
      if (pass == 1) break;
      std::vector<double> e;
      for (const Res *r : g) e.push_back(std::hypot(r->dx - sol[0] + r->vx * sol[2], r->dy - sol[1] + r->vy * sol[2]));
      double lim = 3 * Pct(e, 0.5);
      std::vector<const Res *> keep;
      for (size_t i = 0; i < g.size(); i++)
        if (e[i] <= lim) keep.push_back(g[i]);
      g.swap(keep);
    }
    return std::isfinite(sol[2]);
  };
  // Per minute, the side cameras: the time offset left in the applied pose delay, and the applied delay meanwhile.
  {
    std::map<long, std::vector<const Res *>> mins;
    for (const Res &r : all)
      if (!r.front && std::isfinite(r.dx) && std::isfinite(r.vx)) mins[(long)std::floor((r.t - t0) / 60)].push_back(&r);
    w.Key("timefit_minutes").BeginArray();
    for (auto &kv : mins) {
      double sol[3];
      if (kv.second.size() < 200 || !solve3(kv.second, sol)) continue;
      double d = 0;
      int nd = 0;
      for (const Res *r : kv.second) {
        const Tick *tk = TickAt(r->t);
        if (tk) { d += tk->delay; nd++; }
      }
      w.BeginObject();
      w.Key("min").Int(kv.first);
      w.Key("n").Int((int64_t)kv.second.size());
      NumOrNull(w, "tau_ms", sol[2] * 1e3, 1e2);
      NumOrNull(w, "applied_ms", nd ? d / nd * 1e3 : NAN, 1e2);
      w.EndObject();
    }
    w.EndArray();
  }
  auto timefit = [&](const char *name, auto keyof) {
    std::map<std::string, std::vector<const Res *>> m;
    for (const Res &r : all)
      if (std::isfinite(r.dx) && std::isfinite(r.vx)) {
        std::string k = keyof(r);
        if (!k.empty()) m[k].push_back(&r);
      }
    w.Key(name).BeginObject();
    for (auto &kv : m) {
      std::vector<const Res *> g = kv.second;
      double sol[3] = {NAN, NAN, NAN};
      std::vector<double> flow;
      for (const Res *r : g) flow.push_back(std::hypot(r->vx, r->vy));
      for (int pass = 0; pass < 2 && g.size() >= 30; pass++) {
        double A[3][4] = {};
        for (const Res *r : g) {
          double jx[3] = {1, 0, -r->vx}, jy[3] = {0, 1, -r->vy};
          for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 3; j++) A[i][j] += jx[i] * jx[j] + jy[i] * jy[j];
            A[i][3] += jx[i] * r->dx + jy[i] * r->dy;
          }
        }
        bool ok = true;
        for (int i = 0; i < 3 && ok; i++) {  // Gauss-Jordan with partial pivoting
          int p = i;
          for (int j = i + 1; j < 3; j++)
            if (std::fabs(A[j][i]) > std::fabs(A[p][i])) p = j;
          if (std::fabs(A[p][i]) < 1e-12) { ok = false; break; }
          for (int j = 0; j < 4; j++) std::swap(A[i][j], A[p][j]);
          for (int j = 0; j < 3; j++) {
            if (j == i) continue;
            double f = A[j][i] / A[i][i];
            for (int l = 0; l < 4; l++) A[j][l] -= f * A[i][l];
          }
        }
        if (!ok) break;
        for (int i = 0; i < 3; i++) sol[i] = A[i][3] / A[i][i];
        if (pass == 1) break;
        std::vector<double> e;
        for (const Res *r : g) e.push_back(std::hypot(r->dx - sol[0] + r->vx * sol[2], r->dy - sol[1] + r->vy * sol[2]));
        double lim = 3 * Pct(e, 0.5);
        std::vector<const Res *> keep;
        for (size_t i = 0; i < g.size(); i++)
          if (e[i] <= lim) keep.push_back(g[i]);
        g.swap(keep);
      }
      w.Key(kv.first.c_str()).BeginObject();
      w.Key("n").Int((int64_t)g.size());
      NumOrNull(w, "bias_x_px", sol[0], 1e2);
      NumOrNull(w, "bias_y_px", sol[1], 1e2);
      NumOrNull(w, "tau_ms", sol[2] * 1e3, 1e2);
      NumOrNull(w, "flow_med_pxs", Pct(flow, 0.5), 1e1);
      w.EndObject();
    }
    w.EndObject();
  };
  timefit("timefit_camera", [](const Res &r) { return std::to_string(r.cam); });
  timefit("timefit_station_camera", [](const Res &r) { return r.key + "@" + std::to_string(r.cam); });
  // Per station: the offset of its place (reference frame, cm) that best explains its sightings, each camera group on
  // its own (the median of each axis of the misses), and the side cameras' median miss before and after moving the
  // station by the side cameras' offset. A station placed off moves the sightings of every camera that sees it alike.
  w.Key("station_offset").BeginObject();
  for (auto &kv : misses) {
    std::vector<double> sx, sy, sz, fx, fy, fz;
    for (const Miss &m : kv.second) {
      (m.front ? fx : sx).push_back(m.e.x);
      (m.front ? fy : sy).push_back(m.e.y);
      (m.front ? fz : sz).push_back(m.e.z);
    }
    w.Key(kv.first.c_str()).BeginObject();
    w.Key("n_side").Int((int64_t)sx.size());
    w.Key("n_front").Int((int64_t)fx.size());
    V3 off{Pct(sx, 0.5), Pct(sy, 0.5), Pct(sz, 0.5)};
    auto vec = [&](const char *name, V3 v) {
      w.Key(name).BeginArray();
      for (double c : {v.x, v.y, v.z}) {
        if (std::isfinite(c)) w.Num(std::round(c * 1e4) / 1e2);
        else w.Null();
      }
      w.EndArray();
    };
    vec("side_cm", off);
    vec("front_cm", V3{Pct(fx, 0.5), Pct(fy, 0.5), Pct(fz, 0.5)});
    if (std::isfinite(off.x)) {
      std::vector<double> before, after;
      for (const Miss &m : kv.second) {
        if (m.front) continue;
        V3 P1 = m.P + Ry(m.yaw) * off;
        auto angle = [&](V3 P) {
          V3 u = P - m.o;
          double c = dot(u, m.d) / norm(u);
          return std::acos(std::max(-1.0, std::min(1.0, c))) * kDeg;
        };
        before.push_back(angle(m.P));
        after.push_back(angle(P1));
      }
      NumOrNull(w, "side_med_deg", Pct(before, 0.5), 1e4);
      NumOrNull(w, "side_med_moved_deg", Pct(after, 0.5), 1e4);
    }
    w.EndObject();
  }
  w.EndObject();
  WriteHeadTracker(w);
  w.Key("counts").BeginObject();
  for (auto &kv : counts_) w.Key(kv.first.c_str()).Int(kv.second);
  w.EndObject();
  {
    std::vector<double> v, sds;
    std::map<long, std::vector<double>> bins;
    for (auto &d : delays_) {
      v.push_back(d.second);
      bins[(long)std::floor((d.first - t0) / kDelayBin)].push_back(d.second);
    }
    for (auto &kv : bins) {
      if (kv.second.size() < 3) continue;
      double m = 0, s2 = 0;
      for (double x : kv.second) m += x;
      m /= (double)kv.second.size();
      for (double x : kv.second) s2 += (x - m) * (x - m);
      sds.push_back(std::sqrt(s2 / (double)kv.second.size()));
    }
    w.Key("pose_delay_estimates").Int((int64_t)v.size());
    NumOrNull(w, "pose_delay_p10_ms", Pct(v, 0.1), 1e2);
    NumOrNull(w, "pose_delay_p90_ms", Pct(v, 0.9), 1e2);
    NumOrNull(w, "pose_delay_sd10_ms", Pct(sds, 0.5), 1e2);
  }
  w.EndObject();
  return WriteFile(path, w.str());
}

void GravityMetrics::OnWindow(double t) {
  if (t_first_w_ < 0) t_first_w_ = t;
}

void GravityMetrics::OnFit(double t, double tx, double tz, int state) {
  fits_++;
  if (state != 0) return;
  applied_++;
  if (t_apply_ < 0) t_apply_ = t;
  if (have_) step_max_ = std::max(step_max_, std::hypot(tx - last_tx_, tz - last_tz_));
  last_tx_ = tx;
  last_tz_ = tz;
  have_ = true;
}

bool GravityMetrics::Write(const std::string &path) const {
  JsonWriter w(1);
  w.BeginObject();
  w.Key("gravity_fits").Int(fits_);
  w.Key("gravity_applied").Int(applied_);
  NumOrNull(w, "level_s", t_apply_ >= 0 && t_first_w_ >= 0 ? t_apply_ - t_first_w_ : NAN, 1e1);
  NumOrNull(w, "level_step_max_deg", have_ ? step_max_ : NAN, 1e3);
  NumOrNull(w, "level_tilt_end_deg", have_ ? std::hypot(last_tx_, last_tz_) : NAN, 1e3);
  w.Key("level_source").Str(have_ ? "imu" : "none");
  w.EndObject();
  return WriteFile(path, w.str());
}

}  // namespace lhsync
