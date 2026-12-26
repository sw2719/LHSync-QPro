// Solver: rays, stations, the step (acquisition schedule, lock, kept height, drift meter).
#include "core/solve/solver.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <unordered_map>

#include "core/math/linalg.h"
#include "core/solve/body.h"
#include "core/solve/constants.h"
#include "core/solve/identity.h"
#include "core/solve/rays.h"

namespace lhsync {

Solver::Solver(EmitFn emit, uint64_t seed, std::map<std::string, V3> fix)
    : fix_(std::move(fix)), emit_(std::move(emit)), rng_(seed) {}

void Solver::Reset(const X4 &x) {
  if (has_x_) {  // LHSync QPro: offsets learned under an alignment this far off may hold some of its error
    std::vector<std::string> keys;
    std::vector<V3> S, Z;
    Stations(keys, S, Z);
    if (Apart(x, x_, S) > kRefineKeep) ResetRefine();
  }
  x_ = x; has_x_ = true;
  resets_++;
  anchor_ = x; has_anchor_ = true;
  has_unc_ = false;
  id_said_.clear();
  last_id_ = -1e18;  // a new alignment: its stations' rotor periods are checked at the next step
  id_ok_ = id_bad_ = false;
  if (!locked_) lock_since_ = -1;  // a locked alignment only moves nearer than kLockApart: it stays locked
}

void Solver::Unlock(const char *reason) {
  if (locked_) emit_("align.unlocked", {FStr("reason", reason)});
  locked_ = false;
  lock_since_ = net_since_ = -1;
  net_in_ = net_view_ = 0;
}

void Solver::Refine(double now, const std::vector<std::string> &keys, const std::vector<V3> &S, const std::vector<V3> &Z) {
  Rays r = Bright(GetRays(std::max(now - WIN, since_)));
  std::vector<V3> P, Zq;
  Predict(x_, S, Z, P, Zq);
  const size_t ns = S.size();
  std::vector<std::array<double, 12>> A(ns);  // per station: 3x3 normal matrix and right side
  std::vector<int> cnt(ns, 0);
  std::vector<V3> sight(ns, V3{});  // sum of the directions from the head to the station
  for (auto &a : A) a.fill(0);
  const double sa = kRefineSigma / kDeg;  // rad
  const double gate = imu_level_ ? kRefineGate : INLIER;  // deg
  for (size_t n = 0; n < r.size(); n++) {
    int k;
    double ang;
    Nearest(P, Zq, r.O[n], r.D[n], k, ang);
    if (k < 0 || !(ang < gate)) continue;  // deg
    V3 u = P[(size_t)k] - r.O[n], d = r.D[n];
    double q = ang / kRefineCauchy, dist = norm(u), s = sa * dist, w = 1 / (1 + q * q) / (s * s);
    double M[3][3], dv[3] = {d.x, d.y, d.z}, uv[3] = {u.x, u.y, u.z};
    for (int i = 0; i < 3; i++)
      for (int j = 0; j < 3; j++) M[i][j] = (i == j ? 1.0 : 0.0) - dv[i] * dv[j];
    auto &a = A[(size_t)k];
    for (int i = 0; i < 3; i++) {
      double mu = 0;
      for (int j = 0; j < 3; j++) {
        a[i * 3 + j] += w * M[i][j];
        mu += M[i][j] * uv[j];
      }
      a[9 + i] -= w * mu;  // the offset moves the station by delta: residual M (u + delta)
    }
    cnt[(size_t)k]++;
    sight[(size_t)k] += d;
  }
  for (size_t k = 0; k < ns; k++)
    if (cnt[k] < kRefineMin) return;
  // Each station's delta (headset space), turned into the reference frame. The prior is on the whole offset (the one
  // held plus delta): along a station's line of sight, which a seated head barely changes, it stays where it is.
  std::vector<V3> dl(ns);
  const M3 back = Ry(-x_[0]), fwd = Ry(x_[0]);
  std::map<std::string, V3> held;
  {
    std::lock_guard<std::mutex> g(m_);
    held = s_off_;
  }
  const double pw = 1 / (kRefinePrior * kRefinePrior);
  for (size_t k = 0; k < ns; k++) {
    auto it = held.find(keys[k]);
    V3 o = it == held.end() ? V3{} : fwd * it->second;
    double ov[3] = {o.x, o.y, o.z};
    double m[3][4];
    for (int i = 0; i < 3; i++) {
      for (int j = 0; j < 3; j++) m[i][j] = A[k][i * 3 + j] + (i == j ? pw : 0.0);
      m[i][3] = A[k][9 + i] - pw * ov[i];
    }
    for (int i = 0; i < 3; i++) {  // Gauss-Jordan; the prior keeps it regular
      int p = i;
      for (int j = i + 1; j < 3; j++)
        if (std::fabs(m[j][i]) > std::fabs(m[p][i])) p = j;
      for (int j = 0; j < 4; j++) std::swap(m[i][j], m[p][j]);
      for (int j = 0; j < 3; j++) {
        if (j == i) continue;
        double f = m[j][i] / m[i][i];
        for (int l = 0; l < 4; l++) m[j][l] -= f * m[i][l];
      }
    }
    V3 dw{m[0][3] / m[0][0], m[1][3] / m[1][1], m[2][3] / m[2][2]};
    double sn = norm(sight[k]);
    if (sn > 0) {  // across the mean line of sight only; the part of the held offset along it goes too
      V3 s = sight[k] * (1 / sn);
      dw = dw - s * dot(dw + o, s);
    }
    dl[k] = back * dw;
    if (!std::isfinite(dl[k].x + dl[k].y + dl[k].z)) return;
  }
  // The part an alignment makes: a shift of all (the mean) and a turn of all about the vertical through their centre.
  V3 mean{}, c{};
  for (size_t k = 0; k < ns; k++) { mean += dl[k]; c += S[k]; }
  mean = mean * (1.0 / (double)ns);
  c = c * (1.0 / (double)ns);
  double num = 0, den = 0;
  std::vector<V3> tk(ns);
  for (size_t k = 0; k < ns; k++) {
    V3 rk = S[k] - c;
    tk[k] = V3{rk.z, 0, -rk.x};  // vertical axis cross rk
    dl[k] = dl[k] - mean;
    num += dot(tk[k], dl[k]);
    den += dot(tk[k], tk[k]);
  }
  double om = den > 1e-9 ? num / den : 0;
  std::vector<std::pair<std::string, V3>> said;
  bool say = false;
  {
    std::lock_guard<std::mutex> g(m_);
    for (size_t k = 0; k < ns; k++) {
      V3 &o = s_off_[keys[k]];
      o = o + (dl[k] - tk[k] * om) * kRefineGain;
      double n = norm(o);
      if (n > kRefineMax) o = o * (kRefineMax / n);
      auto it = refine_said_.find(keys[k]);
      if (it == refine_said_.end() || norm(o - it->second) >= kRefineSay) say = true;
    }
    if (say)
      for (size_t k = 0; k < ns; k++) {
        refine_said_[keys[k]] = s_off_[keys[k]];
        said.push_back({keys[k], s_off_[keys[k]]});
      }
  }
  for (auto &s : said)
    emit_("station.refined", {FStr("station", s.first), FNum("x_mm", s.second.x * 1000, 1),
                              FNum("y_mm", s.second.y * 1000, 1), FNum("z_mm", s.second.z * 1000, 1)});
}

bool Solver::Blind(double t0, int &in_view, int &seen) {
  in_view = seen = 0;
  if (!has_x_) return false;
  std::vector<std::string> keys;
  std::vector<V3> S, Z;
  Stations(keys, S, Z);
  if (S.empty()) return false;
  std::vector<int> c;
  Support(x_, S, Z, Bright(GetRays(t0)), INLIER, c);
  for (int v : c) seen += v;
  in_view = StationsInView(x_, S, Z, t0);
  return true;
}

int Solver::StationsInView(const X4 &x, const std::vector<V3> &S, const std::vector<V3> &Z, double t0) {
  if (!in_image_) return 0;
  std::vector<CamFrame> fr;
  {
    std::lock_guard<std::mutex> g(m_);
    for (auto &f : frames_)
      if (f.t >= t0) fr.push_back(f);
  }
  std::vector<V3> P, Zq;
  Predict(x, S, Z, P, Zq);
  int n = 0;
  for (auto &f : fr)
    for (size_t k = 0; k < S.size(); k++) {
      V3 U = P[k] - f.o;
      double d = norm(U);
      n += dot(U, Zq[k]) >= 0.2 * d && in_image_(f.cam, T(f.R) * (U * (1 / d)));
    }
  return n;
}

void Solver::Clear() {
  Unlock("cleared");
  id_ok_ = id_bad_ = false;
  std::lock_guard<std::mutex> g(m_);
  rt_.clear(); rg_.clear(); ro_.clear(); rd_.clear(); rc_.clear(); rb_.clear(); ra_.clear();
  ft_.clear(); fo_.clear(); fd_.clear(); fc_.clear();
  frames_.clear();
  has_x_ = has_anchor_ = has_acq_x_ = false;
  x_ = anchor_ = acq_x_ = X4{};
  since_ = brk_ = last_acq_ = seen_ = last_id_ = last_layout_ = -1e18;
  id_said_.clear();
  stat_ = StepStat();
  has_stat_ = false;
  acq_forced_ = acq_dim_ = false;
  starved_ = false;
  dot_ = dot_said_ = 0;
  amb_state_ = 0;
  tie_since_ = -1;
  kept_said_ = -1e18;
  DropHeights();
}

void Solver::DropStations() {
  fix_.clear();
  stale_.clear();
  layout_said_.clear();
  std::lock_guard<std::mutex> g(m_);
  S_.clear();
  ch_.clear();
  s_off_.clear();  // LHSync QPro
  refine_said_.clear();
}

void Solver::Add(double t, V3 o, V3 d, double gt, int cam, bool bright, double sr) {
  std::lock_guard<std::mutex> g(m_);
  rt_.push_back(t); ro_.push_back(o); rd_.push_back(d); rg_.push_back(gt); rc_.push_back(cam); rb_.push_back(bright);
  ra_.push_back((float)sr);
}

void Solver::Replace(double from, const std::vector<double> &T, const std::vector<V3> &O, const std::vector<V3> &D,
                     const std::vector<double> &G, const std::vector<int> &C, const std::vector<char> &B,
                     const std::vector<float> &A) {
  std::lock_guard<std::mutex> g(m_);
  size_t j = std::lower_bound(rt_.begin(), rt_.end(), from) - rt_.begin();
  rt_.resize(j); ro_.resize(j); rd_.resize(j); rg_.resize(j); rc_.resize(j); rb_.resize(j); ra_.resize(j);
  rt_.insert(rt_.end(), T.begin(), T.end());
  ro_.insert(ro_.end(), O.begin(), O.end());
  rd_.insert(rd_.end(), D.begin(), D.end());
  rg_.insert(rg_.end(), G.begin(), G.end());
  rc_.insert(rc_.end(), C.begin(), C.end());
  rb_.insert(rb_.end(), B.begin(), B.end());
  ra_.insert(ra_.end(), A.begin(), A.end());
}

void Solver::SetChannel(const std::string &serial, int channel) {
  std::lock_guard<std::mutex> g(m_);
  ch_[serial] = channel;
}

void Solver::AddFrame(double t, double gt, int cam, V3 o, const M3 &R) {
  std::lock_guard<std::mutex> g(m_);
  frames_.push_back({t, gt, cam, o, R});
  while (frames_.front().t < t - kKeep) frames_.pop_front();
}

void Solver::SetStation(const std::string &serial, V3 p, const M3 &R) {
  auto f = fix_.find(serial);
  if (f != fix_.end()) {
    double d = norm(p - f->second);
    if (d < kMoved) { p = f->second; stale_.erase(serial); }
    else if (!stale_.count(serial)) {
      stale_.insert(serial);
      emit_("station.off_measured", {FStr("station", serial), FNum("off_cm", d * 100, 0)});
    }
  }
  std::lock_guard<std::mutex> g(m_);
  S_[serial] = {p, R};
}

void Solver::AddFront(double t, V3 o, V3 d, int cam) {
  std::lock_guard<std::mutex> g(m_);
  ft_.push_back(t); fo_.push_back(o); fd_.push_back(d); fc_.push_back(cam);
}

void Solver::ReplaceFront(double from, const std::vector<double> &T, const std::vector<V3> &O, const std::vector<V3> &D,
                          const std::vector<int> &C) {
  std::lock_guard<std::mutex> g(m_);
  size_t j = std::lower_bound(ft_.begin(), ft_.end(), from) - ft_.begin();
  ft_.resize(j); fo_.resize(j); fd_.resize(j); fc_.resize(j);
  ft_.insert(ft_.end(), T.begin(), T.end());
  fo_.insert(fo_.end(), O.begin(), O.end());
  fd_.insert(fd_.end(), D.begin(), D.end());
  fc_.insert(fc_.end(), C.begin(), C.end());
}

Rays Solver::GetFront(double t0) {
  std::lock_guard<std::mutex> g(m_);
  if (!ft_.empty() && ft_.front() < ft_.back() - kKeep) {
    size_t j = std::lower_bound(ft_.begin(), ft_.end(), ft_.back() - kKeep) - ft_.begin();
    ft_.erase(ft_.begin(), ft_.begin() + j);
    fo_.erase(fo_.begin(), fo_.begin() + j);
    fd_.erase(fd_.begin(), fd_.begin() + j);
    fc_.erase(fc_.begin(), fc_.begin() + j);
  }
  Rays r;
  size_t j = std::lower_bound(ft_.begin(), ft_.end(), t0) - ft_.begin();
  r.T.assign(ft_.begin() + j, ft_.end());
  r.O.assign(fo_.begin() + j, fo_.end());
  r.D.assign(fd_.begin() + j, fd_.end());
  r.C.assign(fc_.begin() + j, fc_.end());
  r.G.assign(r.T.size(), std::numeric_limits<double>::quiet_NaN());
  r.B.assign(r.T.size(), 2);
  r.A.assign(r.T.size(), 0.0f);
  return r;
}

Rays Solver::GetRays(double t0) {
  std::lock_guard<std::mutex> g(m_);
  if (!rt_.empty() && rt_.front() < rt_.back() - kKeep) {
    size_t j = std::lower_bound(rt_.begin(), rt_.end(), rt_.back() - kKeep) - rt_.begin();
    rt_.erase(rt_.begin(), rt_.begin() + j);
    ro_.erase(ro_.begin(), ro_.begin() + j);
    rd_.erase(rd_.begin(), rd_.begin() + j);
    rg_.erase(rg_.begin(), rg_.begin() + j);
    rc_.erase(rc_.begin(), rc_.begin() + j);
    rb_.erase(rb_.begin(), rb_.begin() + j);
    ra_.erase(ra_.begin(), ra_.begin() + j);
  }
  Rays r;
  size_t j = std::lower_bound(rt_.begin(), rt_.end(), t0) - rt_.begin();
  r.T.assign(rt_.begin() + j, rt_.end());
  r.O.assign(ro_.begin() + j, ro_.end());
  r.D.assign(rd_.begin() + j, rd_.end());
  r.G.assign(rg_.begin() + j, rg_.end());
  r.C.assign(rc_.begin() + j, rc_.end());
  r.B.assign(rb_.begin() + j, rb_.end());
  r.A.assign(ra_.begin() + j, ra_.end());
  return r;
}

void Solver::Stations(std::vector<std::string> &keys, std::vector<V3> &S, std::vector<V3> &Z) const {
  std::lock_guard<std::mutex> g(m_);
  keys.clear(); S.clear(); Z.clear();
  for (auto &kv : S_) {
    keys.push_back(kv.first);
    auto off = s_off_.find(kv.first);  // LHSync QPro
    S.push_back(off == s_off_.end() ? kv.second.first : kv.second.first + off->second);
    Z.push_back(kv.second.second.col(2));
  }
}

bool Solver::KeptHeight(const std::map<int, double> &held, double &h) {
  double best = 0;
  int bin = 0;
  for (auto &kv : held)
    if (kv.second > best) { best = kv.second; bin = kv.first; }
  h = bin * kHeightBin;
  return best >= kHeightKeep;
}

// The stations moved at t: sightings before it are not used, the next step runs an acquisition.
void Solver::StationsMoved(double t) {
  Unlock("stations_moved");
  brk_ = since_ = std::max(since_, t);
  last_acq_ = -1e18;
  has_acq_x_ = false;
}

void Solver::Carry(double t, double yaw, V3 T) {
  M3 J = Ry(yaw);
  auto mv = [&](X4 &x) {
    V3 tt = J * V3{x[1], x[2], x[3]} + T;
    x = X4{x[0] + yaw, tt.x, tt.y, tt.z};
  };
  {
    std::lock_guard<std::mutex> g(m_);
    for (size_t i = 0; i < rt_.size(); i++)
      if (rt_[i] < t) {
        ro_[i] = J * ro_[i] + T;
        rd_[i] = J * rd_[i];
      }
    for (CamFrame &f : frames_)
      if (f.t < t) {
        f.o = J * f.o + T;
        f.R = J * f.R;
      }
    for (size_t i = 0; i < ft_.size(); i++)
      if (ft_[i] < t) {
        fo_[i] = J * fo_[i] + T;
        fd_[i] = J * fd_[i];
      }
  }
  if (has_x_) {
    has_unc_ = true;
    unc_x_ = x_;
    unc_h_ = held_h_;
    unc_t_ = t;
    mv(x_);
  }
  if (has_anchor_) mv(anchor_);
  if (has_acq_x_) mv(acq_x_);
  if (has_shown_) mv(shown_);
  mv(refused_x_);
  int d = (int)std::lround(T.y / kHeightBin);
  if (d) {
    std::map<int, double> h;
    for (auto &kv : held_h_) h[kv.first + d] = kv.second;
    held_h_.swap(h);
  }
}

void Solver::PoseBreak(double t) {
  Unlock("pose_break");
  StationsMoved(t);
  DropHeights();  // how far the headset space moved up is unknown
}

void Solver::DropHeights() {
  held_h_.clear();
  held_t_ = -1e18;
  has_unc_ = false;
}

// Called when the worn devices favour the current alignment over a candidate with more support. The candidate has the
// stations at each other's places, and the right alignment is close to the current one but outside the gate of the
// running fit. Refits the current alignment with wider gates. The result is taken when its support is at least kSwapFit
// of the candidate's (sa) and at least what a far candidate needs.
void Solver::Regain(double now, int cur, int sa) {
  std::vector<std::string> keys;
  std::vector<V3> S, Z;
  Stations(keys, S, Z);
  Rays r = GetRays(std::max(now - ACQ_WIN, since_));
  X4 x = x_;
  for (double gate : {16.0, 6.0, GATE, 0.6}) {
    FitR f = Fit(x, S, Z, r, now, gate, nullptr, nullptr, DimGate());
    if (!f.ok) return;
    x = f.x;
  }
  int support = ThinnedScore(x, now);
  double dn, dc;
  std::string how;
  if (support < 2 * ACQ || support < kSwapFit * sa || !(support > kBeat * cur + kBeatMargin) || BodyFavours(x, x_, dn, dc, how) == 2) return;
  emit_("align.regained", {FNum("yaw_deg", x[0] * kDeg, 2), FNum("tx_m", x[1], 3), FNum("ty_m", x[2], 3),
                           FNum("tz_m", x[3], 3), FInt("support", support), FInt("current_support", cur)});
  Reset(x);
  since_ = brk_;
}

// About 1 Hz. The solver's clock is the time of the newest sighting; without new sightings nothing ages out or is
// refitted.
StepStat Solver::Step(double /*now*/) {
  std::vector<std::string> keys;
  std::vector<V3> S, Z;
  Stations(keys, S, Z);
  double newest;
  {
    std::lock_guard<std::mutex> g(m_);
    newest = rt_.empty() ? -kInf : rt_.back();
  }
  if (!(newest > seen_)) {
    StepStat st = has_stat_ ? stat_ : StepStat();
    st.jump = false; st.has_acq = false; st.cond = false;
    stat_ = st; has_stat_ = true;
    return st;
  }
  double prev = seen_, now = seen_ = newest;
  starved_ = Starved(GetRays(std::max(now - ACQ_WIN, since_)));
  StepStat st;
  std::vector<double> sz;  // sr m
  int big = 0;
  if (!S.empty() && has_x_) {
    Rays r = GetRays(std::max(now - WIN, since_));
    if (r.size()) {
      std::vector<V3> P, Zq;
      Predict(x_, S, Z, P, Zq);
      std::vector<int> k(r.size());
      std::vector<double> ak(r.size());
      for (size_t n = 0; n < r.size(); n++) Nearest(P, Zq, r.O[n], r.D[n], k[n], ak[n]);
      if (has_shown_) {  // the drift meter: new sightings against the applied alignment
        std::vector<V3> Ps, Zs;
        Predict(shown_, S, Z, Ps, Zs);
        for (size_t n = 0; n < r.size(); n++) {
          if (r.T[n] <= prev || !r.B[n]) continue;
          int kk; double a;
          Nearest(Ps, Zs, r.O[n], r.D[n], kk, a);
          if (a < GATE) meter_[keys[kk]].shown.push_back(a / kDeg * norm(Ps[kk] - r.O[n]) * 1000);
        }
      }
      // Recent sightings of a station moved away from its older ones: the head tracking jumped, older sightings are
      // dropped. Not while another station's recent ones still fit as before (LHSync QPro): the tracking moving moves
      // them all, a stray spot next to one station only that one (from a still head, a spot 1.4-1.9 deg off one station
      // took 13 of its 21 sightings over 4 s while another's 53 fit at 0.12 deg: the fit made anew on those 4 s stood
      // 10 cm off for 80 s).
      bool jumped = false, kept = false;
      for (size_t kk = 0; kk < S.size(); kk++) {
        std::vector<double> rec, old;
        for (size_t n = 0; n < r.size(); n++)
          if (k[n] == (int)kk && ak[n] < (r.B[n] ? GATE : DimGate())) (r.T[n] > now - kJumpRecent ? rec : old).push_back(ak[n]);
        if (rec.size() < kJumpMin || old.size() < kJumpMin) continue;
        double dm = Median(rec) - Median(old);
        if (dm > JUMP) jumped = true;
        else if (dm < JUMP / 2) kept = true;
      }
      if (jumped && !kept) {
        since_ = now - kJumpRecent;
        st.jump = true;
        r = GetRays(since_);
      }
      FitR f = Fit(x_, S, Z, r, now, GATE, has_anchor_ ? &anchor_ : nullptr, nullptr, DimGate());
      if (f.ok) {
        x_ = f.x;
        if (f.cond || !has_anchor_) { anchor_ = f.x; has_anchor_ = true; }
      }
      st.cond = f.cond;
      Predict(x_, S, Z, P, Zq);
      // LHSync QPro: the front cameras' dots (AddFront) count toward the support and the last sightings, those within
      // INLIER of a station where the fit puts it. They don't take part in the fit: with them a 4 h session's median
      // miss was 0.223 deg against 0.201 without, its hindsight error 2.4 against 1.8 mm. The jump check above and the
      // drift meter don't see them either.
      Rays rf = r;
      {
        Rays fr = GetFront(std::max(since_, now - WIN));
        for (size_t n = 0; n < fr.size(); n++) {
          int kk; double a;
          Nearest(P, Zq, fr.O[n], fr.D[n], kk, a);
          if (!(a < INLIER)) continue;
          rf.T.push_back(fr.T[n]); rf.O.push_back(fr.O[n]); rf.D.push_back(fr.D[n]); rf.G.push_back(fr.G[n]);
          rf.C.push_back(fr.C[n]); rf.B.push_back(fr.B[n]); rf.A.push_back(fr.A[n]);
          double &l = st.last[keys[kk]];
          l = std::max(l, fr.T[n]);
        }
      }
      if (front_fit_ && rf.size() > r.size()) {  // LHSync QPro, an experiment: the front dots in the fit too
        FitR f2 = Fit(x_, S, Z, rf, now, GATE, has_anchor_ ? &anchor_ : nullptr, nullptr, DimGate());
        if (f2.ok) {
          x_ = f2.x;
          if (f2.cond || !has_anchor_) { anchor_ = f2.x; has_anchor_ = true; }
          st.cond = f2.cond;
          Predict(x_, S, Z, P, Zq);
        }
      }
      std::vector<int> cnt;
      Support(x_, S, Z, rf, INLIER, cnt);
      std::vector<double> in;
      std::vector<std::vector<double>> near(S.size());
      for (size_t n = 0; n < r.size(); n++) {
        int kk; double a;
        Nearest(P, Zq, r.O[n], r.D[n], kk, a);
        if (r.B[n] && a < GATE) near[kk].push_back(a);
        if (r.B[n] && a < GATE && r.T[n] > prev - kMeterAfter && r.T[n] <= now - kMeterAfter)  // and kMeterAfter s later
          meter_[keys[kk]].after.push_back(a / kDeg * norm(P[kk] - r.O[n]) * 1000);
        if (a < INLIER) {
          in.push_back(a);
          double &l = st.last[keys[kk]];
          l = std::max(l, r.T[n]);
          if (r.B[n] && !r.A.empty()) {
            double d = norm(P[kk] - r.O[n]);
            if (r.A[n] * d * d <= kMaxSource) sz.push_back(r.A[n] * d);
            else big++;
          }
        }
      }
      st.n = f.n;
      st.has_per = true;
      for (size_t kk = 0; kk < keys.size(); kk++) {
        st.per[keys[kk]] = cnt[kk];
        if (near[kk].size() >= kStationMedMin) st.per_med[keys[kk]] = Median(near[kk]);
      }
      if (!in.empty()) { st.has_med = true; st.med = Median(in); }
    }
  }
  if (has_x_ && now - last_id_ >= kIdEvery) {
    last_id_ = now;
    CheckIdentity(now, keys, S, Z);
  }
  if (has_x_ && now - last_layout_ >= kLayoutEvery) {
    last_layout_ = now;
    CheckLayout(keys, S, Z);
  }
  bool locked = false;
  if (has_x_ && st.has_per) {
    std::vector<int> c;
    for (auto &kv : st.per) c.push_back(kv.second);
    locked = Score(c) >= kLockScore;
  }
  if (has_x_ && locked && st.cond) {  // the height the fit holds, by time
    double dt = std::min(now - held_t_, 2.0);
    if (dt > 0) held_h_[(int)std::lround(x_[2] / kHeightBin)] += dt;
  }
  held_t_ = now;
  if (has_unc_ && locked) {
    int fresh = 0;
    for (auto &kv : st.last) fresh += kv.second > unc_t_;
    if (fresh >= 2) has_unc_ = false;
  }
  if (has_unc_ && has_x_ && !S.empty()) {  // the sightings after the jump against the alignment before it
    Rays r = GetRays(std::max(unc_t_, now - WIN));
    std::vector<int> cu, cc;
    Support(unc_x_, S, Z, r, INLIER, cu);
    Support(x_, S, Z, r, INLIER, cc);
    int su = Score(cu), sc = Score(cc);
    if (su >= kLockScore && su > kBeat * sc + kBeatMargin) {
      emit_("align.jump_undone", {FNum("yaw_deg", unc_x_[0] * kDeg, 2), FNum("tx_m", unc_x_[1], 3),
                                  FNum("ty_m", unc_x_[2], 3), FNum("tz_m", unc_x_[3], 3), FInt("support", su),
                                  FInt("carried_support", sc)});
      held_h_ = unc_h_;
      brk_ = since_ = std::max(since_, unc_t_);
      Reset(unc_x_);
    }
  }
  if (locked && sz.size() >= kDotMin && sz.size() >= 4u * big) {
    std::nth_element(sz.begin(), sz.begin() + sz.size() * 9 / 10, sz.end());
    double v = sz[sz.size() * 9 / 10];
    if (!(std::fabs(v / dot_said_ - 1) < kDotSay)) {
      dot_said_ = v;
      emit_("spots.dot_size", {FStr("dot_sr_m", Fmt("%.2e", v)), FInt("sightings", (int)sz.size()),
                               FNum("lamp_area_cm2", kMaxSource * 1e4, 0)});
    }
    dot_ = v;
  }
  // LHSync QPro: station refinement (kRefineEvery)
  if (refine_on_ && has_x_ && st.cond && st.has_per && S.size() >= 3 && now - last_refine_ >= kRefineEvery) {
    int held_all = 0;  // with the IMU level all but one: a station placed off holds few within INLIER
    for (auto &kv : st.per) held_all += kv.second >= kHeldN;
    if (held_all + (imu_level_ ? 1 : 0) >= (int)S.size()) {
      last_refine_ = now;
      Refine(now, keys, S, Z);
    }
  }
  // Every station holds the alignment (kHeldN) for kLockAfter: it is locked.
  int held = 0;
  for (auto &kv : st.per) held += kv.second >= kHeldN;
  if (lock_on_ && has_x_ && !locked_) {
    bool ok = st.cond && st.has_per && held == (int)S.size() && !id_bad_ && (S.size() >= 3 || (S.size() == 2 && id_ok_));
    if (!ok) lock_since_ = -1;
    else if (lock_since_ < 0) lock_since_ = now;
    else if (now - lock_since_ >= kLockAfter) {
      locked_ = true;
      net_since_ = -1;
      emit_("align.locked", {FNum("yaw_deg", x_[0] * kDeg, 2), FNum("held_s", kLockAfter, 0),
                             FNum("apart_max_m", kLockApart, 1)});
    }
  }
  if (now - last_acq_ > (locked ? kAcqEveryLocked : kAcqEvery)) {
    last_acq_ = now;
    if (locked_ && has_x_) {  // the safety net: is the locked alignment blind? (kNetWin)
      double t0 = std::max(now - kNetWin, since_);
      std::vector<int> c;
      Support(x_, S, Z, Bright(GetRays(t0)), INLIER, c);
      net_in_ = 0;
      for (int v : c) net_in_ += v;
      net_view_ = StationsInView(x_, S, Z, t0);
      if (net_in_ > kNetIn || net_view_ < kNetView) net_since_ = -1;
      else if (net_since_ < 0) net_since_ = now;
    }
    X4 xa;
    int sa, tight;
    bool got = Acquire(now, xa, sa, tight);
    if (now < refused_until_ && !has_x_ && refused_sa_ >= 0) {
      int k = acq_dim_ ? 2 : 1;
      if (refused_sa_ >= k * ACQ || refused_tight_ >= k * TIGHT_N) {
        refused_wins_++;
        if (refused_wins_ >= kRefuseWins) {
          refused_until_ = -1e18;
          emit_("align.refusal_ended", {FNum("yaw_deg", refused_best_[0] * kDeg, 1), FInt("support", refused_sa_),
                                        FInt("acquisitions", refused_wins_), FStr("reason", "no_other_fit")});
          if (got && refused_sa_ > sa) got = false;  // the next acquisition takes the dropped alignment
        } else if (now - kept_said_ > kRefusedSayEvery) {
          kept_said_ = now;
          emit_("align.candidate_refused", {FNum("yaw_deg", refused_best_[0] * kDeg, 1), FInt("support", refused_sa_),
                                            FInt("current_support", 0), FStr("reason", "realigned"),
                                            FNum("refused_s", refused_until_ - now, 0)});
        }
      }
    }
    if (got) {
      Rays ra = Bright(GetRays(std::max(now - ACQ_WIN, since_)));
      std::string lamp, lamp_c;
      bool on_lamp = OnLamp(xa, ra, lamp), cur_lamp = has_x_ && OnLamp(x_, ra, lamp_c);
      int cur = has_x_ && !cur_lamp ? ThinnedScore(x_, now) : 0;
      // The rotors first (LHSync QPro). Three stations in a rough ring fit about as well turned by a third of a turn, two
      // swapped: the support can't tell, their rotors can. Taken and put right after by CheckIdentity, such a fit stood
      // 41 s (2026-12-12, 133 deg off): the rotor check weighs the support, which the new fit had gathered and the old
      // one had lost. So with a fit held, a candidate whose stations follow each other's rotors is put right first: with
      // its stations where their rotors say, it goes on as the candidate if it's another alignment than the current
      // one (the stations moved, a second room); else it isn't taken. Its rotors are scored on its own window
      // (ACQ_WIN): older sightings, from where the head was before, can name them wrong. Without a fit the mirror check
      // compares the turned headings and asks the rotors.
      bool mixed = false;
      double mix_gain = 0;
      if (has_x_) {
        RotorCtx rc;
        RotorId ri;
        if (RotorContext(keys, rc, now - ACQ_WIN) && RotorNaming(rc, xa, keys.size(), S, Z, ri)) {
          bool moved = false;
          for (size_t n = 0; n < ri.at.size(); n++) moved = moved || ri.is[n] != (int)ri.at[n];
          mixed = moved && ri.gain > kSwapGain;
          mix_gain = ri.gain;
          X4 xr;
          RotorId rn;
          if (mixed && PutRight(rc, ri, now, keys.size(), S, Z, xr) && Apart(xr, x_, S) > kMirrorSame &&
              !(RotorNaming(rc, xr, keys.size(), S, Z, rn) && rn.gain > kSwapGain)) {
            xa = xr;  // the candidate put right: from here on as any candidate
            sa = ThinnedScore(xa, now);
            tight = 0;
            on_lamp = OnLamp(xa, ra, lamp);
            mixed = false;
          }
        }
      }
      st.has_acq = true; st.acq_sa = sa; st.acq_cur = cur; st.acq_tight = tight;
      // A candidate the mirror check chose needs half the support.
      int k = acq_dim_ ? 2 : 1;  // dim rays: twice the support
      double dn = NAN, dc = NAN;
      std::string how;
      // A candidate at the alignment before the last carried jump: the headset space moved back.
      bool ret = has_unc_ && Apart(xa, unc_x_, S) < kReturnNear;
      bool far = has_x_ && !acq_forced_ && !ret && Apart(xa, x_, S) > kFar;
      double ma = NAN, mc = NAN;
      int fav = far ? BodyFavours(xa, x_, dn, dc, how, &ma, &mc) : 0;
      int need = far && !fav ? 2 * ACQ : ACQ;
      bool enough = sa >= k * need || tight >= k * TIGHT_N || (acq_forced_ && sa >= k * ACQ / 2);
      // The kept height first: a candidate off the kept height takes over only with the worn devices for it; with a
      // current fit off the kept height, a candidate at it takes over on support.
      double hk = 0;
      bool kept = KeptHeight(ret ? unc_h_ : held_h_, hk);
      bool off_a = kept && std::fabs(xa[2] - hk) > kHeightTol, off_c = kept && has_x_ && std::fabs(x_[2] - hk) > kHeightTol;
      bool back = off_c && !off_a;
      bool wins = back ? (sa >= k * ACQ || tight >= k * TIGHT_N) && sa > kBeat * cur + kBeatMargin
                       : enough && (sa > kBeat * cur + kBeatMargin || acq_forced_);
      // The held fit (kHeldN): with every station holding the current fit, a far candidate needs the worn devices for
      // it. A pose break, a station seen too little, a fit back at the kept height or two stations: as before.
      bool holds = far && !back && fav != 1 && S.size() >= 3 && held == (int)S.size();
      // Locked: a candidate moving a station over kLockApart isn't taken, unless the safety net lets go (the locked
      // alignment blind for kNetFor s while this one wins).
      bool far_lock = locked_ && Apart(xa, x_, S) > kLockApart;
      if (far_lock && wins && !mixed && net_since_ >= 0 && now - net_since_ >= kNetFor) {
        emit_("align.unlocked", {FStr("reason", "blind"), FNum("blind_s", now - net_since_, 0), FInt("in_view", net_view_),
                                 FInt("seen", net_in_), FNum("yaw_deg", xa[0] * kDeg, 1)});
        Unlock("blind");
        far_lock = false;
      }
      if (!wins) {
      } else if (far_lock) {
        if (now - kept_said_ > kRefusedSayEvery) {
          kept_said_ = now;
          emit_("align.candidate_refused", {FNum("yaw_deg", xa[0] * kDeg, 1), FInt("support", sa),
                                            FInt("current_support", cur), FStr("reason", "locked"),
                                            FNum("apart_m", Apart(xa, x_, S), 2), FInt("in_view", net_view_),
                                            FInt("seen", net_in_)});
        }
      } else if (mixed) {  // put right, it's the current fit, or its rotors don't tell
        if (now - kept_said_ > kRefusedSayEvery) {
          kept_said_ = now;
          emit_("align.candidate_refused", {FNum("yaw_deg", xa[0] * kDeg, 1), FInt("support", sa),
                                            FInt("current_support", cur), FStr("reason", "mixed"),
                                            FNum("gain", mix_gain, 2)});
        }
      } else if (holds) {
        if (now - kept_said_ > kRefusedSayEvery) {
          kept_said_ = now;
          std::string per;
          for (auto &kv : st.per) per += Fmt("%s%d", per.empty() ? "" : "/", kv.second);
          emit_("align.candidate_refused", {FNum("yaw_deg", xa[0] * kDeg, 1), FInt("support", sa),
                                            FInt("current_support", cur), FStr("reason", "held"),
                                            FStr("sightings", per)});
        }
      } else if (now < refused_until_ && Apart(xa, refused_x_, S) < kRefuseNear) {
        if (now - kept_said_ > kRefusedSayEvery) {
          kept_said_ = now;
          emit_("align.candidate_refused", {FNum("yaw_deg", xa[0] * kDeg, 1), FInt("support", sa),
                                            FInt("current_support", cur), FStr("reason", "realigned"),
                                            FNum("refused_s", refused_until_ - now, 0)});
        }
      } else if (on_lamp) {
        if (now - kept_said_ > kRefusedSayEvery) {
          kept_said_ = now;
          emit_("align.candidate_refused", {FNum("yaw_deg", xa[0] * kDeg, 1), FInt("support", sa),
                                            FInt("current_support", cur), FStr("reason", "lamp"), FStr("station", lamp)});
        }
      } else if (off_a && fav != 1) {
        if (now - kept_said_ > kRefusedSayEvery) {
          kept_said_ = now;
          emit_("align.candidate_refused", {FNum("yaw_deg", xa[0] * kDeg, 1), FInt("support", sa),
                                            FInt("current_support", cur), FStr("reason", "height"),
                                            FNum("height_m", xa[2], 2), FNum("kept_height_m", hk, 2)});
        }
      } else if (fav == 2) {
        if (now - kept_said_ > kRefusedSayEvery) {
          kept_said_ = now;
          std::vector<Field> f{FNum("yaw_deg", xa[0] * kDeg, 1), FInt("support", sa), FInt("current_support", cur),
                               FStr("reason", "body")};
          AddBody(f, how, dn, dc, ma, mc);
          emit_("align.candidate_refused", f);
        }
        Regain(now, cur, sa);
      } else {
        std::vector<Field> f{FNum("yaw_deg", xa[0] * kDeg, 2), FNum("tx_m", xa[1], 3), FNum("ty_m", xa[2], 3),
                             FNum("tz_m", xa[3], 3), FInt("support", sa), FInt("tight", tight),
                             FNum("tight_deg", TIGHT_DEG, 1), FInt("current_support", cur),
                             FBool("by_mirror", acq_forced_), FBool("kept_height", back), FBool("before_jump", ret)};
        if (cur_lamp) f.push_back(FStr("current_on_lamp", lamp_c));
        emit_("align.acquired", f);
        if (ret) held_h_ = unc_h_;
        Reset(xa);
        since_ = brk_;
      }
    }
  }
  stat_ = st; has_stat_ = true;
  return st;
}

}  // namespace lhsync
