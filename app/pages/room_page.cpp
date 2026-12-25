// LHSync QPro: the Room tab: the base stations, SteamVR's play area and the headset in 3D, as SteamVR places them in its
// standing space (PageModel::room, read by the dashboard overlay). Drag to turn the view, the wheel zooms, a base
// station picked shows its details.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>

#include "app/pages/page_app.h"
#include "app/pages/page_util.h"
#include "ui/theme.h"

namespace lhsync {
namespace pages {

using namespace ui;
using namespace ui::theme;

namespace {

constexpr float kPi = 3.14159265f;
constexpr float kFovDeg = 45;        // vertical field of view of the camera
constexpr float kSeenNowS = 15;      // a base station seen within this is "seen now"
constexpr float kLinkS = 2;          // lines from the headset to the base stations seen within this
constexpr float kPanelWidth = 300;
constexpr Color kGrid = Rgb(0x333333);
constexpr Color kGridMajor = Rgb(0x404040);
constexpr Color kPanel = Rgb(0x323232);
constexpr Color kStationBody = Rgb(0x3A3F4A);
constexpr Color kHeadBody = Rgb(0x8A8F99);
constexpr Color kNotSeen = Rgb(0x8A8A8A);
constexpr Color kLight = Rgb(0xFF9F43);
constexpr float kBelowFloor = -0.1f;  // m, a light this far under the floor isn't drawn

struct V {
  float x = 0, y = 0, z = 0;
};
V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V operator*(V a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float Dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V Cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Len(V a) { return std::sqrt(Dot(a, a)); }
V Unit(V a) {
  float l = Len(a);
  return l > 1e-6f ? a * (1 / l) : V{0, 0, 1};
}
V Rot(const float r[9], V v) {
  return {r[0] * v.x + r[1] * v.y + r[2] * v.z, r[3] * v.x + r[4] * v.y + r[5] * v.z, r[6] * v.x + r[7] * v.y + r[8] * v.z};
}
V At(const RoomPose &p) { return {p.p[0], p.p[1], p.p[2]}; }

Color Shade(Color c, float k) {
  auto ch = [k](uint8_t v) { return (uint8_t)std::max(0.0f, std::min(255.0f, v * k)); };
  return Color{ch(c.r), ch(c.g), ch(c.b), c.a};
}
Color Alpha(Color c, float a) { return Color{c.r, c.g, c.b, (uint8_t)(255 * a)}; }

// Perspective camera around a target.
struct Cam {
  V eye, fwd, right, up;
  float cx = 0, cy = 0, f = 1;

  void Set(V target, float yaw_deg, float pitch_deg, float dist, const Rect &view) {
    float yaw = yaw_deg * kPi / 180, pitch = pitch_deg * kPi / 180;
    eye = target + V{std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)} * dist;
    fwd = Unit(target - eye);
    right = Unit(Cross(fwd, V{0, 1, 0}));
    up = Cross(right, fwd);
    cx = view.x + view.w / 2;
    cy = view.y + view.h / 2;
    f = view.h / (2 * std::tan(kFovDeg / 2 * kPi / 180));
  }
  // Page units per metre at a depth.
  float Scale(float depth) const { return f / std::max(0.05f, depth); }
  bool Project(V p, float &sx, float &sy, float &depth) const {
    V d = p - eye;
    depth = Dot(d, fwd);
    if (depth < 0.05f) return false;
    sx = cx + f * Dot(d, right) / depth;
    sy = cy - f * Dot(d, up) / depth;
    return true;
  }
  // A segment cut at the near plane.
  bool Segment(V a, V b, float &ax, float &ay, float &bx, float &by) const {
    float da = Dot(a - eye, fwd), db = Dot(b - eye, fwd), d;
    const float n = 0.05f;
    if (da < n && db < n) return false;
    if (da < n) a = a + (b - a) * ((n - da) / (db - da));
    if (db < n) b = b + (a - b) * ((n - db) / (da - db));
    return Project(a, ax, ay, d) && Project(b, bx, by, d);
  }
};

// What the view draws: the room, the stations' status, whether aligned.
struct RoomData {
  RoomModel room;
  std::vector<StationInfo> stations;
  bool aligned = false;
  struct L {
    V p;
    int n;
  };
  std::vector<L> lights;  // standing space
};

const StationInfo *StatusOf(const RoomData &m, const std::string &serial) {
  for (const StationInfo &s : m.stations)
    if (s.serial == serial) return &s;
  return nullptr;
}

Color SeenColor(const StationInfo *s) {
  if (!s || !Has(s->seen_s) || s->seen_s < 0) return kNotSeen;
  return s->seen_s < kSeenNowS ? kSuccess : kCaution;
}

std::string ShortName(const std::string &serial) { return serial.compare(0, 4, "LHB-") == 0 ? serial.substr(4) : serial; }

// The room's centre and the camera's distance that shows all of it.
void Frame(const RoomData &m, bool play, V &target, float &dist) {
  V lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
  auto take = [&](V p) {
    lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
    hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
  };
  for (const RoomStation &s : m.room.stations) take(At(s.pose));
  if (m.room.head_ok) take(At(m.room.head));
  if (play)
    for (auto &c : m.room.play) take(V{c[0], c[1], c[2]});
  if (lo.x > hi.x) lo = hi = V{0, 1, 0};
  take(V{lo.x, 0, lo.z});  // the floor
  target = (lo + hi) * 0.5f;
  dist = std::max(2.5f, Len(hi - lo) / 2 / std::sin(kFovDeg / 2 * kPi / 180) * 0.85f);
}

class RoomCanvas : public Widget {
 public:
  RoomCanvas(const PageModel &m, const RoomView &view, const Rect &box_) : view_(view) {
    m_.room = m.room;
    m_.stations = m.status.stations;
    m_.aligned = m.status.has_alignment;
    if (view.lights && m.room.raw_ok)  // the light map's lights, raw tracking space to standing space
      for (const LightInfo &l : m.status.lights) {
        const float *r = m.room.raw;
        V p{r[0] * l.p[0] + r[1] * l.p[1] + r[2] * l.p[2] + r[3], r[4] * l.p[0] + r[5] * l.p[1] + r[6] * l.p[2] + r[7],
            r[8] * l.p[0] + r[9] * l.p[1] + r[10] * l.p[2] + r[11]};
        if (p.y >= kBelowFloor) m_.lights.push_back({p, l.n});
      }
    box = box_;
    action = "room:view";
    play_ = m.room.play_ok && m_.aligned;
    V target;
    float dist;
    Frame(m_, play_, target, dist);
    cam_.Set(target, view.yaw_deg, view.pitch_deg, dist / view.zoom, box);
    for (const RoomStation &s : m.room.stations) {
      Spot sp;
      sp.serial = s.serial;
      float d;
      sp.shown = cam_.Project(At(s.pose), sp.x, sp.y, d);
      sp.r = std::max(18.0f, cam_.Scale(d) * 0.12f);
      spots_.push_back(sp);
    }
  }

  bool Hit(float x, float y) const override { return box.Contains(x, y); }

  std::string HitAction(float x, float y) const override {
    if (!box.Contains(x, y)) return std::string();
    for (const Spot &s : spots_)
      if (s.shown && std::fabs(x - s.x) <= s.r && y >= s.y - s.r - 26 && y <= s.y + s.r) return "room:pick:" + s.serial;
    return action;
  }

  void Draw(Canvas &cv, const DrawState &) const override {
    cv.FillRect(box, kRadius, kCard);
    cv.StrokeRect(Rect{box.x + 0.5f, box.y + 0.5f, box.w - 1, box.h - 1}, kRadius, kCardStroke, 1);
    float mx = box.x + box.w / 2, my = box.y + box.h / 2;
    if (!m_.room.vr) {
      cv.Text(mx, my - 8, Str("room.no_vr.title"), Type::Body, kText, Align::Center);
      cv.Text(mx, my + 22, Str("room.no_vr.text"), Type::Caption, kTextSecondary, Align::Center);
      return;
    }
    if (m_.room.stations.empty()) {
      cv.Text(mx, my - 8, Str("room.none.title"), Type::Body, kText, Align::Center);
      cv.Text(mx, my + 22, Str("room.none.text"), Type::Caption, kTextSecondary, Align::Center);
      return;
    }
    cv.PushClip(box);
    DrawFloor(cv);
    DrawItems(cv);
    DrawLegend(cv);
    DrawPanel(cv);
    cv.PopClip();
  }

 private:
  struct Spot {
    std::string serial;
    bool shown = false;
    float x = 0, y = 0, r = 0;
  };
  struct Item {
    float depth;
    std::function<void()> draw;
  };

  void Line3(Canvas &cv, V a, V b, Color c, float w) const {
    float ax, ay, bx, by;
    if (cam_.Segment(a, b, ax, ay, bx, by)) cv.Line(ax, ay, bx, by, c, w);
  }

  bool Poly(const V *p, int n, Path &path) const {
    for (int i = 0; i < n; i++) {
      float x, y, d;
      if (!cam_.Project(p[i], x, y, d)) return false;
      if (i == 0) path.MoveTo(x, y);
      else path.LineTo(x, y);
    }
    path.Close();
    return true;
  }

  // The floor: half-metre lines around what's on it, and SteamVR's play area under what LHSync aligned to it.
  void DrawFloor(Canvas &cv) const {
    float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
    auto span = [&](V q) {
      x0 = std::min(x0, q.x), x1 = std::max(x1, q.x), z0 = std::min(z0, q.z), z1 = std::max(z1, q.z);
    };
    for (const RoomStation &s : m_.room.stations) span(At(s.pose));
    if (m_.room.head_ok) span(At(m_.room.head));
    if (play_)
      for (auto &c : m_.room.play) span(V{c[0], c[1], c[2]});
    x0 = std::floor(x0 * 2 - 1) / 2, x1 = std::ceil(x1 * 2 + 1) / 2;
    z0 = std::floor(z0 * 2 - 1) / 2, z1 = std::ceil(z1 * 2 + 1) / 2;
    for (float x = x0; x <= x1 + 1e-4f; x += 0.5f) {
      bool major = std::fabs(x - std::round(x)) < 1e-4f;
      Line3(cv, {x, 0, z0}, {x, 0, z1}, major ? kGridMajor : kGrid, major ? 1.5f : 1);
    }
    for (float z = z0; z <= z1 + 1e-4f; z += 0.5f) {
      bool major = std::fabs(z - std::round(z)) < 1e-4f;
      Line3(cv, {x0, 0, z}, {x1, 0, z}, major ? kGridMajor : kGrid, major ? 1.5f : 1);
    }
    if (!play_) return;
    V c[4];
    for (int k = 0; k < 4; k++) c[k] = V{m_.room.play[k][0], m_.room.play[k][1], m_.room.play[k][2]};
    Path path;
    if (Poly(c, 4, path)) {
      cv.FillPath(path, Alpha(kAccent, 0.10f));
      cv.StrokePath(path, Alpha(kAccent, 0.8f), 2);
    } else {
      for (int k = 0; k < 4; k++) Line3(cv, c[k], c[(k + 1) % 4], kAccent, 2);
    }
  }

  // A box: centre, rotation, half sizes; its faces lit from above, the -z face (a base station's front, a headset's
  // visor) in its own colour.
  void Box(Canvas &cv, V ctr, const float *r, V hs, Color body, Color front) const {
    static const int face[6][4] = {{1, 3, 7, 5}, {0, 4, 6, 2}, {2, 6, 7, 3}, {0, 1, 5, 4}, {4, 5, 7, 6}, {0, 2, 3, 1}};
    static const V normal[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    const V light = Unit(V{0.4f, 1, 0.25f});
    V corner[8];
    for (int k = 0; k < 8; k++)
      corner[k] = ctr + Rot(r, V{(k & 1) ? hs.x : -hs.x, (k & 2) ? hs.y : -hs.y, (k & 4) ? hs.z : -hs.z});
    for (int f = 0; f < 6; f++) {
      V n = Rot(r, normal[f]);
      V on = ctr + n * (f < 2 ? hs.x : f < 4 ? hs.y : hs.z);
      if (Dot(n, cam_.eye - on) <= 0) continue;  // facing away
      V q[4];
      for (int k = 0; k < 4; k++) q[k] = corner[face[f][k]];
      Path path;
      if (!Poly(q, 4, path)) continue;
      float lit = 0.55f + 0.45f * std::max(0.0f, Dot(n, light));
      cv.FillPath(path, Shade(f == 5 ? front : body, lit));
      cv.StrokePath(path, Shade(body, 0.45f), 1);
    }
  }

  void DrawItems(Canvas &cv) const {
    std::vector<Item> items;
    for (const RoomStation &st : m_.room.stations) {
      V at = At(st.pose);
      float sx, sy, d;
      if (!cam_.Project(at, sx, sy, d)) continue;
      const StationInfo *si = StatusOf(m_, st.serial);
      Color sc = SeenColor(si);
      bool sel = st.serial == view_.selected;
      const float *r = st.pose.r;
      items.push_back({d + 0.3f, [=, &cv] {  // its drop to the floor
                         float ax, ay, bx, by;
                         if (cam_.Segment(at, V{at.x, 0, at.z}, ax, ay, bx, by)) {
                           cv.Line(ax, ay, bx, by, Alpha(kTextTertiary, 0.5f), 1);
                           cv.FillCircle(bx, by, 3, Alpha(kTextTertiary, 0.5f));
                         }
                       }});
      items.push_back({d + 0.01f, [=, &cv] {  // where it faces; for the one picked, its field of view (150 x 110 deg)
                         V fwd = Rot(r, V{0, 0, -1});
                         if (sel) {
                           const float th = std::tan(75 * kPi / 180), tv = std::tan(55 * kPi / 180);
                           V k[4];
                           for (int q = 0; q < 4; q++)
                             k[q] = at + Unit(Rot(r, V{(q == 0 || q == 3) ? -th : th, q < 2 ? tv : -tv, -1})) * 0.9f;
                           Path path;
                           bool ok = Poly(k, 4, path);
                           if (ok) cv.FillPath(path, Alpha(sc, 0.08f));
                           for (int q = 0; q < 4; q++) Line3(cv, at, k[q], Alpha(sc, 0.45f), 1);
                           if (ok) cv.StrokePath(path, Alpha(sc, 0.45f), 1);
                         }
                         Line3(cv, at, at + fwd * 0.35f, Alpha(sc, 0.8f), 2);
                       }});
      std::string name = ShortName(st.serial);
      items.push_back({d, [=, &cv] {
                         Box(cv, at, r, V{0.08f, 0.08f, 0.06f}, kStationBody, Shade(sc, 0.9f));  // twice its size
                         float rr = std::max(8.0f, cam_.Scale(d) * 0.1f);
                         if (sel) cv.StrokeCircle(sx, sy, std::max(16.0f, cam_.Scale(d) * 0.16f), kText, 2);
                         cv.Text(sx, sy - rr - 14, name, Type::Caption, sel ? kText : kTextSecondary, Align::Center);
                       }});
    }
    for (const RoomData::L &l : m_.lights) {  // the light map's lights: dots, larger the more seen
      float sx, sy, d;
      if (!cam_.Project(l.p, sx, sy, d)) continue;
      float r = std::max(2.5f, std::min(7.0f, cam_.Scale(d) * 0.012f * (1 + std::log10((float)std::max(1, l.n)) / 2)));
      items.push_back({d, [=, &cv] { cv.FillCircle(sx, sy, r, Alpha(kLight, 0.85f)); }});
    }
    if (m_.room.head_ok) {
      V at = At(m_.room.head);
      const float *r = m_.room.head.r;
      float sx, sy, d;
      if (cam_.Project(at, sx, sy, d)) {
        for (const RoomStation &st : m_.room.stations) {  // lines to the base stations its cameras see now
          const StationInfo *si = StatusOf(m_, st.serial);
          if (!si || !Has(si->seen_s) || si->seen_s < 0 || si->seen_s > kLinkS) continue;
          V to = At(st.pose);
          float da, db, x, y;
          cam_.Project(to, x, y, db);
          da = d;
          items.push_back({(da + db) / 2 + 0.2f, [=, &cv] { Line3(cv, at, to, Alpha(kSuccess, 0.35f), 2); }});
        }
        items.push_back({d + 0.3f, [=, &cv] {
                           float ax, ay, bx, by;
                           if (cam_.Segment(at, V{at.x, 0, at.z}, ax, ay, bx, by)) {
                             float dd = Dot(V{at.x, 0, at.z} - cam_.eye, cam_.fwd);
                             cv.Line(ax, ay, bx, by, Alpha(kTextTertiary, 0.5f), 1);
                             cv.StrokeCircle(bx, by, std::max(4.0f, cam_.Scale(dd) * 0.2f), Alpha(kSuccess, 0.5f), 1.5f);
                           }
                         }});
        items.push_back({d, [=, &cv] {
                           Line3(cv, at, at + Rot(r, V{0, 0, -1}) * 0.5f, Alpha(kSuccess, 0.7f), 2);
                           Box(cv, at, r, V{0.12f, 0.07f, 0.08f}, kHeadBody, kSuccess);
                         }});
      }
    }
    std::stable_sort(items.begin(), items.end(), [](const Item &a, const Item &b) { return a.depth > b.depth; });
    for (const Item &it : items) it.draw();
  }

  // The legend, bottom left.
  void DrawLegend(Canvas &cv) const {
    float lx = box.x + 22, ly = box.Bottom() - 20;
    auto key = [&](Color c, const char *what) {
      cv.FillCircle(lx + 6, ly - 5, 6, c);
      std::string t = Str(what);
      cv.Text(lx + 18, ly, t, Type::Caption, kTextSecondary, Align::Left);
      lx += 18 + cv.MeasureText(t, Type::Caption) + 22;
    };
    key(kSuccess, "room.seen_now");
    key(kCaution, "room.seen_earlier");
    key(kNotSeen, "room.not_seen");
    if (!m_.lights.empty()) key(kLight, "room.light");
    if (play_) key(kAccent, "room.play_area");
  }

  // What's picked, or what's there, top right.
  void DrawPanel(Canvas &cv) const {
    float pw = kPanelWidth, px = box.Right() - 16 - pw, py = box.y + 16;
    const RoomStation *st = nullptr;
    for (const RoomStation &s : m_.room.stations)
      if (s.serial == view_.selected) st = &s;
    float ry = 0;
    auto row = [&](const std::string &k, const std::string &v, Color vc) {
      cv.Text(px + 20, ry, k, Type::Caption, kTextSecondary, Align::Left);
      cv.Text(px + pw - 20, ry, v, Type::Caption, vc, Align::Right);
      ry += 30;
    };
    bool aligned = m_.aligned;
    if (st) {
      const StationInfo *si = StatusOf(m_, st->serial);
      cv.FillRect(Rect{px, py, pw, 276}, 8, kPanel);
      cv.FillCircle(px + 26, py + 30, 6, SeenColor(si));
      cv.Text(px + 42, py + 37, st->serial, Type::Body, kText, Align::Left);
      ry = py + 76;
      V fwd = Rot(st->pose.r, V{0, 0, -1});
      float down = std::atan2(-fwd.y, std::hypot(fwd.x, fwd.z)) * 180 / kPi;
      row(Str(aligned ? "room.height" : "room.height_steamvr"), Fmt("%.2f m", st->pose.p[1]), kText);
      row(Str("room.tilted"), Fmt("%.0f°", down), kText);
      row(Str("room.distance"), si && Has(si->distance_m) && si->distance_m > 0 ? Fmt("%.1f m", si->distance_m)
                                                                              : std::string(Str("value.none")),
          kText);
      std::string seen = Str("value.none");
      if (si && Has(si->seen_s) && si->seen_s >= 0)
        seen = si->seen_s < 1 ? std::string(Str("stats.now")) : StrFill("room.ago", {{"t", Duration(si->seen_s)}});
      row(Str("room.seen"), seen, kText);
      row(Str("room.sightings"), si && Has(si->support) ? Fmt("%.0f", si->support) : std::string(Str("value.none")),
          kText);
      std::string ch = Str("value.none");
      Color chc = kText;
      if (si && si->channel) {
        ch = Fmt("%d", si->channel);
        if (si->heard > 0 && si->heard_by >= 0.05) {
          if (si->heard == si->channel) chc = kSuccess;
          else {
            ch = StrFill("room.seen_as", {{"c", Fmt("%d", si->channel)}, {"h", Fmt("%d", si->heard)}});
            chc = kCaution;
          }
        }
      }
      row(Str("room.channel"), ch, chc);
      // LHSync QPro: how far station refinement moved its place
      row(Str("room.refined"), si && Has(si->refined_mm) ? Fmt("%.1f mm", si->refined_mm) : std::string(Str("value.none")),
          kText);
    } else {
      bool lights = view_.lights;
      cv.FillRect(Rect{px, py, pw, (aligned ? 90.0f : 120.0f) + (lights ? 30.0f : 0.0f)}, 8, kPanel);
      ry = py + 34;
      row(Str("room.stations"), Fmt("%d", (int)m_.room.stations.size()), kText);
      if (lights) row(Str("room.lights_n"), Fmt("%d", (int)m_.lights.size()), kText);
      cv.Text(px + 20, ry + 4, Str("room.pick"), Type::Caption, kTextTertiary, Align::Left);
      if (!aligned) cv.Text(px + 20, ry + 34, Str("room.not_aligned"), Type::Caption, kCaution, Align::Left);
    }
  }

  RoomData m_;
  RoomView view_;
  bool play_ = false;
  Cam cam_;
  std::vector<Spot> spots_;
};

}  // namespace

float RoomFacingYaw(const PageModel &m) {
  if (!m.room.head_ok) return RoomView{}.yaw_deg;
  V fwd = Rot(m.room.head.r, V{0, 0, -1});
  if (std::hypot(fwd.x, fwd.z) < 0.2f) return RoomView{}.yaw_deg;
  return std::atan2(-fwd.x, -fwd.z) * 180 / kPi;
}

std::string StationLabel::Key() const {
  char c[48];
  std::snprintf(c, sizeof c, "|%02x%02x%02x|%02x%02x%02x|", channel_color.r, channel_color.g, channel_color.b, dot.r,
                dot.g, dot.b);
  return name + "|" + channel + c + seen + "|" + sightings;
}

StationLabel StationLabelOf(const PageModel &m, const std::string &serial) {
  StationLabel l;
  RoomData d;
  d.stations = m.status.stations;
  const StationInfo *si = StatusOf(d, serial);
  l.name = serial;
  l.dot = SeenColor(si);
  l.channel = Str("value.none");
  l.channel_color = kText;
  if (si && si->channel) {
    l.channel = Fmt("%d", si->channel);
    if (si->heard > 0 && si->heard_by >= 0.05) {
      if (si->heard == si->channel) l.channel_color = kSuccess;
      else {
        l.channel = StrFill("room.seen_as", {{"c", Fmt("%d", si->channel)}, {"h", Fmt("%d", si->heard)}});
        l.channel_color = kCaution;
      }
    }
  }
  l.seen = Str("value.none");
  if (si && Has(si->seen_s) && si->seen_s >= 0)
    l.seen = si->seen_s < 1 ? std::string(Str("stats.now")) : StrFill("room.ago", {{"t", Duration(si->seen_s)}});
  l.sightings = si && Has(si->support) && m.status.has_alignment ? Fmt("%.0f", si->support) : std::string(Str("value.none"));
  return l;
}

void DrawStationLabel(Canvas &cv, const StationLabel &l) {
  Rect r{0, 0, kLabelWidth, kLabelHeight};
  cv.FillRect(r, 18, Alpha(kPage, 0.9f));
  cv.StrokeRect(r.Inset(0.75f), 18, Rgb(0x454545), 1.5f);
  cv.FillCircle(26, 30, 7, l.dot);
  cv.Text(42, 37, l.name, Type::Body, kText, Align::Left);
  auto row = [&](float y, const char *k, const std::string &v, Color vc) {
    cv.Text(20, y, Str(k), Type::Caption, kTextSecondary, Align::Left);
    cv.Text(300, y, v, Type::Caption, vc, Align::Right);
  };
  row(70, "room.channel", l.channel, l.channel_color);
  row(94, "room.seen", l.seen, kText);
  row(118, "room.sightings", l.sightings, kText);
}

float BuildRoomPage(PageContext &c) {
  Scene &sc = c.scene;
  float bottom = c.page_h - kBottomPadding;
  float by = bottom - kButtonHeight;
  Rect view{kMargin, kContentTop - c.scroll, kContentRight - kMargin, by - 16 - kContentTop};
  sc.Add<RoomCanvas>(Scene::Content, c.m, c.ui.room, view);
  float x = kMargin;
  for (auto &b : {std::make_pair("room.reset_view", "room:reset"), std::make_pair("room.top_view", "room:top"),
                  std::make_pair("room.lights", "room:lights")}) {
    std::string t = Str(b.first);
    float w = ButtonWidth(c.measure, t);
    bool on = std::string(b.second) == "room:lights" && c.ui.room.lights;
    sc.Add<Button>(Scene::Content, Rect{x, by - c.scroll, w, kButtonHeight}, t, on ? Button::Accent : Button::OnPage,
                   b.second);
    x += w + kControlGap;
  }
  sc.Add<Label>(Scene::Content, c.measure, kContentRight, by + kButtonBaseline - c.scroll, Str("room.hint"),
                Type::Caption, kTextTertiary, Align::Right);
  return bottom;
}

}  // namespace pages
}  // namespace lhsync
