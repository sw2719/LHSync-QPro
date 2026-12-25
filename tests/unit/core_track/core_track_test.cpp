#include <cmath>

#include "core/track/pose_history.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;

namespace {

Quat Yaw(double deg) {
  double h = deg / 57.29577951308232 / 2;
  return {std::cos(h), 0, std::sin(h), 0};
}

// 100 Hz poses from t0 to t1: yaw at w deg/s, position moving along x at v m/s from x0.
void Walk(PoseHistory &h, double t0, double t1, double w, double v, double x0, double y = 1.6) {
  for (double t = t0; t < t1 - 1e-9; t += 0.01) h.Add(t, Yaw(w * (t - t0)), V3{x0 + v * (t - t0), y, 0});
}

}  // namespace

TEST_CASE("interpolation, speed, stillness") {
  PoseHistory h;
  Walk(h, 10, 13, 0, 0, 0);
  Walk(h, 13, 15, 40, 0.5, 0);
  M3 R;
  V3 p;
  REQUIRE(h.At(14.005, R, p));
  CHECK(p.x == doctest::Approx(0.5025));
  double w;
  REQUIRE(h.Speed(14.0, w));
  CHECK(w == doctest::Approx(40).epsilon(1e-3));
  CHECK(h.Still(12.9));
  CHECK(!h.Still(14.5));
  CHECK(!h.At(9.0, R, p));    // before the oldest pose
  CHECK(!h.At(20.0, R, p));   // after the newest pose
  V3 last;
  double tl;
  REQUIRE(h.Latest(last, &tl));
  CHECK(tl == doctest::Approx(14.99));
  CHECK(h.brk_id() == 0);
}

TEST_CASE("jump: a lasting move of the headset space is a break") {
  PoseHistory h;
  Walk(h, 10, 12, 0, 0, 0);
  Walk(h, 12, 13, 0, 0, 1.0, 1.8);  // 1 m sideways and 0.2 m up from one pose to the next, then still
  CHECK(h.brk_id() == 1);
  PoseBreak b = h.last_break();
  CHECK(b.t == doctest::Approx(12.0));
  CHECK(b.gap_s == doctest::Approx(0.01));
  CHECK(b.dist_m == doctest::Approx(std::hypot(1.0, 0.2)));
  CHECK(b.dy_m == doctest::Approx(0.2));
}

TEST_CASE("glitch: poses that come back are dropped") {
  PoseHistory h;
  Walk(h, 10, 12, 0, 0, 0);
  h.Add(12.0, Yaw(0), V3{3, 1.6, 0});  // one pose 3 m off
  Walk(h, 12.01, 13, 0, 0, 0);
  CHECK(h.brk_id() == 0);
  M3 R;
  V3 p;
  REQUIRE(h.At(12.0, R, p));
  CHECK(p.x == doctest::Approx(0.0));
}

TEST_CASE("fast head motion is no break") {
  PoseHistory h;
  // Turning at 300 deg/s; at 11 s the yaw steps 15 deg further and the turn goes on from there.
  for (double t = 10; t < 12 - 1e-9; t += 0.01) h.Add(t, Yaw(300 * (t - 10) + (t > 11 - 1e-9 ? 15 : 0)), V3{0, 1.6, 0});
  CHECK(h.brk_id() == 0);
}

TEST_CASE("stall: a gap over 1 s is a break") {
  PoseHistory h;
  Walk(h, 10, 11, 0, 0, 0);
  Walk(h, 12.5, 13, 0, 0, 0);
  CHECK(h.brk_id() == 1);
  CHECK(h.last_break().gap_s == doctest::Approx(1.51));
  M3 R;
  V3 p;
  CHECK(!h.At(12.0, R, p));  // no interpolation across more than 0.05 s
}

TEST_CASE("poses out of order are ignored") {
  PoseHistory h;
  h.Add(10.0, Yaw(0), V3{0, 0, 0});
  h.Add(10.01, Yaw(0), V3{1, 0, 0});
  h.Add(10.005, Yaw(0), V3{5, 0, 0});
  V3 p;
  double t;
  REQUIRE(h.Latest(p, &t));
  CHECK(t == 10.01);
  h.Clear();
  CHECK(!h.Latest(p));
}

// LHSync QPro: a streamer whose stream is down sends a few nearly still poses a second; the head's real pose follows.
TEST_CASE("trickle: a jump at its end is no break; its end is a resumption") {
  PoseHistory h;
  Walk(h, 10, 20, 0, 0, 0);
  for (double t = 20; t < 80 - 1e-9; t += 0.2) h.Add(t, Yaw(0.01 * (t - 20)), V3{0.001 * (t - 20), 1.6, 0});  // 5 a second
  Walk(h, 80, 82, 0, 0, 0.56);  // the real pose, 0.5 m away: a jump after a 0.2 s gap
  CHECK(h.brk_id() == 0);
  REQUIRE(h.resume_id() == 1);
  PoseResume r = h.last_resume();
  CHECK(r.t == doctest::Approx(80.0));
  CHECK(r.span_s == doctest::Approx(60.0).epsilon(0.01));
}

TEST_CASE("trickle: one short gap before a jump is still measured alone") {
  PoseHistory h;
  Walk(h, 10, 20, 0, 0, 0);
  Walk(h, 20.17, 21, 0, 0, 0.8);  // 0.17 s gap, then 0.8 m away: a jump (over 0.05 + 3 * 0.17 m), not a stall
  CHECK(h.brk_id() == 1);
  CHECK(h.resume_id() == 0);
}

TEST_CASE("trickle: a stream sparse from the start is its own rate, no trickle") {
  PoseHistory h;
  for (double t = 10; t < 40 - 1e-9; t += 0.1) h.Add(t, Yaw(0), V3{0, 1.6, 0});  // 10 a second throughout
  for (double t = 40; t < 41 - 1e-9; t += 0.1) h.Add(t, Yaw(0), V3{1.0, 1.6, 0});  // then 1 m away
  CHECK(h.brk_id() == 1);
  CHECK(h.resume_id() == 0);
}

TEST_CASE("Before: the newest pose at or before t, as it came") {
  PoseHistory h;
  h.Add(10.0, Yaw(0), V3{0, 0, 0});
  h.Add(10.2, Yaw(0), V3{1, 0, 0});
  Quat q;
  V3 p;
  REQUIRE(h.Before(10.1, q, p));
  CHECK(p.x == 0.0);
  REQUIRE(h.Before(10.2, q, p));
  CHECK(p.x == 1.0);
  CHECK(!h.Before(9.0, q, p));
}

TEST_CASE("trickle: a stray pair of poses inside it doesn't end it") {
  PoseHistory h;
  Walk(h, 10, 20, 0, 0, 0);
  for (double t = 20; t < 50 - 1e-9; t += 0.2) {
    h.Add(t, Yaw(0), V3{0, 1.6, 0});
    if (std::fabs(t - 30) < 1e-6) h.Add(t + 0.011, Yaw(0), V3{0, 1.6, 0});  // one pose 11 ms after another
  }
  Walk(h, 50, 52, 0, 0, 0.56);
  CHECK(h.brk_id() == 0);
  REQUIRE(h.resume_id() == 1);
  CHECK(h.last_resume().span_s == doctest::Approx(30.0).epsilon(0.01));
}
