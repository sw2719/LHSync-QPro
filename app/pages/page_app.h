// The page set: header, tabs, the four tabs' pages, the dialog, and the input rules.
#pragma once
#include <map>
#include <string>
#include <vector>

#include "app/pages/command.h"
#include "app/pages/model.h"
#include "ui/widgets.h"

namespace lhsync {
namespace pages {

// LHSync QPro: Room and Statistics after upstream's four; the tab bar shows them after Details (kTabOrder).
enum Tab { kTabStatus = 0, kTabDetails = 1, kTabSettings = 2, kTabModules = 3, kTabRoom = 4, kTabStats = 5, kTabCount = 6 };
constexpr int kTabOrder[kTabCount] = {kTabStatus, kTabDetails, kTabRoom, kTabStats, kTabSettings, kTabModules};

// LHSync QPro: the Room tab's view: turned about the vertical (yaw) and down (pitch) around the room's centre.
struct RoomView {
  float yaw_deg = 0, pitch_deg = 35;
  float zoom = 1;          // > 1: nearer
  bool fitted = false;     // yaw set from the head's facing once
  std::string selected;    // the base station picked (serial); empty: none
};

struct UiState {
  int tab = kTabStatus;
  float scroll[kTabCount] = {0, 0, 0, 0, 0, 0};
  bool stations_open = true;
  bool events_open = false;
  bool headset_open = false;   // Settings: headset choice
  bool language_open = false;  // Settings: the language (LHSync QPro)
  bool devices_open = false;   // Modules: device choice
  std::string dialog;          // "reset_room" or empty
  std::map<std::string, std::string> text;  // text box contents by id
  std::string focus;           // id of the focused text box
  size_t caret = 0;            // byte offset in the focused text box
  float hover_x = -1e9f, hover_y = -1e9f;
  std::string pressed;         // action under the pointer when the button went down
  // LHSync QPro: the Room tab's view, and dragging it: from (drag_x, drag_y), the view as it was then; moved: past
  // kDragMoved, so letting go isn't a click
  RoomView room;
  bool dragging = false, drag_moved = false;
  float drag_x = 0, drag_y = 0, drag_yaw = 0, drag_pitch = 0;
  bool stats_all = false;      // Statistics: the whole session, else the last 10 minutes
};

// State block of the Status tab; also the tray tooltip (title).
struct StateView {
  ui::StateIcon::Kind icon = ui::StateIcon::Paused;
  std::string code;   // strings key stem: "aligned", "acquiring_still", "not_responding", ...
  std::string title;
  std::string line;
};

StateView StateOf(const PageModel &m);

// Text of a duration: "42 s", "13 min", "2 h 5 min".
std::string Duration(double s);

// Builders of each tab's content. Return the page y of the content's end (without the scroll offset).
struct PageContext {
  const PageModel &m;
  const UiState &ui;
  ui::Canvas &measure;
  ui::Scene &scene;
  float scroll;   // offset subtracted from every content y
  float page_h;
};

float BuildStatusPage(PageContext &c);
float BuildDetailsPage(PageContext &c);
float BuildSettingsPage(PageContext &c);
float BuildModulesPage(PageContext &c);
float BuildRoomPage(PageContext &c);   // LHSync QPro
// LHSync QPro: the Room view's yaw that looks the way the headset faces (from behind it).
float RoomFacingYaw(const PageModel &m);

// LHSync QPro: a base station's label in VR (app/overlay.cpp), kLabelWidth x kLabelHeight units on a cleared target:
// its name, channel, when the cameras last saw it and its sightings.
constexpr float kLabelWidth = 320, kLabelHeight = 132;
struct StationLabel {
  std::string name, channel, seen, sightings;
  ui::Color channel_color, dot;
  std::string Key() const;  // what it shows: drawn again when this changes
};
StationLabel StationLabelOf(const PageModel &m, const std::string &serial);
void DrawStationLabel(ui::Canvas &cv, const StationLabel &l);
float BuildStatsPage(PageContext &c);  // LHSync QPro

enum class Key { Left, Right, Home, End, Backspace, Delete, Enter, Escape };
enum class Cursor { Arrow, Hand, IBeam };

class PageApp {
 public:
  UiState ui;
  float page_h = 800;  // page height in units: 800 on the overlay; client height / scale in the window

  // The scene of the current tab; clamps the tab's scroll offset to the content.
  ui::Scene Build(const PageModel &m, ui::Canvas &measure);
  void Draw(ui::Canvas &cv, const PageModel &m, double time_s);

  // Input in page units. Each returns the commands the input triggered.
  void MouseMove(float x, float y);
  void MouseLeave();
  void MouseDown(const PageModel &m, ui::Canvas &measure, float x, float y);
  std::vector<Command> MouseUp(const PageModel &m, ui::Canvas &measure, float x, float y);
  std::vector<Command> Click(const PageModel &m, ui::Canvas &measure, float x, float y);
  void Wheel(const PageModel &m, ui::Canvas &measure, float notches);
  std::vector<Command> KeyDown(const PageModel &m, ui::Canvas &measure, Key key);
  void TypeText(const std::string &utf8);
  // Pastes text into the focused text box; line breaks end the pasted text.
  void Paste(const std::string &utf8);

  bool Animated(const PageModel &m, ui::Canvas &measure);
  Cursor CursorAt(const PageModel &m, ui::Canvas &measure, float x, float y);
  void ShowTab(int tab);

 private:
  std::vector<Command> Activate(const std::string &action);
};

}  // namespace pages
}  // namespace lhsync
