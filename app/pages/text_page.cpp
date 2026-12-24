// LHSync QPro: the Log tab (lhsync.log in the data folder, read from disk) and the About tab (who made it, and the
// licences of what the app, the driver and the headset part carry). Both show their text in a card that scrolls a line
// at a time; only the lines on screen are drawn.
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

#include "app/pages/page_app.h"
#include "app/pages/page_util.h"
#include "core/util/strings.h"
#include "ui/theme.h"

namespace lhsync {
namespace pages {

using namespace ui;
using namespace ui::theme;

namespace {

constexpr float kPad = 20;
constexpr float kLine = 24;            // line height in the card
constexpr float kHeadingGap = 10;      // above a heading
constexpr long long kTailBytes = 256 * 1024;  // the log's last part that's read
constexpr double kReadEveryS = 1.0;

// The licence texts (about_texts.inc, made by app/CMakeLists.txt from the files themselves).
#include "about_texts.inc"

class TextCard : public Widget {
 public:
  TextCard(const Rect &r, const std::vector<CardLine> *lines, int first, int rows, float prefix_w)
      : lines_(lines), first_(first), rows_(rows), prefix_w_(prefix_w) {
    box = r;
  }
  bool Hit(float, float) const override { return false; }
  void Draw(Canvas &cv, const DrawState &) const override {
    cv.FillRect(box, kRadius, kCard);
    cv.StrokeRect(Rect{box.x + 0.5f, box.y + 0.5f, box.w - 1, box.h - 1}, kRadius, kCardStroke, 1);
    if (!lines_ || lines_->empty()) return;
    cv.PushClip(box.Inset(2));
    int n = (int)lines_->size();
    for (int i = 0; i < rows_ && first_ + i < n; i++) {
      const CardLine &l = (*lines_)[(size_t)(first_ + i)];
      float y = box.y + kPad + 17 + i * kLine;
      if (l.heading) {
        cv.Text(box.x + kPad, y + 2, l.text, Type::Body, kAccent, Align::Left);
        continue;
      }
      if (!l.prefix.empty()) cv.Text(box.x + kPad, y, l.prefix, Type::Caption, kTextTertiary, Align::Left);
      cv.Text(box.x + kPad + prefix_w_, y, l.text, Type::Caption, l.color, Align::Left);
    }
    cv.PopClip();
    if (n > rows_) {  // the scroll bar
      float th = box.h - 28, bh = std::max(30.0f, th * rows_ / n);
      float by = box.y + 14 + (th - bh) * first_ / std::max(1, n - rows_);
      cv.FillRect(Rect{box.Right() - 12, by, 3, bh}, 1.5f, kScrollBar);
    }
  }

 private:
  const std::vector<CardLine> *lines_;
  int first_, rows_;
  float prefix_w_;
};

// Lines of text no wider than width: one measure when it fits (most log lines), else broken at spaces.
std::vector<std::string> Wrap(Canvas &measure, const std::string &text, float width) {
  if (text.empty()) return {std::string()};
  if (measure.MeasureText(text, Type::Caption) <= width) return {text};
  return WrapText(measure, text, Type::Caption, width);
}

bool IsStamp(const std::string &l) {
  return l.size() >= 20 && l[4] == '-' && l[7] == '-' && l[10] == ' ' && l[13] == ':' && l[16] == ':' && l[19] == ' ';
}

void AddWrapped(Canvas &measure, const std::string &raw, bool all, float width, std::vector<CardLine> &out) {
  std::string prefix, text = raw;
  if (IsStamp(raw)) {
    prefix = all ? raw.substr(5, 14) : raw.substr(11, 8);  // "MM-DD HH:MM:SS" or "HH:MM:SS"
    text = raw.substr(20);
  }
  Color c = text.compare(0, 15, "service.started") == 0 ? kAccent : kTextSecondary;
  bool first = true;
  for (std::string &w : Wrap(measure, text, width)) {
    out.push_back(CardLine{first ? prefix : std::string(), w, c, false});
    first = false;
  }
}

std::string PrefixSample(bool all) { return all ? "00-00 00:00:00" : "00:00:00"; }

}  // namespace

Rect LogCardBox(float page_h) {
  float bottom = page_h - kBottomPadding - kButtonHeight - 16;
  return Rect{kMargin, kContentTop, kContentRight - kMargin, bottom - kContentTop};
}

Rect AboutCardBox(float page_h) {
  float top = kContentTop + 132 + 16;
  return Rect{kMargin, top, kContentRight - kMargin, page_h - kBottomPadding - top};
}

int CardRows(const Rect &card) { return std::max(1, (int)((card.h - 2 * kPad + 4) / kLine)); }

float CardTextWidth(Canvas &measure, const Rect &card, bool prefix) {
  float pw = prefix ? measure.MeasureText(PrefixSample(false), Type::Caption) + 16 : 0;
  return card.w - 2 * kPad - 16 - pw;
}

void RefreshLog(const PageModel &m, const UiState &ui, Canvas &measure, LogText &log, double now_s) {
  // the file, at most once a second: what it gained since, or its last part again when it's another or shrank (rotated)
  if (!ui.log_fixed && now_s - log.read_at >= kReadEveryS) {
    log.read_at = now_s;
    std::string path = m.data_dir.empty() ? std::string() : JoinPath(m.data_dir, "lhsync.log");
    std::error_code ec;
    long long size = path.empty() ? -1 : (long long)std::filesystem::file_size(std::filesystem::u8path(path), ec);
    if (ec) size = -1;
    bool again = path != log.path || size < log.size;
    if (again) {
      log.raw.clear();
      log.partial.clear();
      log.session = 0;
      log.wrapped = 0;
      log.lines.clear();
      log.size = 0;
    }
    log.path = path;
    if (size > log.size) {
      std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
      long long at = log.size > 0 ? log.size : std::max(0LL, size - kTailBytes);
      f.seekg(at);
      std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
      bool middle = at > 0 && log.size == 0;
      log.size = at + (long long)text.size();  // what was read, also when the file grew since its size was taken
      if (middle) {  // a part from the middle: from its first whole line
        size_t nl = text.find('\n');
        text = nl == std::string::npos ? std::string() : text.substr(nl + 1);
      }
      text = log.partial + text;
      size_t end = text.rfind('\n');
      log.partial = end == std::string::npos ? text : text.substr(end + 1);  // a line still being written
      if (end != std::string::npos)
        for (std::string &l : Split(text.substr(0, end), '\n')) {
          if (!l.empty() && l.back() == '\r') l.pop_back();
          if (l.empty()) continue;
          if (l.find("service.started") != std::string::npos) log.session = log.raw.size();
          log.raw.push_back(l);
        }
    }
  }
  if (ui.log_fixed && log.raw != ui.log_raw) {
    log.raw = ui.log_raw;
    log.session = 0;
    for (size_t i = 0; i < log.raw.size(); i++)
      if (log.raw[i].find("service.started") != std::string::npos) log.session = i;
    log.wrapped = 0;
    log.lines.clear();
    log.width = -1;
  }
  // this session: from the last service.started
  size_t from = ui.log_all ? 0 : log.session;
  float width = CardTextWidth(measure, LogCardBox(800), true);
  int lang = (int)CurrentLang();
  if (width != log.width || lang != log.lang || ui.log_all != log.all || from != log.from) {
    log.width = width, log.lang = lang, log.all = ui.log_all, log.from = from;
    log.wrapped = from;
    log.lines.clear();
  }
  for (; log.wrapped < log.raw.size(); log.wrapped++) AddWrapped(measure, log.raw[log.wrapped], ui.log_all, width, log.lines);
}

std::vector<CardLine> AboutLines(Canvas &measure, float width) {
  struct Lic {
    const char *name, *what;  // what: a strings code; empty: none
    const unsigned char *text;
  };
  const Lic lic[] = {
      {"LHSync QPro", "", kAboutLicense},  // its text names it
      {"Pretendard", "about.pretendard", kAboutPretendard},
      {"OpenVR SDK", "about.openvr", kAboutOpenVr},
      {"OpenHouse", "about.openhouse", kAboutOpenHouse},
      {"Frida", "about.frida", kAboutFrida},
#ifndef _WIN32
      {"PlutoVG", "about.plutovg", kAboutPlutoVg},
      {"FreeType", "", kAboutFreeType},
#endif
  };
  std::vector<CardLine> out;
  for (const Lic &l : lic) {
    if (!out.empty()) out.push_back(CardLine{"", "", kText, false});
    out.push_back(CardLine{"", l.name, kAccent, true});
    if (*l.what) out.push_back(CardLine{"", Str(l.what), kTextTertiary, false});
    out.push_back(CardLine{"", "", kText, false});
    for (std::string line : Split(reinterpret_cast<const char *>(l.text), '\n')) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      for (std::string &w : Wrap(measure, line, width)) out.push_back(CardLine{"", w, kTextSecondary, false});
    }
    while (!out.empty() && out.back().text.empty() && !out.back().heading) out.pop_back();
  }
  return out;
}

float BuildLogPage(PageContext &c) {
  Scene &sc = c.scene;
  Rect card = LogCardBox(c.page_h);
  int rows = CardRows(card);
  const std::vector<CardLine> *lines = c.lines;
  int n = lines ? (int)lines->size() : 0;
  int first = c.ui.log_follow ? std::max(0, n - rows) : std::max(0, std::min(c.ui.log_first, n - rows));
  float pw = c.measure.MeasureText(PrefixSample(c.ui.log_all), Type::Caption) + 16;
  sc.Add<TextCard>(Scene::Content, card, lines, first, rows, pw);
  if (!n) {
    std::string t = Str(c.m.data_dir.empty() && !c.ui.log_fixed ? "log.no_service" : "log.none");
    sc.Add<Label>(Scene::Content, c.measure, card.x + kPad, card.y + kPad + 17, t, Type::Caption, kTextTertiary);
  }
  float by = card.Bottom() + 16, x = kMargin;
  struct B {
    const char *text, *action;
    bool on;
  };
  for (const B &b : {B{"log.session", "log:session", !c.ui.log_all}, B{"log.all", "log:all", c.ui.log_all},
                     B{"log.follow", "log:follow", c.ui.log_follow}}) {
    std::string t = Str(b.text);
    float w = ButtonWidth(c.measure, t);
    sc.Add<Button>(Scene::Content, Rect{x, by, w, kButtonHeight}, t, b.on ? Button::Accent : Button::OnPage, b.action);
    x += w + kControlGap;
    if (std::string(b.action) == "log:all") x += 16;  // the span's two, then auto-scroll
  }
  if (n)
    sc.Add<Label>(Scene::Content, c.measure, kContentRight, by + kButtonBaseline,
                  StrFill("log.lines", {{"a", Fmt("%d", first + 1)}, {"b", Fmt("%d", std::min(n, first + rows))},
                                        {"n", Fmt("%d", n)}}),
                  Type::Caption, kTextTertiary, Align::Right);
  return by + kButtonHeight;
}

float BuildAboutPage(PageContext &c) {
  Scene &sc = c.scene;
  // who made it: in English in every language
  Rect head{kMargin, kContentTop, kContentRight - kMargin, 132};
  sc.Add<CardRow>(Scene::Content, head, std::string());
  float x = kMargin + 24;
  Label &name = sc.Add<Label>(Scene::Content, c.measure, x, head.y + 44, "LHSync QPro", Type::StateTitle, kText);
  sc.Add<Label>(Scene::Content, c.measure, name.box.Right() + 14, head.y + 44, "v" + c.m.app_version, Type::Caption,
                kTextTertiary);
  sc.Add<Label>(Scene::Content, c.measure, x, head.y + 80, "By sw2719. A fork of LHSync by CreoleVR.", Type::Body,
                kTextSecondary);
  sc.Add<Label>(Scene::Content, c.measure, x, head.y + 110,
                "github.com/sw2719/LHSync-QPro  \xC2\xB7  Based on github.com/LHSync/LHSync", Type::Caption, kTextTertiary);
  Rect card = AboutCardBox(c.page_h);
  int rows = CardRows(card);
  int n = c.lines ? (int)c.lines->size() : 0;
  int first = std::max(0, std::min(c.ui.about_first, n - rows));
  sc.Add<TextCard>(Scene::Content, card, c.lines, first, rows, 0.0f);
  return card.Bottom();
}

}  // namespace pages
}  // namespace lhsync
