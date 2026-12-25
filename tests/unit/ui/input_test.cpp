// Hit tests of tabs, buttons, toggles, expanders, the dialog and the text box; scrolling; keys.
#include <string>
#include <vector>

#include "app/pages/samples.h"
#include "ui_test_util.h"
#include "ui/theme.h"

using namespace uitest;
using lhsync::pages::Command;
using lhsync::pages::Key;
using lhsync::pages::PageApp;
using lhsync::pages::PageModel;

namespace {

std::vector<Command> ClickAt(PageApp &app, const PageModel &m, float x, float y) {
  RecordingCanvas rc = Rec();
  return app.Click(m, rc, x, y);
}

}  // namespace

TEST_CASE("tabs: a click on a label opens the tab") {
  PageModel m = Fixture("status_aligned.json");
  PageApp app;
  // LHSync QPro: Status, Details, Room, Statistics, Log, Settings, Modules, About (the mock's widths: at 56, 152, 254,
  // 336, 478, 550, 663, 775)
  CHECK(ClickAt(app, m, 170, 115).empty());
  CHECK(app.ui.tab == lhsync::pages::kTabDetails);
  ClickAt(app, m, 280, 120);
  CHECK(app.ui.tab == lhsync::pages::kTabRoom);
  ClickAt(app, m, 390, 110);
  CHECK(app.ui.tab == lhsync::pages::kTabStats);
  ClickAt(app, m, 490, 118);
  CHECK(app.ui.tab == lhsync::pages::kTabLog);
  ClickAt(app, m, 580, 118);
  CHECK(app.ui.tab == lhsync::pages::kTabSettings);
  ClickAt(app, m, 700, 118);
  CHECK(app.ui.tab == lhsync::pages::kTabModules);
  ClickAt(app, m, 800, 118);
  CHECK(app.ui.tab == lhsync::pages::kTabAbout);
  ClickAt(app, m, 80, 118);
  CHECK(app.ui.tab == 0);
  ClickAt(app, m, 1000, 118);  // between and beyond the labels: no tab
  CHECK(app.ui.tab == 0);
}

TEST_CASE("status: buttons give commands; a disabled button gives none") {
  PageModel m = Fixture("status_aligned.json");
  PageApp app;
  auto c = ClickAt(app, m, 1048, 192);
  REQUIRE(c.size() == 1);
  CHECK(c[0].kind == Command::Realign);
  c = ClickAt(app, m, 1170, 192);
  REQUIRE(c.size() == 1);
  CHECK(c[0].kind == Command::Pause);
  CHECK(c[0].on);
  c = ClickAt(app, m, 1133, 700);
  REQUIRE(c.size() == 1);
  CHECK(c[0].kind == Command::SaveReport);
  CHECK(ClickAt(app, m, 600, 300).empty());  // a card row without a control

  PageModel f = Fixture("status_finding.json");
  CHECK(ClickAt(app, f, 1170, 192).empty());  // Pause without an alignment
  CHECK(ClickAt(app, f, 1048, 192).size() == 1);

  PageModel p = m;
  p.status.state = "paused";
  p.status.paused = true;
  c = ClickAt(app, p, 1170, 192);
  REQUIRE(c.size() == 1);
  CHECK(c[0].kind == Command::Pause);
  CHECK_FALSE(c[0].on);
}

TEST_CASE("status: the base stations expander closes and opens") {
  PageModel m = Fixture("status_aligned.json");
  PageApp app;
  CHECK(app.ui.stations_open);
  ClickAt(app, m, 600, 448);
  CHECK_FALSE(app.ui.stations_open);
  // Closed: the Alignment row moves up to 412 + 72 + 6 = 490.
  RecordingCanvas rc = Rec();
  Render(rc, app, m);
  CHECK(HasCard(rc, 412));
  CHECK(HasCard(rc, 490));
  CHECK(FindTextAt(rc, "Alignment", 132, 533));
  ClickAt(app, m, 1192, 448);
  CHECK(app.ui.stations_open);
  // A content row takes no click.
  ClickAt(app, m, 600, 508);
  CHECK(app.ui.stations_open);
}

TEST_CASE("settings: toggles, headset choice, Reset room dialog") {
  PageModel m = Fixture("status_aligned.json");
  PageApp app;
  app.ui.tab = lhsync::pages::kTabSettings;
  auto c = ClickAt(app, m, 1173, 192);
  REQUIRE(c.size() == 1);
  CHECK(c[0].kind == Command::Set);
  CHECK(c[0].key == "enabled");
  CHECK(c[0].value == "false");
  c = ClickAt(app, m, 1120, 192);  // the label `On` is part of the switch
  REQUIRE(c.size() == 1);
  CHECK(c[0].key == "enabled");
  c = ClickAt(app, m, 1173, 426);
  REQUIRE(c.size() == 1);
  CHECK(c[0].key == "record_sessions");
  CHECK(c[0].value == "true");
  CHECK(ClickAt(app, m, 700, 426).empty());

  // Headset expander and its radio rows.
  ClickAt(app, m, 600, 660);
  CHECK(app.ui.headset_open);
  c = ClickAt(app, m, 600, 696 + 48);  // second content row: first candidate
  REQUIRE(c.size() == 1);
  CHECK(c[0].kind == Command::ChooseHeadset);
  CHECK(c[0].id == "28bab817");
  c = ClickAt(app, m, 600, 696);
  REQUIRE(c.size() == 1);
  CHECK(c[0].id == "auto");
  ClickAt(app, m, 600, 660);
  CHECK_FALSE(app.ui.headset_open);

  // Reset room: dialog, Cancel, dialog, confirm.
  CHECK(ClickAt(app, m, 1133, 738).empty());
  CHECK(app.ui.dialog == "reset_room");
  RecordingCanvas rc = Rec();
  lhsync::ui::Scene scene = app.Build(m, rc);
  const auto &overlay = scene.List(lhsync::ui::Scene::Overlay);
  REQUIRE(overlay.size() == 1);
  const auto *dlg = dynamic_cast<const lhsync::ui::Dialog *>(overlay[0].get());
  REQUIRE(dlg);
  CHECK(dlg->box.w == 480);
  CHECK(Near(dlg->box.x, 400));
  // Under a modal dialog the toggles take no click.
  CHECK(ClickAt(app, m, 1173, 192).empty());
  CHECK(app.ui.dialog == "reset_room");
  Rect cancel = dlg->secondary->box, confirm = dlg->primary->box;
  CHECK(ClickAt(app, m, cancel.x + 10, cancel.y + 10).empty());
  CHECK(app.ui.dialog.empty());
  ClickAt(app, m, 1133, 738);
  c = ClickAt(app, m, confirm.x + 10, confirm.y + 10);
  REQUIRE(c.size() == 1);
  CHECK(c[0].kind == Command::ResetRoom);
  CHECK(app.ui.dialog.empty());
  // Escape closes the dialog.
  ClickAt(app, m, 1133, 738);
  app.KeyDown(m, rc, Key::Escape);
  CHECK(app.ui.dialog.empty());
}

// The address box's y at the content's end: LHSync QPro's four rows (three toggles and the language) come after the
// Room row, each a row and a gap.
const float kHostsY = 666 - 4 * (lhsync::ui::theme::kRowHeight + lhsync::ui::theme::kRowGap);

TEST_CASE("settings: the address box of the Headset expander sets hosts") {
  PageModel m;
  PageApp app;
  for (auto &s : lhsync::pages::PreviewSamples("2.0.0"))
    if (s.name == "settings_headset_open") {
      m = s.model;
      app.ui = s.ui;
    }
  REQUIRE(app.ui.headset_open);
  // The box: x 768..1089, y 644..688 at the content's end; Save right of it.
  CHECK(ClickAt(app, m, 900, kHostsY).empty());
  CHECK(app.ui.focus == "hosts");
  app.TypeText("192.168.1.60, 192.168.1.61:47290;192.168.1.62");
  auto c = ClickAt(app, m, 1150, kHostsY);
  REQUIRE(c.size() == 1);
  CHECK(c[0].kind == Command::Set);
  CHECK(c[0].key == "hosts");
  CHECK(c[0].value == R"(["192.168.1.60","192.168.1.61:47290","192.168.1.62"])");
  CHECK(app.ui.focus.empty());
  CHECK(app.ui.text.count("hosts") == 0);
  // The command line of the control protocol carries the list as a JSON array.
  CHECK(lhsync::pages::ServiceCommandJson(c[0], 7) ==
        R"({"type":"command","id":7,"cmd":"set","key":"hosts","value":["192.168.1.60","192.168.1.61:47290","192.168.1.62"]})");

  // The box starts from the setting's value; Enter saves; an empty box clears the list.
  REQUIRE(m.ApplyMessage(R"({"type":"status","settings":{"hosts":["192.168.1.70"]}})"));
  ClickAt(app, m, 900, kHostsY);
  CHECK(app.ui.text["hosts"] == "192.168.1.70");
  RecordingCanvas rc = Rec();
  for (int i = 0; i < 12; i++) app.KeyDown(m, rc, Key::Backspace);
  c = app.KeyDown(m, rc, Key::Enter);
  REQUIRE(c.size() == 1);
  CHECK(c[0].key == "hosts");
  CHECK(c[0].value == "[]");
}

TEST_CASE("settings: the headset row and its choice follow the status message's choice") {
  PageModel m = Fixture("status_aligned.json");
  PageApp app;
  app.ui.tab = lhsync::pages::kTabSettings;
  app.ui.headset_open = true;
  auto selected = [&] {
    RecordingCanvas rc = Rec();
    lhsync::ui::Scene scene = app.Build(m, rc);
    std::string out;
    for (auto &w : scene.List(lhsync::ui::Scene::Content))
      if (auto *r = dynamic_cast<const lhsync::ui::RadioRow *>(w.get()))
        if (r->selected) out += r->action + ";";
    return out;
  };
  CHECK(selected() == "cmd:choose_headset:auto;");
  m.status.headset_choice = "28bab817";
  CHECK(selected() == "cmd:choose_headset:28bab817;");
  RecordingCanvas rc = Rec();
  Render(rc, app, m);
  int shown = 0;
  for (auto &op : rc.ops()) shown += op.kind == DrawOp::Text && op.text == "Quest Pro, 28bab817";
  CHECK(shown == 2);  // the row's value and its radio row
  // A chosen headset the search has not found: not "Automatic".
  m.status.headset_choice = "0badf00d";
  CHECK(selected().empty());
  Render(rc, app, m);
  CHECK(rc.FindText("0badf00d") != nullptr);
}

TEST_CASE("settings: the address box takes input only while the service answers") {
  PageModel m;
  PageApp app;
  for (auto &s : lhsync::pages::PreviewSamples("2.0.0"))
    if (s.name == "settings_headset_open") {
      m = s.model;
      app.ui = s.ui;
    }
  RecordingCanvas rc = Rec();
  // Before the first status the saved addresses are not known: the box does not open on an empty text.
  PageModel early = m;
  early.status = lhsync::pages::StatusModel();
  early.status.candidates = m.status.candidates;
  ClickAt(app, early, 900, kHostsY);
  CHECK(app.ui.focus.empty());
  CHECK(app.ui.text.count("hosts") == 0);
  // The service goes while the user types: Enter keeps the text, as Save is off.
  ClickAt(app, m, 900, kHostsY);
  REQUIRE(app.ui.focus == "hosts");
  app.TypeText("192.168.1.60");
  m.not_responding = true;
  CHECK(app.KeyDown(m, rc, Key::Enter).empty());
  CHECK(app.ui.text["hosts"].find("192.168.1.60") != std::string::npos);
  m.not_responding = false;
  CHECK(app.KeyDown(m, rc, Key::Enter).size() == 1);
}

TEST_CASE("modules: install, text box with keys, the modules folder") {
  PageModel m;
  for (auto &s : lhsync::pages::PreviewSamples("2.0.0"))
    if (s.name == "modules_not_installed") m = s.model;
  PageApp app;
  app.ui.tab = lhsync::pages::kTabModules;
  auto c = ClickAt(app, m, 1150, 192);  // LHSync QPro: the Quest Pro row, above the other Quests' one
  REQUIRE(c.size() == 1);
  CHECK(c[0].kind == Command::SetupInstall);
  CHECK(c[0].arg == "install");

  std::string ssh_id;
  for (auto &mod : m.setup.modules)
    if (mod.method == "ssh_script" && ssh_id.empty()) ssh_id = mod.id;
  REQUIRE_FALSE(ssh_id.empty());
  // Install over SSH with an empty box focuses the box. (LHSync QPro: the row at 312, under the two Quest rows)
  CHECK(ClickAt(app, m, 1150, 348).empty());
  CHECK(app.ui.focus == "ssh." + ssh_id);
  ClickAt(app, m, 600, 600);  // elsewhere: focus leaves
  CHECK(app.ui.focus.empty());
  ClickAt(app, m, 800, 348);
  CHECK(app.ui.focus == "ssh." + ssh_id);
  RecordingCanvas rc = Rec();
  app.TypeText("usr@192.168.1.7");
  app.KeyDown(m, rc, Key::Left);
  app.KeyDown(m, rc, Key::Left);
  app.KeyDown(m, rc, Key::End);
  app.KeyDown(m, rc, Key::Backspace);
  app.KeyDown(m, rc, Key::Home);
  app.KeyDown(m, rc, Key::Right);
  app.TypeText("\xC3\xA9");  // two-byte character
  app.KeyDown(m, rc, Key::Backspace);  // removes both bytes
  app.KeyDown(m, rc, Key::Delete);
  app.TypeText("s");
  CHECK(app.ui.text["ssh." + ssh_id] == "usr@192.168.1.");
  app.KeyDown(m, rc, Key::End);
  app.Paste("71\nsecond line");
  CHECK(app.ui.text["ssh." + ssh_id] == "usr@192.168.1.71");
  c = app.KeyDown(m, rc, Key::Enter);
  REQUIRE(c.size() == 1);
  CHECK(c[0].kind == Command::SetupSshInstall);
  CHECK(c[0].id == ssh_id);
  CHECK(c[0].arg == "usr@192.168.1.71");
  c = ClickAt(app, m, 1150, 348);
  REQUIRE(c.size() == 1);
  CHECK(c[0].arg == "usr@192.168.1.71");

  // The Open button of the modules folder row.
  c = ClickAt(app, m, 1150, 450);
  REQUIRE(c.size() == 1);
  CHECK(c[0].kind == Command::OpenModulesFolder);
}

TEST_CASE("message bar buttons") {
  PageModel m = Fixture("status_aligned.json");
  m.status.warnings = {"no_part"};
  PageApp app;
  RecordingCanvas rc = Rec();
  lhsync::ui::Scene scene = app.Build(m, rc);
  const lhsync::ui::MessageBar *bar = nullptr;
  for (auto &w : scene.List(lhsync::ui::Scene::Content))
    if (auto *b = dynamic_cast<const lhsync::ui::MessageBar *>(w.get())) bar = b;
  REQUIRE(bar);
  CHECK(Same(bar->box, Rect{56, 256, 1168, 64}));
  REQUIRE(bar->button);
  Rect b = bar->button->box;
  CHECK(ClickAt(app, m, b.x + 5, b.y + 5).empty());
  CHECK(app.ui.tab == lhsync::pages::kTabModules);
  // The rows start under the bar.
  app.ui.tab = 0;
  Render(rc, app, m);
  CHECK(HasCard(rc, 256 + 64 + 6));

  m.status.warnings.clear();
  m.update_version = "2.1.0";
  scene = app.Build(m, rc);
  for (auto &w : scene.List(lhsync::ui::Scene::Content))
    if (auto *x = dynamic_cast<const lhsync::ui::MessageBar *>(w.get())) bar = x;
  b = bar->button->box;
  auto c = ClickAt(app, m, b.x + 5, b.y + 5);
  REQUIRE(c.size() == 1);
  CHECK(c[0].kind == Command::OpenDownloadPage);
}

TEST_CASE("scrolling: wheel moves the content, clamps, and keeps the header fixed") {
  PageModel m = Fixture("status_aligned.json");
  PageApp app;
  RecordingCanvas rc = Rec();
  // 800 high: the Status page ends at 736 + 24 < 800 and does not scroll.
  app.Wheel(m, rc, -1);
  CHECK(app.ui.scroll[0] == 0);

  app.page_h = 500;  // a shorter window
  app.Wheel(m, rc, -1);
  CHECK(app.ui.scroll[0] == 96);
  Render(rc, app, m);
  CHECK(HasCard(rc, 256 - 96));
  CHECK(FindTextAt(rc, "Headset", 132, 299 - 96));
  CHECK(FindTextAt(rc, "LHSync QPro", 56, 72));  // LHSync QPro   // header does not move
  CHECK(FindTextAt(rc, "Status", 56, 122));
  bool clip = false;
  for (auto &op : rc.ops())
    if (op.kind == DrawOp::PushClip && Same(op.rect, Rect{0, 140, 1280, 360})) clip = true;
  CHECK(clip);

  // Save report at 700 - 96 lies below the viewport (bottom 500): no click.
  CHECK(app.Click(m, rc, 1133, 700 - 96).empty());
  // At the end of the content it is inside the viewport and takes clicks there.
  app.Wheel(m, rc, -10);
  CHECK(app.ui.scroll[0] == 736 + 24 - 500);
  auto c = app.Click(m, rc, 1133, 700 - app.ui.scroll[0]);
  REQUIRE(c.size() == 1);
  CHECK(c[0].kind == Command::SaveReport);
  // Realign, scrolled above the viewport, takes no click.
  CHECK(app.Click(m, rc, 1048, 192 - app.ui.scroll[0]).empty());
  app.Wheel(m, rc, 10);
  CHECK(app.ui.scroll[0] == 0);

  // Each tab keeps its own offset; a taller page clamps it.
  app.Wheel(m, rc, -1);
  app.ShowTab(2);
  CHECK(app.ui.scroll[2] == 0);
  app.ShowTab(0);
  CHECK(app.ui.scroll[0] == 96);
  app.page_h = 800;
  app.Build(m, rc);
  CHECK(app.ui.scroll[0] == 0);
}

TEST_CASE("settings: the controller relay toggle sets controller_relay") {
  PageModel m = Fixture("status_aligned.json");
  PageApp app;
  app.ui.tab = lhsync::pages::kTabSettings;
  CHECK(ClickAt(app, m, 1173, 660).empty());  // without the row: the Headset expander
  CHECK(app.ui.headset_open);
  app.ui.headset_open = false;
  m.status.relay_part = "offered";
  auto c = ClickAt(app, m, 1173, 660);
  REQUIRE(c.size() == 1);
  CHECK(c[0].kind == Command::Set);
  CHECK(c[0].key == "controller_relay");
  CHECK(c[0].value == "true");
  CHECK(lhsync::pages::ServiceCommandJson(c[0], 7) ==
        R"({"type":"command","id":7,"cmd":"set","key":"controller_relay","value":true})");
  lhsync::JVal on;
  on.t = lhsync::JVal::Bool;
  on.b = true;
  m.status.settings.o.push_back({"controller_relay", on});
  c = ClickAt(app, m, 1173, 660);
  REQUIRE(c.size() == 1);
  CHECK(c[0].value == "false");
}

// LHSync QPro: the Room view: a click on a base station picks it, a drag turns the view and picks nothing, the wheel
// zooms.
TEST_CASE("room: pick, turn, zoom") {
  PageModel m;
  PageApp app;
  for (auto &s : lhsync::pages::PreviewSamples("2.0.0"))
    if (s.name == "room_aligned") {
      m = s.model;
      app.ui = s.ui;
    }
  REQUIRE(app.ui.tab == lhsync::pages::kTabRoom);
  RecordingCanvas rc = Rec();
  float sx = -1, sy = -1;
  for (float y = 160; y < 700 && sx < 0; y += 4)
    for (float x = 60; x < 1220 && sx < 0; x += 4)
      if (app.Build(m, rc).HitAction(x, y) == "room:pick:LHB-1A2B3C4D") sx = x, sy = y;
  REQUIRE(sx >= 0);
  CHECK(ClickAt(app, m, sx, sy).empty());
  CHECK(app.ui.room.selected == "LHB-1A2B3C4D");
  float yaw = app.ui.room.yaw_deg, pitch = app.ui.room.pitch_deg;
  app.MouseDown(m, rc, sx, sy);
  app.MouseMove(sx + 100, sy + 20);
  CHECK(app.MouseUp(m, rc, sx + 100, sy + 20).empty());
  CHECK(app.ui.room.selected == "LHB-1A2B3C4D");  // a drag is no click
  CHECK(app.ui.room.yaw_deg != yaw);
  CHECK(app.ui.room.pitch_deg > pitch);
  ClickAt(app, m, 1000, 600);  // the empty view: nothing picked
  CHECK(app.ui.room.selected.empty());
  float zoom = app.ui.room.zoom;
  app.Wheel(m, rc, 2);
  CHECK(app.ui.room.zoom > zoom);
  CHECK(app.ui.scroll[lhsync::pages::kTabRoom] == 0);
}

// LHSync QPro: the session history takes a status a second and counts the alignment's events.
TEST_CASE("history: a sample a second, events counted") {
  PageModel m = Fixture("status_aligned.json");
  for (int i = 0; i < 10; i++) {
    std::string msg = R"({"type":"status","t":)" + std::to_string(100 + i * 0.25) + R"(,"state":"aligned"})";
    REQUIRE(m.ApplyMessage(msg));
  }
  CHECK(m.history.s.size() == 3);  // t 100, 101, 102 (the fixture's later clock dropped)
  CHECK(m.history.first_t == 100);
  CHECK(m.history.s.back().aligned);
  for (const char *c : {"align.acquired", "align.candidate_refused", "align.candidate_refused", "head.pose_break",
                        "align.locked", "level.step"})
    REQUIRE(m.ApplyMessage(std::string(R"({"type":"event","t":103,"code":")") + c + R"(","text":"x"})"));
  CHECK(m.history.acquired == 1);
  CHECK(m.history.refused == 2);
  CHECK(m.history.pose_breaks == 1);
  CHECK(m.history.locked == 1);
}

// LHSync QPro: the Log tab follows its newest line; the wheel scrolls up 3 lines a notch and stops following; back at the
// end it follows again. The span buttons pick this session or the whole file.
TEST_CASE("log: follow, scroll, span") {
  PageModel m;
  PageApp app;
  for (auto &s : lhsync::pages::PreviewSamples("2.0.0"))
    if (s.name == "log_all") {
      m = s.model;
      app.ui = s.ui;
    }
  REQUIRE(app.ui.tab == lhsync::pages::kTabLog);
  RecordingCanvas rc = Rec();
  app.Build(m, rc);
  CHECK(app.ui.log_follow);
  app.Wheel(m, rc, 1);
  CHECK_FALSE(app.ui.log_follow);
  int first = app.ui.log_first;
  app.Wheel(m, rc, 1);
  CHECK(app.ui.log_first == first - 3);
  app.Wheel(m, rc, -100);
  CHECK(app.ui.log_follow);
  // the whole file has both sessions' lines, this session only the second's
  app.Build(m, rc);
  CHECK(rc.FindText("19:02:11") == nullptr);  // not drawn as HH:MM:SS in the whole file's view
  auto c = ClickAt(app, m, 100, 754);  // This session
  CHECK(c.empty());
  CHECK_FALSE(app.ui.log_all);
  Render(rc, app, m);
  CHECK(rc.FindText("20:34:12") != nullptr);
  CHECK(rc.FindText("19:05:40") == nullptr);
}

// LHSync QPro, as in 1.x: dragging a page that scrolls, its scrollbar, and the text cards.
TEST_CASE("drag to scroll: a page follows the pointer; past 8 units it's no click") {
  PageModel m = Fixture("status_aligned.json");
  PageApp app;
  app.page_h = 500;  // the Status page scrolls (up to 736 + 24 - 500)
  RecordingCanvas rc = Rec();
  const float max = 736 + 24 - 500;
  app.MouseDown(m, rc, 600, 400);
  app.MouseMove(600, 395);  // 5: not yet
  CHECK(app.ui.scroll[0] == 0);
  app.MouseMove(600, 340);  // 60 up: the content follows
  CHECK(app.ui.scroll[0] == 60);
  app.MouseMove(600, -1000);  // clamped
  CHECK(app.ui.scroll[0] == max);
  CHECK(app.MouseUp(m, rc, 600, -1000).empty());
  // a press on Save report that moves past 8 units scrolls instead of clicking
  app.MouseDown(m, rc, 1133, 700 - max);
  app.MouseMove(1133, 700 - max + 20);
  CHECK(app.MouseUp(m, rc, 1133, 700 - max + 20).empty());
  CHECK(app.ui.scroll[0] == max - 20);
  // one that stays within 8 units is still a click
  app.ui.scroll[0] = max;
  app.MouseDown(m, rc, 1133, 700 - max);
  app.MouseMove(1135, 700 - max + 4);
  auto c = app.MouseUp(m, rc, 1135, 700 - max + 4);
  REQUIRE(c.size() == 1);
  CHECK(c[0].kind == Command::SaveReport);
  CHECK(app.ui.scroll[0] == max);
}

TEST_CASE("drag to scroll: the scrollbar's thumb is taken, or jumps to a press beside it") {
  PageModel m = Fixture("status_aligned.json");
  PageApp app;
  app.page_h = 500;
  RecordingCanvas rc = Rec();
  const float max = 736 + 24 - 500, top = 140, h = 360;
  const float thumb = std::max(40.0f, h * h / (h + max));
  // a press near the track's bottom, beside the thumb: the thumb centres there
  app.MouseDown(m, rc, 1270, top + h - thumb / 2);
  CHECK(app.ui.scroll[0] == doctest::Approx(max));
  CHECK(app.MouseUp(m, rc, 1270, top + h - thumb / 2).empty());
  // taken at its middle and moved to the top: back at 0
  app.MouseDown(m, rc, 1250, top + h - thumb / 2);
  app.MouseMove(1250, top + thumb / 2 - 50);
  CHECK(app.ui.scroll[0] == 0);
  app.MouseUp(m, rc, 1250, top);
  // a page that doesn't scroll has no bar to take
  app.page_h = 800;
  app.ui.scroll[0] = 0;
  app.MouseDown(m, rc, 1270, 600);
  CHECK(app.ui.scroll_drag == 0);
}

TEST_CASE("drag to scroll: a text card moves a line per line height; the log follows again at its end") {
  PageModel m;
  PageApp app;
  for (auto &s : lhsync::pages::PreviewSamples("2.0.0"))
    if (s.name == "log_all") {
      m = s.model;
      app.ui = s.ui;
    }
  REQUIRE(app.ui.tab == lhsync::pages::kTabLog);
  RecordingCanvas rc = Rec();
  app.Build(m, rc);
  REQUIRE(app.ui.log_follow);
  lhsync::ui::Rect box = lhsync::pages::LogCardBox(app.page_h);
  float cx = box.x + 200, cy = box.y + box.h / 2;
  app.MouseDown(m, rc, cx, cy);
  int last = app.ui.log_first;
  app.MouseMove(cx, cy + 72);  // down 3 lines: older lines come in
  CHECK(app.ui.log_first == last - 3);
  CHECK_FALSE(app.ui.log_follow);
  app.MouseMove(cx, cy - 200);  // back past the newest line
  CHECK(app.ui.log_first == last);
  CHECK(app.ui.log_follow);
  CHECK(app.MouseUp(m, rc, cx, cy - 200).empty());
}

TEST_CASE("drag to scroll: the Room view still turns") {
  PageModel m;
  PageApp app;
  for (auto &s : lhsync::pages::PreviewSamples("2.0.0"))
    if (s.name == "room_aligned") {
      m = s.model;
      app.ui = s.ui;
    }
  REQUIRE(app.ui.tab == lhsync::pages::kTabRoom);
  RecordingCanvas rc = Rec();
  float yaw = app.ui.room.yaw_deg;
  app.MouseDown(m, rc, 400, 400);
  app.MouseMove(460, 400);
  CHECK(app.ui.scroll_drag == 0);
  CHECK(app.ui.room.yaw_deg != yaw);
  app.MouseUp(m, rc, 460, 400);
}
