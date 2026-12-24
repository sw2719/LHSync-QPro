// LHSync QPro: see light_map.h.
#include "core/engine/light_map.h"

#include <algorithm>
#include <cmath>

#include "core/math/mat.h"

namespace lhsync {

namespace {

constexpr double kPi = 3.14159265358979323846;

// Smallest eigenvalue of the symmetric matrix a (xx, xy, xz, yy, yz, zz), by the trigonometric solution.
double MinEigen(const double a[6]) {
  double p1 = a[1] * a[1] + a[2] * a[2] + a[4] * a[4];
  double q = (a[0] + a[3] + a[5]) / 3;
  if (p1 < 1e-18) return std::min(a[0], std::min(a[3], a[5]));
  double p2 = (a[0] - q) * (a[0] - q) + (a[3] - q) * (a[3] - q) + (a[5] - q) * (a[5] - q) + 2 * p1;
  double p = std::sqrt(p2 / 6);
  double b[6] = {(a[0] - q) / p, a[1] / p, a[2] / p, (a[3] - q) / p, a[4] / p, (a[5] - q) / p};
  double r = (b[0] * (b[3] * b[5] - b[4] * b[4]) - b[1] * (b[1] * b[5] - b[4] * b[2]) +
              b[2] * (b[1] * b[4] - b[3] * b[2])) / 2;
  double phi = r <= -1 ? kPi / 3 : r >= 1 ? 0 : std::acos(r) / 3;
  return q + 2 * p * std::cos(phi + 2 * kPi / 3);
}

// Angle (rad, small-angle) between the ray (o, d) and the point p; a large number behind or too near the origin.
double RayAngle(V3 o, V3 d, V3 p) {
  V3 v = p - o;
  double along = dot(v, d);
  if (along < 0.2) return 1e9;
  return norm(v - d * along) / along;
}

}  // namespace

void LightMap::SetStations(const std::vector<V3> &stations) {
  std::lock_guard<std::mutex> g(m_);
  stations_ = stations;
}

void LightMap::Solve(Cand &c) const {
  // (A + w I) p = b + w prior
  const double w = kPriorWeight;
  double m[6] = {c.A[0] + w, c.A[1], c.A[2], c.A[3] + w, c.A[4], c.A[5] + w};
  V3 r = c.b + c.prior * w;
  double c00 = m[3] * m[5] - m[4] * m[4], c01 = m[2] * m[4] - m[1] * m[5], c02 = m[1] * m[4] - m[2] * m[3];
  double det = m[0] * c00 + m[1] * c01 + m[2] * c02;
  if (std::fabs(det) < 1e-12) return;
  double c11 = m[0] * m[5] - m[2] * m[2], c12 = m[1] * m[2] - m[0] * m[4], c22 = m[0] * m[3] - m[1] * m[1];
  c.p = V3{c00 * r.x + c01 * r.y + c02 * r.z, c01 * r.x + c11 * r.y + c12 * r.z, c02 * r.x + c12 * r.y + c22 * r.z} *
        (1 / det);
  c.placed = c.n >= kPlacedN && MinEigen(c.A) / c.n >= kSpread;
}

void LightMap::Add(double t, V3 o, V3 d) {
  std::lock_guard<std::mutex> g(m_);
  if (stations_.empty()) return;
  for (const V3 &s : stations_)
    if (RayAngle(o, d, s) < kStationNear) return;
  if (t - pruned_ >= kPruneEveryS) Prune(t);
  Cand *best = nullptr;
  double ba = kNear;
  for (Cand &c : c_) {
    double a = RayAngle(o, d, c.p);
    if (a < ba) ba = a, best = &c;
  }
  if (!best) {
    if ((int)c_.size() >= kMaxCandidates) {  // full: the one seen longest ago goes
      auto old = std::min_element(c_.begin(), c_.end(), [](const Cand &a, const Cand &b) { return a.last < b.last; });
      c_.erase(old);
    }
    c_.emplace_back();
    best = &c_.back();
    best->prior = o + d * kPriorDepth;
  }
  Cand &c = *best;
  double M[6] = {1 - d.x * d.x, -d.x * d.y, -d.x * d.z, 1 - d.y * d.y, -d.y * d.z, 1 - d.z * d.z};
  for (int i = 0; i < 6; i++) c.A[i] += M[i];
  V3 Mo{M[0] * o.x + M[1] * o.y + M[2] * o.z, M[1] * o.x + M[3] * o.y + M[4] * o.z,
        M[2] * o.x + M[4] * o.y + M[5] * o.z};
  c.b += Mo;
  c.c += dot(o, Mo);
  c.o_sum += o;
  c.n++;
  c.last = t;
  Solve(c);
}

void LightMap::Prune(double t) {
  pruned_ = t;
  c_.erase(std::remove_if(c_.begin(), c_.end(),
                          [&](const Cand &c) {
                            return t - c.last > kForgetS && c.n < kKeepN;
                          }),
           c_.end());
  // placed lights this near are one
  for (size_t i = 0; i < c_.size(); i++) {
    if (!c_[i].placed) continue;
    for (size_t j = i + 1; j < c_.size();) {
      if (c_[j].placed && norm(c_[j].p - c_[i].p) < kMergeM) {
        for (int k = 0; k < 6; k++) c_[i].A[k] += c_[j].A[k];
        c_[i].b += c_[j].b;
        c_[i].c += c_[j].c;
        c_[i].o_sum += c_[j].o_sum;
        c_[i].n += c_[j].n;
        c_[i].last = std::max(c_[i].last, c_[j].last);
        c_.erase(c_.begin() + (long)j);
        Solve(c_[i]);
      } else {
        j++;
      }
    }
  }
}

void LightMap::Carry(double yaw, V3 t) {
  std::lock_guard<std::mutex> g(m_);
  // A ray (o, d) becomes (R o + t, R d): A becomes R A R^T, b becomes R b + A' t (A' the new A)
  M3 R = Ry(yaw);
  for (Cand &c : c_) {
    M3 A;
    A.m[0][0] = c.A[0], A.m[0][1] = A.m[1][0] = c.A[1], A.m[0][2] = A.m[2][0] = c.A[2];
    A.m[1][1] = c.A[3], A.m[1][2] = A.m[2][1] = c.A[4], A.m[2][2] = c.A[5];
    M3 An = R * A * T(R);
    c.A[0] = An.m[0][0], c.A[1] = An.m[0][1], c.A[2] = An.m[0][2];
    c.A[3] = An.m[1][1], c.A[4] = An.m[1][2], c.A[5] = An.m[2][2];
    // c: sum of (R o + t)^T M' (R o + t) = sum o^T M o + 2 t^T R sum M o + t^T A' t
    c.c += 2 * dot(t, R * c.b) + dot(t, An * t);
    c.b = R * c.b + An * t;
    c.o_sum = R * c.o_sum + t * c.n;
    c.prior = R * c.prior + t;
    c.p = R * c.p + t;
  }
}

void LightMap::Clear() {
  std::lock_guard<std::mutex> g(m_);
  c_.clear();
}

std::vector<MappedLight> LightMap::Lights() const {
  std::lock_guard<std::mutex> g(m_);
  std::vector<MappedLight> out;
  for (const Cand &c : c_) {
    if (!c.placed || c.n < kShownN) continue;
    // the rays' rms miss of p: sum |M (p - o)|^2 = p^T A p - 2 p^T b + c
    V3 Ap{c.A[0] * c.p.x + c.A[1] * c.p.y + c.A[2] * c.p.z, c.A[1] * c.p.x + c.A[3] * c.p.y + c.A[4] * c.p.z,
          c.A[2] * c.p.x + c.A[4] * c.p.y + c.A[5] * c.p.z};
    double rms = std::sqrt(std::max(0.0, dot(c.p, Ap) - 2 * dot(c.p, c.b) + c.c) / c.n);
    double dist = norm(c.p - c.o_sum * (1.0 / c.n));
    if (rms <= std::max(kTightM, kTightFrac * dist)) out.push_back(MappedLight{c.p, c.n, rms});
  }
  std::sort(out.begin(), out.end(), [](const MappedLight &a, const MappedLight &b) { return a.n > b.n; });
  if ((int)out.size() > kMaxShown) out.resize(kMaxShown);
  return out;
}

size_t LightMap::candidates() const {
  std::lock_guard<std::mutex> g(m_);
  return c_.size();
}

}  // namespace lhsync
