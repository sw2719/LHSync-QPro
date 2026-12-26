// Solver functions on made-up data: three stations, a head walking a circle, rays from the head to each station.
#include <cmath>
#include <map>
#include <string>
#include <vector>

#include "core/solve/body.h"
#include "core/solve/constants.h"
#include "core/solve/identity.h"
#include "core/solve/solver.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;

namespace {

const double kPiD = 3.14159265358979323846;

struct Room {
  std::vector<std::string> keys{"LHB-00000001", "LHB-00000002", "LHB-00000003"};
  std::vector<V3> S{{-2.5, 2.3, -2.0}, {2.4, 2.2, -1.8}, {0.5, 2.4, 2.6}};  // reference frame, m
  Alignment truth{0.7, {0.3, 0.05, -0.4}};

  // A station rotation whose third column points from the room centre to the station.
  static M3 Facing(V3 p) {
    V3 z = p * (1 / norm(p)), up{0, 1, 0};
    V3 x = cross(up, z);
    x = x * (1 / norm(x));
    V3 y = cross(z, x);
    M3 R;
    for (int i = 0; i < 3; i++) {
      R.m[i][0] = x[i];
      R.m[i][1] = y[i];
      R.m[i][2] = z[i];
    }
    return R;
  }

  void Place(Solver &s) const {
    for (size_t k = 0; k < S.size(); k++) s.SetStation(keys[k], S[k], Facing(S[k]));
  }

  // Rays at 30 Hz from t0 to t1 (s), one station after the other, in headset space.
  void Rays(Solver &s, double t0, double t1) const {
    int n = 0;
    for (double t = t0; t < t1; t += 1.0 / 30, n++) {
      V3 head{0.6 * std::cos(t * 0.7), 1.6 + 0.1 * std::sin(t * 1.3), 0.6 * std::sin(t * 0.7)};
      size_t k = n % S.size();
      V3 P = Ry(truth.yaw) * S[k] + truth.t;
      V3 d = P - head;
      s.Add(t, head, d * (1 / norm(d)), NAN, 0, true, 1e-5);
    }
  }
};

struct Events {
  std::vector<std::string> lines;
  EmitFn Fn() {
    return [this](const char *code, std::vector<Field> f) { lines.push_back(FormatEvent({0, code, std::move(f)})); };
  }
  bool Has(const std::string &prefix) const {
    for (const std::string &l : lines)
      if (l.rfind(prefix, 0) == 0) return true;
    return false;
  }
};

bool Acquires(Solver &s, const Room &room, double t0) {
  for (double t = t0; t < t0 + 40; t += 1) {
    room.Rays(s, t, t + 1);
    s.Step(t + 1);
  }
  return s.has_x();
}

}  // namespace

TEST_CASE("solver: acquisition on three stations") {
  Room room;
  Events ev;
  Solver s(ev.Fn(), 1, {});
  room.Place(s);
  REQUIRE(Acquires(s, room, 0));
  Alignment x = s.x();
  CHECK(std::fabs(Wrap(x.yaw - room.truth.yaw)) * kDeg < 0.2);
  CHECK(norm(x.t - room.truth.t) < 0.02);
  CHECK(ev.Has("align.acquired "));
}

TEST_CASE("solver: Realign refusal") {
  Room room;
  Events ev;
  Solver s(ev.Fn(), 1, {});
  room.Place(s);
  s.Refuse(room.truth, 1e9);  // no other candidate: the refusal ends after kRefuseWins acquisitions
  REQUIRE(Acquires(s, room, 0));
  CHECK(std::fabs(Wrap(s.x().yaw - room.truth.yaw)) * kDeg < 0.2);
  CHECK(ev.Has("align.candidate_refused "));
  size_t refused = ev.lines.size(), ended = refused, acquired = refused;
  for (size_t i = 0; i < ev.lines.size(); i++) {
    if (refused == ev.lines.size() && ev.lines[i].find("reason=realigned") != std::string::npos) refused = i;
    if (ev.lines[i].rfind("align.refusal_ended ", 0) == 0) ended = i;
    if (ev.lines[i].rfind("align.acquired ", 0) == 0) acquired = i;
  }
  CHECK(refused < ended);
  CHECK(ended < acquired);
  CHECK(acquired < ev.lines.size());

  Events ev2;
  Solver s2(ev2.Fn(), 1, {});
  room.Place(s2);
  s2.Refuse(room.truth, 20);  // the refusal ends at 20 s
  REQUIRE(Acquires(s2, room, 0));
  CHECK(std::fabs(Wrap(s2.x().yaw - room.truth.yaw)) * kDeg < 0.2);

  Events ev3;
  Solver s3(ev3.Fn(), 1, {});
  room.Place(s3);
  Alignment far = room.truth;
  far.yaw += kPiD / 2;
  s3.Refuse(far, 1e9);  // another alignment: no effect
  CHECK(Acquires(s3, room, 0));
}

TEST_CASE("solver: StationsMoved drops the sightings before it") {
  Room room;
  Events ev;
  Solver s(ev.Fn(), 1, {});
  room.Place(s);
  room.Rays(s, 0, 30);
  s.StationsMoved(30);
  s.Step(30);
  CHECK(!s.has_x());  // every sighting is older than the move
  room.Rays(s, 30, 31);
  s.Step(31);
  CHECK(!s.has_x());  // 30 sightings: too few to acquire
}

TEST_CASE("alignment: index access") {
  Alignment a{0.25, {1, 2, 3}};
  CHECK(a[0] == 0.25);
  CHECK(a[2] == 2);
  a[3] = 4;
  CHECK(a.t.z == 4);
  Alignment b = {0.5, 6, 7, 8};
  CHECK(b.t.x == 6);
}

TEST_CASE("fit: YawFit recovers yaw and translation") {
  Room room;
  std::vector<V3> Q;
  for (const V3 &p : room.S) Q.push_back(Ry(room.truth.yaw) * p + room.truth.t);
  Alignment x = YawFit(room.S, Q);
  CHECK(x.yaw == doctest::Approx(room.truth.yaw));
  CHECK(x.t.x == doctest::Approx(room.truth.t.x));
  CHECK(x.t.z == doctest::Approx(room.truth.t.z));
}

TEST_CASE("body: Mirror swaps two stations, Apart measures it") {
  Room room;
  Alignment m = Mirror(room.truth, room.S[0], room.S[1]);
  V3 a = Ry(room.truth.yaw) * room.S[0] + room.truth.t, b = Ry(m.yaw) * room.S[1] + m.t;
  CHECK(std::hypot(a.x - b.x, a.z - b.z) < 1e-9);  // station 1 of the mirror sits where station 0 was
  CHECK(Apart(room.truth, room.truth, room.S) < 1e-12);
  CHECK(Apart(room.truth, m, room.S) > 3);
  std::vector<Field> f;
  AddBody(f, "", NAN, 2.5, NAN, NAN);
  REQUIRE(f.size() == 2);
  CHECK(FormatEvent({0, "x", f}) == "x evidence=none other_head_distance_m=2.5");
}

TEST_CASE("rays: cells of 5 cm and about 2 deg") {
  CellKey a = KeyOf({0.01, 1.6, 0.0}, {0, 0, 1}), b = KeyOf({0.02, 1.6, 0.0}, {0, 0.01, 1}),
          c = KeyOf({0.04, 1.6, 0.0}, {0, 0, 1});
  CHECK(a == b);
  CHECK(!(a == c));
  CHECK(CellHash()(a) == CellHash()(b));
}

TEST_CASE("triangulate and level on an acquired alignment") {
  Room room;
  Events ev;
  Solver s(ev.Fn(), 1, {});
  room.Place(s);
  REQUIRE(Acquires(s, room, 0));
  std::map<std::string, Solver::Seen> seen;
  REQUIRE(s.Triangulate(seen));
  REQUIRE(seen.count(room.keys[2]));
  V3 truth = Ry(room.truth.yaw) * room.S[2] + room.truth.t;
  CHECK(norm(seen[room.keys[2]].q - truth) < 0.05);
  Solver::LevelR lv;
  if (s.Level(V3{0, 2.3, 0}, lv)) CHECK(RotDeg(lv.tilt) < 0.2);  // level room: no tilt
}

TEST_CASE("level: the spread of the time slices") {
  // Rays of a level room for 300 s: the slices agree.
  Room room;
  Events ev;
  Solver s(ev.Fn(), 1, {});
  room.Place(s);
  REQUIRE(Acquires(s, room, 0));
  for (double t = 40; t < 300; t += 1) {
    room.Rays(s, t, t + 1);
    s.Step(t + 1);
  }
  V3 pivot{0, 2.3, 0};
  Solver::LevelR lv;
  REQUIRE(s.Level(pivot, lv));
  CHECK(lv.sd * kDeg < 0.05);
  Room tilted = room;
  M3 Rt = ToM3(Quat{std::cos(0.35 / kDeg), std::sin(0.35 / kDeg), 0, 0});
  for (V3 &p : tilted.S) p = pivot + Rt * (p - pivot);
  for (double t = 300; t < 450; t += 1) {
    tilted.Rays(s, t, t + 1);
    s.Step(t + 1);
  }
  Solver::LevelR lv2;
  REQUIRE(s.Level(pivot, lv2));
  CHECK(lv2.sd * kDeg > 0.15);
}

TEST_CASE("solver: Carry moves the alignment and the sightings with the headset space") {
  Room room;
  Events ev;
  Solver s(ev.Fn(), 1, {});
  room.Place(s);
  REQUIRE(Acquires(s, room, 0));
  // The headset space turns by 0.6 rad and moves by (0.5, 0.1, -0.3) m at 40 s.
  double yaw = 0.6;
  V3 Tj{0.5, 0.1, -0.3};
  Room moved = room;
  moved.truth.yaw = room.truth.yaw + yaw;
  moved.truth.t = Ry(yaw) * room.truth.t + Tj;
  Alignment before = s.x();
  s.Carry(40, yaw, Tj);
  Alignment carried = s.x();
  CHECK(std::fabs(Wrap(carried.yaw - before.yaw - yaw)) < 1e-12);
  CHECK(norm(carried.t - (Ry(yaw) * before.t + Tj)) < 1e-12);
  // Sightings in the moved space: the fit stays on the moved truth, no new acquisition.
  int acquired = 0;
  for (const std::string &l : ev.lines) acquired += l.rfind("align.acquired ", 0) == 0;
  for (double t = 40; t < 60; t += 1) {
    moved.Rays(s, t, t + 1);
    s.Step(t + 1);
    CHECK(std::fabs(Wrap(s.x().yaw - moved.truth.yaw)) * kDeg < 0.2);
    CHECK(norm(s.x().t - moved.truth.t) < 0.02);
  }
  int after = 0;
  for (const std::string &l : ev.lines) after += l.rfind("align.acquired ", 0) == 0;
  CHECK(after == acquired);
  CHECK(!ev.Has("align.jump_undone "));
}

TEST_CASE("solver: a carried jump is undone when the headset space moved back") {
  Room room;
  Events ev;
  Solver s(ev.Fn(), 1, {});
  room.Place(s);
  REQUIRE(Acquires(s, room, 0));
  for (double t = 40; t < 200; t += 1) {  // a kept height
    room.Rays(s, t, t + 1);
    s.Step(t + 1);
  }
  Alignment before = s.x();
  s.Carry(200, 0.0, V3{0.6, 0.7, -0.8});
  // Sightings in the space before the jump: the alignment before it comes back within 5 s.
  for (double t = 200; t < 205; t += 1) {
    room.Rays(s, t, t + 1);
    s.Step(t + 1);
  }
  CHECK(ev.Has("align.jump_undone "));
  CHECK(std::fabs(Wrap(s.x().yaw - before.yaw)) * kDeg < 0.2);
  CHECK(norm(s.x().t - before.t) < 0.02);
}

TEST_CASE("solver: before the first alignment, acquisition uses the rays of ACQ_COLD") {
  // Sightings of three stations from 0 to 40 s, then of the third station alone from 100 to 130 s; the first step at
  // 130 s: the newest ACQ_WIN s hold one station.
  Room room;
  Events ev;
  Solver s(ev.Fn(), 1, {});
  room.Place(s);
  room.Rays(s, 0, 40);
  Room third = room;
  third.keys = {room.keys[2]};
  third.S = {room.S[2]};
  third.Rays(s, 100, 130);
  s.Step(130);
  REQUIRE(s.has_x());
  CHECK(std::fabs(Wrap(s.x().yaw - room.truth.yaw)) * kDeg < 0.2);
  CHECK(norm(s.x().t - room.truth.t) < 0.02);
}

TEST_CASE("identity: SeenScores needs frames") {
  std::vector<InView> few{{0, 0.0, true}, {0, 0.08, false}};
  std::vector<double> sc;
  CHECK(!SeenScores(few, {1 / 50.0, 1 / 52.0}, 0.08, sc));
}

TEST_CASE("mirror: no tie between candidates under ACQ / 2 support") {
  // Two stations, one in view: every candidate and its mirror have no support on the second station.
  Room room;
  room.keys.resize(2);
  room.S.resize(2);
  Events ev;
  Solver s(ev.Fn(), 1, {});
  room.Place(s);
  for (int step = 1; step <= 40; step++) {
    for (int i = 0; i < 30; i++) {
      double t = step - 1 + i / 30.0;
      V3 head{0.6 * std::cos(t * 0.7), 1.6 + 0.1 * std::sin(t * 1.3), 0.6 * std::sin(t * 0.7)};
      V3 d = Ry(room.truth.yaw) * room.S[0] + room.truth.t - head;
      s.Add(t, head, d * (1 / norm(d)), NAN, 0, true, 1e-5);
    }
    s.Step(step);
  }
  CHECK(!s.has_x());
  CHECK(!ev.Has("mirror.tie "));
}

// LHSync QPro: station refinement (Solver::Refine through Step). The rays come from the stations' true places; the
// solver is given places off by err (reference frame, m) and learns offsets toward the truth. imu: the frame's level is
// an IMU's (SetImuLevel: sightings within kRefineGate, all but one station held), else the camera level's.
namespace {

struct RefineRun {
  std::map<std::string, V3> off;
  std::map<std::string, double> med;  // the last step's median miss of each station (deg)
};

RefineRun RunRefine(const Room &room, const std::vector<V3> &err, double secs, bool on = true, size_t stations = 3,
                    bool imu = false) {
  Events ev;
  Solver s(ev.Fn(), 1, {});
  s.SetRefine(on);
  s.SetImuLevel(imu);
  Room told = room;
  told.keys.resize(stations);
  told.S.resize(stations);
  for (size_t k = 0; k < stations; k++) told.S[k] = room.S[k] + err[k];
  told.Place(s);
  Room seen = room;  // the rays: true places
  seen.keys.resize(stations);
  seen.S.resize(stations);
  REQUIRE(Acquires(s, seen, 0));
  StepStat st;
  for (double t = 40; t < secs; t += 1) {
    seen.Rays(s, t, t + 1);
    st = s.Step(t + 1);
  }
  return {s.StationOffsets(), st.per_med};
}

std::map<std::string, V3> Refined(const Room &room, const std::vector<V3> &err, double secs, bool on = true,
                                  size_t stations = 3, bool imu = false) {
  return RunRefine(room, err, secs, on, stations, imu).off;
}

V3 OffsetOf(const std::map<std::string, V3> &m, const std::string &k) {
  auto it = m.find(k);
  return it == m.end() ? V3{} : it->second;
}

// |v - want| < tol (doctest's Approx scales its epsilon by 1 + |want|: useless for mm)
bool Within(double v, double want, double tol) { return std::fabs(v - want) < tol; }

}  // namespace

TEST_CASE("refine: a station told 1 cm low is learned, less the shift the alignment takes; either level") {
  Room room;
  // The truth is 1 cm up from it. A shift of all three is the alignment's: +2/3 cm on it, -1/3 cm on the others.
  for (bool imu : {false, true}) {
    CAPTURE(imu);
    auto m = Refined(room, {V3{}, V3{0, -0.01, 0}, V3{}}, 300, true, 3, imu);
    REQUIRE(m.size() == 3);
    CHECK(Within(OffsetOf(m, "LHB-00000002").y, 0.0067, 0.0015));
    CHECK(Within(OffsetOf(m, "LHB-00000001").y, -0.0033, 0.0015));
    CHECK(Within(OffsetOf(m, "LHB-00000003").y, -0.0033, 0.0015));
  }
}

TEST_CASE("refine: a shift or a turn of all the stations is the alignment's, not learned") {
  Room room;
  for (bool imu : {false, true}) {
    CAPTURE(imu);
    auto shifted = Refined(room, {V3{0.01, -0.01, 0.005}, V3{0.01, -0.01, 0.005}, V3{0.01, -0.01, 0.005}}, 300, true,
                           3, imu);
    for (auto &kv : shifted) CHECK(norm(kv.second) < 0.0015);
    std::vector<V3> turned;
    for (const V3 &p : room.S) turned.push_back(Ry(0.004) * p - p);  // all turned 0.23 deg about the vertical
    for (auto &kv : Refined(room, turned, 300, true, 3, imu)) CHECK(norm(kv.second) < 0.0015);
  }
}

TEST_CASE("refine: nothing is learned along a station's line of sight") {
  Room room;
  // Station 3 told 1 cm further out along the line from the head's circle to it.
  V3 along = room.S[2] - V3{0, 1.6, 0};
  along = along * (0.01 / norm(along));
  for (bool imu : {false, true}) {
    CAPTURE(imu);
    auto m = Refined(room, {V3{}, V3{}, along}, 300, true, 3, imu);
    V3 u = along * (1 / norm(along));
    CHECK(std::fabs(dot(OffsetOf(m, "LHB-00000003"), u)) < 0.0015);
  }
}

TEST_CASE("refine: an exact room, two stations or the switch off learn nothing") {
  Room room;
  for (auto &kv : Refined(room, {V3{}, V3{}, V3{}}, 300)) CHECK(norm(kv.second) < 0.001);
  for (auto &kv : Refined(room, {V3{}, V3{}, V3{}}, 300, true, 3, true)) CHECK(norm(kv.second) < 0.001);
  CHECK(Refined(room, {V3{}, V3{0, -0.01, 0}, V3{}}, 300, false).empty());
  CHECK(Refined(room, {V3{}, V3{0, -0.01, 0}, V3{}}, 300, true, 2).empty());
}

TEST_CASE("refine: with the IMU level, a station told 4 cm off is learned and its miss falls") {
  Room room;
  // Station 1 told 4 cm aside and 2 cm low: the alignment takes most of it, its sightings still miss it by 0.27 deg
  // (median), many by more than INLIER. Learned, they miss it by 0.01.
  V3 sight = room.S[0] - V3{0, 1.6, 0};
  V3 aside = cross(V3{0, 1, 0}, sight);
  V3 err = aside * (0.04 / norm(aside)) + V3{0, -0.02, 0};
  auto off = RunRefine(room, {err, V3{}, V3{}}, 420, false, 3, true);
  auto on = RunRefine(room, {err, V3{}, V3{}}, 420, true, 3, true);
  REQUIRE(off.med.count("LHB-00000001"));
  REQUIRE(on.med.count("LHB-00000001"));
  double before = off.med["LHB-00000001"], after = on.med["LHB-00000001"];
  MESSAGE("miss " << before << " -> " << after << " deg; offset " << OffsetOf(on.off, "LHB-00000001").x << " "
                  << OffsetOf(on.off, "LHB-00000001").y << " " << OffsetOf(on.off, "LHB-00000001").z);
  CHECK(before > 0.2);
  CHECK(after < before * 0.5);
  for (auto &kv : on.off) CHECK(norm(kv.second) <= kRefineMax + 1e-9);
}

TEST_CASE("refine: ResetRefine forgets; SetStationOffset moves a station where the solver uses it") {
  Events ev;
  Solver s(ev.Fn(), 1, {});
  Room room;
  room.Place(s);
  s.SetStationOffset("LHB-00000002", V3{0, 0.01, 0});
  std::vector<std::string> keys;
  std::vector<V3> S, Z;
  s.Stations(keys, S, Z);
  REQUIRE(keys.size() == 3);
  CHECK(S[1].y == doctest::Approx(room.S[1].y + 0.01));
  CHECK(S[0].y == doctest::Approx(room.S[0].y));
  s.ResetRefine();
  CHECK(s.StationOffsets().empty());
  s.Stations(keys, S, Z);
  CHECK(S[1].y == doctest::Approx(room.S[1].y));
}

TEST_CASE("refine: a new alignment over kRefineKeep away forgets the offsets, a near one keeps them; so does DropStations") {
  Events ev;
  Solver s(ev.Fn(), 1, {});
  Room room;
  room.Place(s);
  X4 x{room.truth.yaw, room.truth.t.x, room.truth.t.y, room.truth.t.z};
  s.Reset(x);
  s.SetStationOffset("LHB-00000002", V3{0, 0.005, 0});
  X4 near = x;
  near[1] += 0.05;  // every station 5 cm away
  s.Reset(near);
  CHECK(s.StationOffsets().size() == 1);
  X4 far = near;
  far[1] += 0.2;  // 20 cm
  s.Reset(far);
  CHECK(s.StationOffsets().empty());
  s.SetStationOffset("LHB-00000002", V3{0, 0.005, 0});
  s.DropStations();
  CHECK(s.StationOffsets().empty());
}

TEST_CASE("refine: a station told 4 cm off (its sightings outside INLIER) is learned too") {
  Room room;
  // Station 1 told 4 cm low, across its line of sight (0.7-0.9 deg at its 2.5-3.5 m, outside INLIER): the truth is
  // 4 cm up. Shared out as before: about +2.7 cm on it, -1.3 cm on each other.
  auto m = Refined(room, {V3{0, -0.04, 0}, V3{}, V3{}}, 420);
  V3 o = OffsetOf(m, "LHB-00000001");
  CHECK(o.y == doctest::Approx(0.0267).epsilon(0.25));
  CHECK(OffsetOf(m, "LHB-00000002").y == doctest::Approx(-0.0133).epsilon(0.4));
  for (auto &kv : m) CHECK(norm(kv.second) <= kRefineMax + 1e-9);
}
