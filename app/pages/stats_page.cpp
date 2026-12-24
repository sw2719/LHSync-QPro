// LHSync QPro: the Statistics tab: this session as the app saw it (PageModel::history): four tiles and four charts over
// the last 10 minutes or the whole session.
#include <algorithm>
#include <cmath>
#include <limits>

#include "app/pages/page_app.h"
#include "app/pages/page_util.h"
#include "ui/theme.h"

namespace lhsync {
namespace pages {

using namespace ui;
using namespace ui::theme;

namespace {

constexpr float kTileHeight = 100;
constexpr float kGap = 16;
constexpr double kBreakS = 3;  // a gap over this between samples breaks a chart's line
constexpr Color kSeries[HistorySample::kStations] = {Rgb(0x60CDFF), Rgb(0x6CCB5F), Rgb(0xFCE100), Rgb(0xC084FC),
                                                     Rgb(0xFFB86C), Rgb(0xFF99A4), Rgb(0xF472B6), Rgb(0x9A9A9A)};

void Card(Canvas &cv, const Rect &r) {
  cv.FillRect(r, kRadius, kCard);
  cv.StrokeRect(Rect{r.x + 0.5f, r.y + 0.5f, r.w - 1, r.h - 1}, kRadius, kCardStroke, 1);
}

class Tile : public Widget {
 public:
  Tile(const Rect &r, std::string name, std::string value, std::string more, Color vc)
      : name_(std::move(name)), value_(std::move(value)), more_(std::move(more)), vc_(vc) {
    box = r;
  }
  bool Hit(float, float) const override { return false; }
  void Draw(Canvas &cv, const DrawState &) const override {
    Card(cv, box);
    cv.PushClip(box.Inset(4));
    cv.Text(box.x + 20, box.y + 30, name_, Type::Caption, kTextSecondary, Align::Left);
    cv.Text(box.x + 20, box.y + 64, value_, Type::StateTitle, vc_, Align::Left);
    cv.Text(box.x + 20, box.y + 88, more_, Type::Caption, kTextTertiary, Align::Left);
    cv.PopClip();
  }

 private:
  std::string name_, value_, more_;
  Color vc_;
};

// A chart of series over [t0, t1]: at most two points per unit of width (the extremes within it), lines broken across
// gaps in the samples.
class Chart : public Widget {
 public:
  struct Series {
    Color color;
    std::vector<std::pair<double, float>> pts;  // t, value
  };
  struct Key {
    Color color;
    std::string name;
  };
  Chart(const Rect &r, std::string title, const char *fmt, std::vector<Series> series, std::vector<Key> keys, double t0,
        double t1, double floor_max)
      : title_(std::move(title)), fmt_(fmt), series_(std::move(series)), keys_(std::move(keys)), t0_(t0), t1_(t1) {
    box = r;
    double vmax = 0;
    for (const Series &s : series_)
      for (auto &p : s.pts) vmax = std::max(vmax, (double)p.second);
    top_ = floor_max;
    if (vmax > top_) {  // a round top: 1, 2 or 5 times a power of ten
      double e = std::pow(10, std::floor(std::log10(vmax)));
      top_ = vmax <= e ? e : vmax <= 2 * e ? 2 * e : vmax <= 5 * e ? 5 * e : 10 * e;
    }
  }
  bool Hit(float, float) const override { return false; }

  void Draw(Canvas &cv, const DrawState &) const override {
    Card(cv, box);
    float tx = box.x + 20, ty = box.y + 30;
    cv.Text(tx, ty, title_, Type::Caption, kTextSecondary, Align::Left);
    float kx = tx + cv.MeasureText(title_, Type::Caption) + 18;
    for (const Key &k : keys_) {  // the series' colours, after the title
      cv.FillCircle(kx + 5, ty - 5, 5, k.color);
      cv.Text(kx + 14, ty, k.name, Type::Caption, kTextTertiary, Align::Left);
      kx += 14 + cv.MeasureText(k.name, Type::Caption) + 14;
    }
    float gx = box.x + 20, gy = box.y + 48, gw = box.w - 40 - 56, gh = box.h - 48 - 34;
    for (int k = 0; k <= 2; k++) {
      double v = top_ * k / 2;
      float ly = gy + gh - std::round(gh * k / 2.0f);
      cv.Line(gx, ly, gx + gw, ly, k ? Rgb(0x353535) : Rgb(0x454545), 1);
      cv.Text(gx + gw + 8, ly + 6, Fmt(fmt_, v), Type::Caption, kTextTertiary, Align::Left);
    }
    double span = t1_ - t0_;
    std::string ago = span >= 5400 ? StrFill("stats.h_ago", {{"n", Fmt("%.1f", span / 3600)}})
                                   : StrFill("stats.min_ago", {{"n", Fmt("%.0f", span / 60)}});
    cv.Text(gx, gy + gh + 24, ago, Type::Caption, kTextTertiary, Align::Left);
    cv.Text(gx + gw, gy + gh + 24, Str("stats.now"), Type::Caption, kTextTertiary, Align::Right);
    bool any = false;
    for (const Series &s : series_) any = any || !s.pts.empty();
    if (!any) {
      cv.Text(gx + gw / 2, gy + gh / 2 + 6, Str("stats.no_data"), Type::Caption, kTextTertiary, Align::Center);
      return;
    }
    for (const Series &s : series_) {
      Path path;
      int n = 0;
      double last_t = -1;
      float lx = 0, ly = 0;
      auto flush = [&] {
        if (n == 1) cv.FillCircle(lx, ly, 1.5f, s.color);
        else if (n > 1) cv.StrokePath(path, s.color, 2);
        path = Path();
        n = 0;
      };
      for (auto &p : s.pts) {
        if (last_t >= 0 && p.first - last_t > kBreakS) flush();
        last_t = p.first;
        lx = gx + (float)((p.first - t0_) / std::max(1.0, span) * gw);
        ly = gy + gh - (float)std::min(1.0, p.second / top_) * gh;
        if (n == 0) path.MoveTo(lx, ly);
        else path.LineTo(lx, ly);
        n++;
      }
      flush();
    }
  }

 private:
  std::string title_;
  const char *fmt_;
  std::vector<Series> series_;
  std::vector<Key> keys_;
  double t0_, t1_, top_ = 1;
};

// One series from the samples in [t0, t1]; get gives NaN where it has none. At most two points (the lowest and the
// highest) per bucket of the chart's width.
template <class F>
Chart::Series Sample(const History &h, double t0, double t1, float width, Color color, F get) {
  Chart::Series s{color, {}};
  double bucket = std::max(1.0, (t1 - t0) / std::max(1.0f, width));
  auto it = std::lower_bound(h.s.begin(), h.s.end(), t0, [](const HistorySample &e, double t) { return e.t < t; });
  long cur = -1;
  std::pair<double, float> lo{0.0, 0.0f}, hi{0.0, 0.0f};
  bool have = false;
  auto emit = [&] {
    if (!have) return;
    if (lo.first <= hi.first) {
      s.pts.push_back(lo);
      if (hi.first != lo.first) s.pts.push_back(hi);
    } else {
      s.pts.push_back(hi);
      s.pts.push_back(lo);
    }
    have = false;
  };
  for (; it != h.s.end(); ++it) {
    float v = get(*it);
    if (std::isnan(v)) {
      emit();
      continue;
    }
    long b = (long)((it->t - t0) / bucket);
    if (b != cur) {
      emit();
      cur = b;
    }
    if (!have) {
      lo = hi = {it->t, v};
      have = true;
    } else {
      if (v < lo.second) lo = {it->t, v};
      if (v > hi.second) hi = {it->t, v};
    }
  }
  emit();
  return s;
}

}  // namespace

float BuildStatsPage(PageContext &c) {
  Scene &sc = c.scene;
  const History &h = c.m.history;
  float y = kContentTop - c.scroll;
  // the span: the last 10 minutes or the whole session
  float x = kMargin;
  for (auto &b : {std::make_pair("stats.last10", "stats:last10"), std::make_pair("stats.all", "stats:all")}) {
    std::string t = Str(b.first);
    float w = ButtonWidth(c.measure, t);
    bool on = (b.second == std::string("stats:all")) == c.ui.stats_all;
    sc.Add<Button>(Scene::Content, Rect{x, y, w, kButtonHeight}, t, on ? Button::Accent : Button::OnPage, b.second);
    x += w + kControlGap;
  }
  y += kButtonHeight + kGap;

  // the tiles: how long, how much of it aligned, and what happened to the alignment
  float cw = kContentRight - kMargin, tw = (cw - 3 * kGap) / 4;
  size_t aligned = 0;
  for (const HistorySample &e : h.s) aligned += e.aligned;
  double t1 = h.s.empty() ? 0 : h.s.back().t;
  std::string none = Str("value.none");
  sc.Add<Tile>(Scene::Content, Rect{kMargin, y, tw, kTileHeight}, Str("stats.session"),
               h.first_t >= 0 ? Duration(t1 - h.first_t) : none, std::string(), kText);
  sc.Add<Tile>(Scene::Content, Rect{kMargin + (tw + kGap), y, tw, kTileHeight}, Str("stats.aligned"),
               h.s.empty() ? none : Fmt("%.0f%%", 100.0 * aligned / h.s.size()), Str("stats.aligned.more"),
               !h.s.empty() && aligned * 10 >= h.s.size() * 9 ? kSuccess : kText);
  sc.Add<Tile>(Scene::Content, Rect{kMargin + 2 * (tw + kGap), y, tw, kTileHeight}, Str("stats.acquisitions"),
               Fmt("%d", h.acquired), StrFill("stats.refused", {{"n", Fmt("%d", h.refused)}}), kText);
  sc.Add<Tile>(Scene::Content, Rect{kMargin + 3 * (tw + kGap), y, tw, kTileHeight}, Str("stats.pose_breaks"),
               Fmt("%d", h.pose_breaks), StrFill("stats.locks", {{"n", Fmt("%d", h.locked)}}), kText);
  y += kTileHeight + kGap;

  // the charts, two by two, down to the page's end
  float ch = std::max(180.0f, (c.page_h - kBottomPadding - (y + c.scroll) - kGap) / 2);
  float cw2 = (cw - kGap) / 2, gw = cw2 - 40 - 56;
  double t0 = c.ui.stats_all && !h.s.empty() ? std::min(h.s.front().t, t1 - 60) : t1 - 600;
  const float nan = std::numeric_limits<float>::quiet_NaN();
  sc.Add<Chart>(Scene::Content, Rect{kMargin, y, cw2, ch}, Str("stats.median"), "%.2f°",
                std::vector<Chart::Series>{Sample(h, t0, t1, gw, kSuccess, [nan](const HistorySample &e) {
                  return e.median_deg >= 0 ? e.median_deg : nan;
                })},
                std::vector<Chart::Key>{}, t0, t1, 0.5);
  sc.Add<Chart>(Scene::Content, Rect{kMargin + cw2 + kGap, y, cw2, ch}, Str("stats.spots"), "%.0f",
                std::vector<Chart::Series>{
                    Sample(h, t0, t1, gw, kTextTertiary, [](const HistorySample &e) { return e.spots_per_s; }),
                    Sample(h, t0, t1, gw, kAccent, [](const HistorySample &e) { return e.sightings_per_s; })},
                std::vector<Chart::Key>{}, t0, t1, 10);
  std::vector<Chart::Series> per;
  std::vector<Chart::Key> keys;
  for (size_t k = 0; k < h.serials.size(); k++) {
    per.push_back(Sample(h, t0, t1, gw, kSeries[k], [k, nan](const HistorySample &e) {
      return e.support[k] >= 0 ? e.support[k] : nan;
    }));
    const std::string &n = h.serials[k];
    keys.push_back(Chart::Key{kSeries[k], n.compare(0, 4, "LHB-") == 0 ? n.substr(4) : n});
  }
  y += ch + kGap;
  sc.Add<Chart>(Scene::Content, Rect{kMargin, y, cw2, ch}, Str("stats.by_station"), "%.0f", per, keys, t0, t1, 10);
  sc.Add<Chart>(Scene::Content, Rect{kMargin + cw2 + kGap, y, cw2, ch}, Str("stats.rtt"), "%.0f",
                std::vector<Chart::Series>{Sample(h, t0, t1, gw, kAccent, [nan](const HistorySample &e) {
                  return e.rtt_ms > 0 ? e.rtt_ms : nan;
                })},
                std::vector<Chart::Key>{}, t0, t1, 10);
  return y + ch + c.scroll;
}

}  // namespace pages
}  // namespace lhsync
