// LHSync QPro: the light map places lamps from rays of a moving head, keeps base stations' rays out, carries and clears.
#include <cmath>
#include <random>
#include <vector>

#include "core/engine/light_map.h"
#include "core/math/mat.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;

namespace {

V3 Unit(V3 v) { return v * (1 / norm(v)); }

// A head swaying around (0, 1.2, 0) seeing every target once per step, directions with ~0.1 deg of noise.
void Look(LightMap &m, const std::vector<V3> &targets, int steps, std::mt19937 &rng, double t0 = 0) {
  std::normal_distribution<double> noise(0, 0.0017);
  for (int i = 0; i < steps; i++) {
    double a = i * 0.05;
    V3 o{0.4 * std::sin(a), 1.2 + 0.1 * std::sin(a * 1.7), 0.4 * std::cos(a * 0.8)};
    for (const V3 &p : targets) {
      V3 d = Unit(p - o);
      d = Unit(d + V3{noise(rng), noise(rng), noise(rng)});
      m.Add(t0 + i * 0.05, o, d);
    }
  }
}

const MappedLight *Near(const std::vector<MappedLight> &ls, V3 p, double r) {
  for (const MappedLight &l : ls)
    if (norm(l.p - p) < r) return &l;
  return nullptr;
}

}  // namespace

TEST_CASE("light map: lamps placed, base stations kept out") {
  std::mt19937 rng(7);
  LightMap m;
  const V3 lamp1{1.5, 2.4, -1.0}, lamp2{-1.2, 0.8, 2.0}, station{-1.1, 2.2, -1.4};
  Look(m, {lamp1, lamp2, station}, 50, rng);
  CHECK(m.Lights().empty());  // no alignment yet: nothing added
  m.SetStations({station});
  Look(m, {lamp1, lamp2, station}, 600, rng, 10);
  std::vector<MappedLight> ls = m.Lights();
  REQUIRE(ls.size() == 2);
  const MappedLight *a = Near(ls, lamp1, 0.05), *b = Near(ls, lamp2, 0.05);
  REQUIRE(a);
  REQUIRE(b);
  CHECK(a->n > 500);
  CHECK(Near(ls, station, 0.5) == nullptr);

  // headset space moved: the lights move with it
  const double yaw = 0.6;
  const V3 tj{0.3, 0.0, -0.2};
  m.Carry(yaw, tj);
  ls = m.Lights();
  CHECK(Near(ls, Ry(yaw) * lamp1 + tj, 0.05) != nullptr);
  CHECK(Near(ls, Ry(yaw) * lamp2 + tj, 0.05) != nullptr);

  m.Clear();
  CHECK(m.Lights().empty());
  CHECK(m.candidates() == 0);
}

TEST_CASE("light map: a lamp seen from one place only isn't placed") {
  std::mt19937 rng(3);
  LightMap m;
  m.SetStations({V3{5, 5, 5}});
  std::normal_distribution<double> noise(0, 0.0017);
  const V3 o{0, 1.2, 0}, lamp{1, 2, -2};
  for (int i = 0; i < 500; i++) m.Add(i * 0.05, o, Unit(Unit(lamp - o) + V3{noise(rng), noise(rng), noise(rng)}));
  CHECK(m.Lights().empty());
  CHECK(m.candidates() >= 1);
}

TEST_CASE("light map: a spot that moves with the head isn't a light") {
  std::mt19937 rng(5);
  std::normal_distribution<double> noise(0, 0.0017);
  LightMap m;
  m.SetStations({V3{5, 5, 5}});
  const V3 lamp{1.5, 2.4, -1.0};
  for (int i = 0; i < 800; i++) {
    double a = i * 0.05;
    V3 o{0.4 * std::sin(a), 1.2 + 0.1 * std::sin(a * 1.7), 0.4 * std::cos(a * 0.8)};
    V3 hand = o + V3{0.3 * std::cos(a * 0.3), -0.5, -0.4 + 0.2 * std::sin(a * 0.5)};  // a hand near the head, moving
    for (V3 p : {lamp, hand}) m.Add(i * 0.05, o, Unit(Unit(p - o) + V3{noise(rng), noise(rng), noise(rng)}));
  }
  std::vector<MappedLight> ls = m.Lights();
  REQUIRE(ls.size() == 1);
  CHECK(norm(ls[0].p - lamp) < 0.05);
  CHECK(ls[0].rms < 0.01);
}
