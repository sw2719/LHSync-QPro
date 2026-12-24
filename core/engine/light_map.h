// LHSync QPro: the bright spots no base station explains (lamps, windows, glare), placed where their rays from many head
// positions meet, for the Room page only. Nothing in the solver reads it.
#pragma once
#include <mutex>
#include <vector>

#include "core/math/vec.h"

namespace lhsync {

struct MappedLight {
  V3 p;            // headset space (m)
  int n = 0;       // sightings
  double rms = 0;  // m, how far its rays pass from p (rms)
};

class LightMap {
 public:
  static constexpr double kNear = 0.035;         // rad (2 deg): a ray within this of a light's place is that light's
  static constexpr double kStationNear = 0.087;  // rad (5 deg): a ray this near a base station's direction is its own
  static constexpr double kSpread = 0.0012;      // a light is placed when its rays' smallest spread (sin^2 of ~2 deg)
  static constexpr int kPlacedN = 15;            //   holds over this many rays
  static constexpr int kShownN = 50;             // a placed light with this many sightings is shown,
  static constexpr double kTightM = 0.03;        //   when its rays miss its place by at most this (rms, m)
  static constexpr double kTightFrac = 0.015;    //   or this share of its distance from where they came from
  static constexpr int kMaxShown = 60;
  static constexpr int kMaxCandidates = 300;
  static constexpr double kPriorDepth = 2.0;     // m, where a light seen once is taken to be, with kPriorWeight
  static constexpr double kPriorWeight = 0.02;
  static constexpr double kMergeM = 0.10;        // placed lights this near are one
  static constexpr double kForgetS = 300;        // s, a light not seen this long, with under kKeepN sightings, goes
  static constexpr int kKeepN = 100;
  static constexpr double kPruneEveryS = 1.0;

  // The base stations in headset space; their spots aren't lights. Empty (no alignment): nothing is added.
  void SetStations(const std::vector<V3> &stations);
  // A bright spot's ray in headset space at pose time t (s).
  void Add(double t, V3 o, V3 d);
  // Headset space moved (a carried pose break): new = Ry(yaw) * old + t.
  void Carry(double yaw, V3 t);
  void Clear();
  // The placed lights with kShownN sightings or more, most seen first, at most kMaxShown.
  std::vector<MappedLight> Lights() const;
  size_t candidates() const;

 private:
  struct Cand {
    double A[6] = {0, 0, 0, 0, 0, 0};  // sum of (I - d d^T) over its rays: xx, xy, xz, yy, yz, zz
    V3 b;                              // sum of (I - d d^T) o
    double c = 0;                      // sum of o^T (I - d d^T) o: with A and b, the rays' squared misses of p
    V3 o_sum;                          // sum of the rays' origins
    V3 prior;                          // where its first ray puts it (kPriorDepth along)
    V3 p;                              // its place: least squares with the prior
    int n = 0;
    double last = 0;
    bool placed = false;
  };
  void Solve(Cand &c) const;
  void Prune(double t);

  mutable std::mutex m_;
  std::vector<V3> stations_;
  std::vector<Cand> c_;
  double pruned_ = -1e9;
};

}  // namespace lhsync
