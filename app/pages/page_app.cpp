#include "app/pages/page_app.h"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "app/pages/page_util.h"

namespace lhsync {
namespace pages {

using namespace ui;
using namespace ui::theme;

std::string Duration(double s) {
  if (!Has(s) || s < 0) return Str("value.none");
  long n = (long)s;
  if (n < 60) return StrFill("duration.s", {{"n", Fmt("%ld", n)}});
  if (n < 3600) return StrFill("duration.min", {{"n", Fmt("%ld", n / 60)}});
  return StrFill("duration.h", {{"h", Fmt("%ld", n / 3600)}, {"m", Fmt("%ld", (n % 3600) / 60)}});
}

StateView StateOf(const PageModel &m) {
  StateView v;
  const StatusModel &s = m.status;
  std::string code = s.state;
  if (!m.Live()) code = m.no_service.empty() ? "not_responding" : m.no_service;
  if (code == "host_off" && m.setup.monado_enabled) code = "host_off_monado";
  if (code == "acquiring" && s.head == "still") code = "acquiring_still";
  if (code == "acquiring" && s.head == "frozen") code = "acquiring_frozen";
  if (code == "aligned" && s.align_locked) code = "locked";  // LHSync QPro: the alignment lock is on
  if (!HasStr("state." + code + ".title")) code = "not_responding";
  v.code = code;
  v.title = Str(("state." + code + ".title").c_str());
  std::string host = HostName(m);
  std::string spots = Has(s.spots_per_s) ? Fmt("%.0f", s.spots_per_s) : std::string(Str("value.none"));
  v.line = StrFill(("state." + code + ".line").c_str(),
                   {{"address", OrNone(s.headset_address)},
                    {"text", OrNone(s.error_text)},
                    {"host", host},
                    {"source", SourceName(s.lighthouse_driver)},
                    {"n", code == "no_stations" ? Fmt("%d", std::max(0, s.stations_listed))
                          : code == "acquiring_frozen" ? Num(s.head_s, 0)
                                                       : spots},
                    {"x", Num(s.median_deg, 2)},
                    {"grade", Str(MedianGrade(s.median_deg))}});
  if (code == "aligned" || code == "locked") v.icon = StateIcon::Success;
  else if (code == "searching" || code == "connecting" || code == "settling" || code.compare(0, 9, "acquiring") == 0)
    v.icon = StateIcon::Progress;
  else if (code == "no_cameras" || code == "no_stations" || code == "driver_off") v.icon = StateIcon::Caution;
  else if (code == "part_error" || code == "not_responding") v.icon = StateIcon::Critical;
  else v.icon = StateIcon::Paused;
  return v;
}

// ---------------------------------------------------------------------------------------------------------------------

namespace {

void BuildHeader(const PageModel &m, const UiState &ui, Canvas &measure, Scene &scene) {
  scene.Add<Label>(Scene::Fixed, measure, kMargin, kTitleBaseline, Str("app.title"), Type::Title, kText);
  scene.Add<Label>(Scene::Fixed, measure, kContentRight, kTitleBaseline, m.app_version, Type::Caption, kTextTertiary,
                   Align::Right);
  // LHSync QPro: eight tabs in kTabOrder, each after the one before by its measured width and a gap (the labels' widths
  // differ by language); the bar's actions are "tabv:<place>"
  static const char *const kTabKeys[kTabCount] = {"tab.status", "tab.details", "tab.settings", "tab.modules",
                                                  "tab.room",   "tab.stats",   "tab.log",      "tab.about"};
  std::vector<std::string> labels;
  float xs[kTabCount];
  int selected = 0;
  for (int i = 0; i < kTabCount; i++) {
    labels.push_back(Str(kTabKeys[kTabOrder[i]]));
    xs[i] = i == 0 ? kTabX[0] : std::round(xs[i - 1] + measure.MeasureText(labels[i - 1], Type::Body) + kTabGap);
    if (kTabOrder[i] == ui.tab) selected = i;
  }
  scene.Add<Tabs>(Scene::Fixed, measure, labels, xs, kTabBaseline, selected, "tabv");
}

void BuildDialog(const PageModel &m, const UiState &ui, Canvas &measure, Scene &scene, float page_h) {
  if (ui.dialog == "reset_room") {
    scene.Add<Dialog>(Scene::Overlay, measure, kPageWidth, page_h, Str("dialog.reset_room.title"),
                      Str("dialog.reset_room.text"), Str("button.reset_room"), "cmd:reset_room",
                      Str("button.cancel"), "dialog:close");
  } else if (m.setup.adb_question) {
    scene.Add<Dialog>(Scene::Overlay, measure, kPageWidth, page_h, Str("dialog.adb_restart.title"),
                      StrFill("dialog.adb_restart.text", {{"a", Fmt("%d", m.setup.adb_server_version)},
                                                          {"b", Fmt("%d", m.setup.adb_client_version)}}),
                      Str("button.restart"), "cmd:setup_adb_restart:1", Str("button.cancel"),
                      "cmd:setup_adb_restart:0");
  }
}

// Removes the UTF-8 sequence before byte offset i; returns the new offset.
size_t PrevChar(const std::string &s, size_t i) {
  if (i == 0) return 0;
  i--;
  while (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80) i--;
  return i;
}

size_t NextChar(const std::string &s, size_t i) {
  if (i >= s.size()) return s.size();
  i++;
  while (i < s.size() && ((unsigned char)s[i] & 0xC0) == 0x80) i++;
  return i;
}

}  // namespace

// LHSync QPro: the Log tab's lines (the file read at most once a second) or the About tab's, wrapped for the card.
void PageApp::PrepareText(const PageModel &m, Canvas &measure) {
  if (ui.tab == kTabLog) {
    using namespace std::chrono;
    RefreshLog(m, ui, measure, log_, duration<double>(steady_clock::now().time_since_epoch()).count());
  } else if (ui.tab == kTabAbout) {
    float w = CardTextWidth(measure, AboutCardBox(800), false);
    if (about_.empty() || about_lang_ != (int)CurrentLang() || about_width_ != w) {
      about_ = AboutLines(measure, w);
      about_lang_ = (int)CurrentLang();
      about_width_ = w;
    }
  }
}

Scene PageApp::Build(const PageModel &m, Canvas &measure) {
  CurrentLang() = LanguageOf(m) == "ko" ? Lang::Ko : Lang::En;  // LHSync QPro
  PrepareText(m, measure);
  for (int pass = 0; pass < 2; pass++) {
    Scene scene;
    scene.scroll.viewport = Rect{0, kScrollTop, kPageWidth, page_h - kScrollTop};
    scene.scroll.offset = ui.scroll[ui.tab];
    BuildHeader(m, ui, measure, scene);
    PageContext c{m, ui, measure, scene, ui.scroll[ui.tab], page_h};
    // LHSync QPro: the text cards' lines, and how many fit (the wheel steps through them)
    if (ui.tab == kTabLog || ui.tab == kTabAbout) {
      c.lines = ui.tab == kTabLog ? &log_.lines : &about_;
      text_n_ = (int)c.lines->size();
      text_rows_ = CardRows(ui.tab == kTabLog ? LogCardBox(page_h) : AboutCardBox(page_h));
    }
    float bottom = 0;
    switch (ui.tab) {
      case kTabStatus: bottom = BuildStatusPage(c); break;
      case kTabDetails: bottom = BuildDetailsPage(c); break;
      case kTabSettings: bottom = BuildSettingsPage(c); break;
      case kTabRoom: bottom = BuildRoomPage(c); break;    // LHSync QPro
      case kTabStats: bottom = BuildStatsPage(c); break;  // LHSync QPro
      case kTabLog: bottom = BuildLogPage(c); break;      // LHSync QPro
      case kTabAbout: bottom = BuildAboutPage(c); break;  // LHSync QPro
      default: bottom = BuildModulesPage(c); break;
    }
    BuildDialog(m, ui, measure, scene, page_h);
    scene.scroll.content_bottom = bottom;
    scene.scroll.Clamp();
    if (scene.scroll.offset == ui.scroll[ui.tab]) return scene;
    ui.scroll[ui.tab] = scene.scroll.offset;  // rebuild at the clamped offset
  }
  Scene scene;
  return scene;
}

void PageApp::Draw(Canvas &cv, const PageModel &m, double time_s) {
  // LHSync QPro: the Room view first looks the way the headset faces, then stays where it's turned
  if (ui.tab == kTabRoom && !ui.room.fitted && m.room.head_ok) {
    ui.room.yaw_deg = RoomFacingYaw(m);
    ui.room.fitted = true;
  }
  Scene scene = Build(m, cv);
  DrawState st;
  st.hover_x = ui.hover_x;
  st.hover_y = ui.hover_y;
  st.focus = ui.focus;
  st.time_s = time_s;
  scene.Draw(cv, st, kPage);
}

// LHSync QPro: dragging the Room view: degrees per page unit, and how far the pointer goes before it's no click.
constexpr float kDragDegPerUnit = 0.35f;
constexpr float kDragMoved = 8;
// LHSync QPro: a scrollbar takes a press this far left of its right edge (a strip a controller's pointer can hit), and
// a text card's line height (text_page.cpp).
constexpr float kBarStrip = 44;
constexpr float kTextLine = 24;

void PageApp::StartScrollDrag(const Scene &scene, float x, float y) {
  ui.scroll_drag = 0;
  bool text = ui.tab == kTabLog || ui.tab == kTabAbout;
  float right, top, h, thumb, pos;  // the track's right edge, top and height; the thumb's height and top
  if (text) {  // as TextCard draws its bar
    Rect box = ui.tab == kTabLog ? LogCardBox(page_h) : AboutCardBox(page_h);
    if (!box.Contains(x, y) || text_n_ <= text_rows_) return;
    int last = text_n_ - text_rows_;
    int &first = ui.tab == kTabLog ? ui.log_first : ui.about_first;
    if (ui.tab == kTabLog && ui.log_follow) first = last;
    first = std::max(0, std::min(last, first));
    h = box.h - 28;
    thumb = std::max(30.0f, h * text_rows_ / text_n_);
    right = box.Right();
    top = box.y + 14;
    pos = top + (h - thumb) * first / std::max(1, last);
    ui.scroll0 = (float)first;
    ui.scroll_max = (float)last;
  } else {  // as ScrollView::DrawBar draws it
    const ScrollView &sv = scene.scroll;
    float mx = sv.Max();
    if (mx <= 0 || !sv.viewport.Contains(x, y)) return;
    h = sv.viewport.h;
    thumb = std::max(40.0f, h * h / (h + mx));
    right = sv.viewport.Right();
    top = sv.viewport.y;
    pos = top + (h - thumb) * (sv.offset / mx);
    ui.scroll0 = sv.offset;
    ui.scroll_max = mx;
  }
  ui.scroll_text = text;
  ui.bar_top = top;
  ui.bar_span = h - thumb;
  ui.drag_x = x;
  ui.drag_y = y;
  ui.drag_moved = false;
  if (x >= right - kBarStrip) {
    ui.scroll_drag = 2;
    bool on = y >= pos && y < pos + thumb;
    ui.bar_grab = on ? y - pos : thumb / 2;
    ui.drag_moved = true;  // a press on the bar is no click
    if (!on) ScrollDragTo(y);
  } else {
    ui.scroll_drag = 1;
  }
}

void PageApp::ScrollDragTo(float y) {
  float v;
  if (ui.scroll_drag == 2) {
    float f = ui.bar_span > 0 ? (y - ui.bar_grab - ui.bar_top) / ui.bar_span : 0;
    v = std::max(0.0f, std::min(1.0f, f)) * ui.scroll_max;
  } else {
    float dy = y - ui.drag_y;
    if (std::fabs(dy) > kDragMoved) ui.drag_moved = true;
    if (!ui.drag_moved) return;
    v = ui.scroll_text ? ui.scroll0 - std::round(dy / kTextLine) : ui.scroll0 - dy;  // the content follows the pointer
  }
  v = std::max(0.0f, std::min(ui.scroll_max, v));
  if (ui.scroll_text) {
    int &first = ui.tab == kTabLog ? ui.log_first : ui.about_first;
    first = (int)std::lround(v);
    if (ui.tab == kTabLog) ui.log_follow = first >= (int)ui.scroll_max;  // at the newest line it follows again
  } else {
    ui.scroll[ui.tab] = v;
  }
}

void PageApp::MouseMove(float x, float y) {
  ui.hover_x = x;
  ui.hover_y = y;
  if (ui.dragging) {
    float dx = x - ui.drag_x, dy = y - ui.drag_y;
    if (std::hypot(dx, dy) > kDragMoved) ui.drag_moved = true;
    if (ui.drag_moved) {
      ui.room.yaw_deg = std::fmod(ui.drag_yaw - dx * kDragDegPerUnit + 360.0f, 360.0f);
      ui.room.pitch_deg = std::max(5.0f, std::min(89.0f, ui.drag_pitch + dy * kDragDegPerUnit));
    }
  }
  if (ui.scroll_drag) ScrollDragTo(y);  // LHSync QPro
}

void PageApp::MouseLeave() {
  ui.hover_x = ui.hover_y = -1e9f;
  ui.pressed.clear();
  ui.dragging = ui.drag_moved = false;
  ui.scroll_drag = 0;  // LHSync QPro
}

void PageApp::MouseDown(const PageModel &m, Canvas &measure, float x, float y) {
  Scene scene = Build(m, measure);
  ui.pressed = scene.HitAction(x, y);
  // LHSync QPro: on the Room view (or a base station on it) a press may start turning the view
  ui.dragging = ui.pressed == "room:view" || ui.pressed.compare(0, 10, "room:pick:") == 0;
  ui.drag_moved = false;
  ui.drag_x = x;
  ui.drag_y = y;
  ui.drag_yaw = ui.room.yaw_deg;
  ui.drag_pitch = ui.room.pitch_deg;
  ui.scroll_drag = 0;
  if (!ui.dragging && ui.dialog.empty() && !scene.HasOverlay()) StartScrollDrag(scene, x, y);  // LHSync QPro
}

std::vector<Command> PageApp::MouseUp(const PageModel &m, Canvas &measure, float x, float y) {
  bool turned = (ui.dragging || ui.scroll_drag) && ui.drag_moved;
  ui.dragging = ui.drag_moved = false;
  ui.scroll_drag = 0;
  if (turned) {  // LHSync QPro: the view was turned or the page scrolled (dragged), nothing clicked
    ui.pressed.clear();
    return {};
  }
  Scene scene = Build(m, measure);
  std::string a = scene.HitAction(x, y);
  bool same = !a.empty() && a == ui.pressed;
  bool modal = scene.HasOverlay();
  ui.pressed.clear();
  if (!same) {
    if (!modal && a.empty()) ui.focus.clear();
    return {};
  }
  if (a.compare(0, 6, "focus:") != 0 && a != "hosts:save") ui.focus.clear();
  // The address box starts from the setting's value.
  if ((a == "focus:hosts" || a == "hosts:save") && !ui.text.count("hosts")) ui.text["hosts"] = HostsText(m);
  return Activate(a);
}

std::vector<Command> PageApp::Click(const PageModel &m, Canvas &measure, float x, float y) {
  MouseDown(m, measure, x, y);
  return MouseUp(m, measure, x, y);
}

void PageApp::Wheel(const PageModel &m, Canvas &measure, float notches) {
  if (!ui.dialog.empty()) return;
  if (ui.tab == kTabRoom) {  // LHSync QPro: the Room view zooms
    ui.room.zoom = std::max(0.3f, std::min(6.0f, ui.room.zoom * std::pow(1.15f, notches)));
    return;
  }
  if (ui.tab == kTabLog || ui.tab == kTabAbout) {  // LHSync QPro: the text card, 3 lines a notch
    Build(m, measure);
    int last = std::max(0, text_n_ - text_rows_);
    int &first = ui.tab == kTabLog ? ui.log_first : ui.about_first;
    if (ui.tab == kTabLog && ui.log_follow) first = last;
    first = std::max(0, std::min(last, first - (int)std::lround(notches * 3)));
    if (ui.tab == kTabLog) ui.log_follow = first >= last;  // back at the newest line: it follows again
    return;
  }
  Scene scene = Build(m, measure);
  scene.scroll.Wheel(notches, kWheelStep);
  ui.scroll[ui.tab] = scene.scroll.offset;
}

std::vector<Command> PageApp::KeyDown(const PageModel &m, Canvas &, Key key) {
  if (key == Key::Escape) {
    if (!ui.dialog.empty()) ui.dialog.clear();
    else ui.focus.clear();
    return {};
  }
  if (ui.focus.empty()) return {};
  std::string &t = ui.text[ui.focus];
  ui.caret = std::min(ui.caret, t.size());
  switch (key) {
    case Key::Left: ui.caret = PrevChar(t, ui.caret); break;
    case Key::Right: ui.caret = NextChar(t, ui.caret); break;
    case Key::Home: ui.caret = 0; break;
    case Key::End: ui.caret = t.size(); break;
    case Key::Backspace: {
      size_t p = PrevChar(t, ui.caret);
      t.erase(p, ui.caret - p);
      ui.caret = p;
      break;
    }
    case Key::Delete: {
      size_t n = NextChar(t, ui.caret);
      t.erase(ui.caret, n - ui.caret);
      break;
    }
    case Key::Enter:
      if (ui.focus.compare(0, 4, "ssh.") == 0 && !Trim(t).empty())
        return Activate("cmd:setup_ssh_install:" + ui.focus.substr(4));
      if (ui.focus == "hosts" && m.Live()) return Activate("hosts:save");
      break;
    default:
      break;
  }
  return {};
}

void PageApp::TypeText(const std::string &utf8) {
  if (ui.focus.empty()) return;
  std::string &t = ui.text[ui.focus];
  ui.caret = std::min(ui.caret, t.size());
  std::string clean;
  for (char ch : utf8)
    if ((unsigned char)ch >= 0x20 && ch != 0x7F) clean += ch;
  t.insert(ui.caret, clean);
  ui.caret += clean.size();
}

void PageApp::Paste(const std::string &utf8) {
  size_t e = utf8.find_first_of("\r\n");
  TypeText(Trim(utf8.substr(0, e)));
}

bool PageApp::Animated(const PageModel &m, Canvas &measure) { return Build(m, measure).Animated(); }

Cursor PageApp::CursorAt(const PageModel &m, Canvas &measure, float x, float y) {
  Scene scene = Build(m, measure);
  const Widget *w = scene.HitWidget(x, y);
  if (!w) return Cursor::Arrow;
  if (dynamic_cast<const TextBox *>(w)) return Cursor::IBeam;
  return w->HitAction(x, y).empty() ? Cursor::Arrow : Cursor::Hand;
}

void PageApp::ShowTab(int tab) {
  if (tab < 0 || tab >= kTabCount) return;
  ui.tab = tab;
  ui.focus.clear();
}

std::vector<Command> PageApp::Activate(const std::string &a) {
  std::vector<Command> out;
  if (a.compare(0, 4, "tab:") == 0) {
    ShowTab(atoi(a.c_str() + 4));
  } else if (a.compare(0, 5, "tabv:") == 0) {  // LHSync QPro: a tab by its place on the bar
    int i = atoi(a.c_str() + 5);
    if (i >= 0 && i < kTabCount) ShowTab(kTabOrder[i]);
  } else if (a.compare(0, 10, "room:pick:") == 0) {
    std::string serial = a.substr(10);
    ui.room.selected = ui.room.selected == serial ? std::string() : serial;
  } else if (a == "room:view") {
    ui.room.selected.clear();
  } else if (a == "room:reset") {
    std::string sel = ui.room.selected;
    bool lights = ui.room.lights;
    ui.room = RoomView{};
    ui.room.selected = sel;
    ui.room.lights = lights;
  } else if (a == "room:lights") {
    ui.room.lights = !ui.room.lights;
  } else if (a == "room:top") {
    ui.room.pitch_deg = 89;
  } else if (a == "stats:last10" || a == "stats:all") {
    ui.stats_all = a == "stats:all";
  } else if (a == "log:session" || a == "log:all") {
    ui.log_all = a == "log:all";
    ui.log_follow = true;
  } else if (a == "log:follow") {
    ui.log_follow = true;
  } else if (a == "expand:stations") {
    ui.stations_open = !ui.stations_open;
  } else if (a == "expand:events") {
    ui.events_open = !ui.events_open;
  } else if (a == "expand:headset") {
    ui.headset_open = !ui.headset_open;
  } else if (a == "expand:language") {
    ui.language_open = !ui.language_open;
  } else if (a == "expand:devices") {
    ui.devices_open = !ui.devices_open;
  } else if (a == "dialog:reset_room") {
    ui.dialog = "reset_room";
  } else if (a == "dialog:close") {
    ui.dialog.clear();
  } else if (a.compare(0, 6, "focus:") == 0) {
    ui.focus = a.substr(6);
    ui.caret = ui.text[ui.focus].size();
  } else if (a == "hosts:save") {
    // The setting `hosts` from the address box; the box shows the setting's value again afterwards.
    Command c;
    c.kind = Command::Set;
    c.key = "hosts";
    c.value = HostsJson(ui.text["hosts"]);
    out.push_back(c);
    ui.text.erase("hosts");
    ui.focus.clear();
  } else {
    Command c;
    if (CommandFromAction(a, c)) {
      if (c.kind == Command::SetupSshInstall) {
        c.arg = Trim(ui.text["ssh." + c.id]);
        if (c.arg.empty()) {  // empty address: the text box gets the keyboard focus
          ui.focus = "ssh." + c.id;
          ui.caret = ui.text[ui.focus].size();
          return out;
        }
      }
      out.push_back(c);
      ui.dialog.clear();
    }
  }
  return out;
}

}  // namespace pages
}  // namespace lhsync
