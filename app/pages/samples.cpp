#include "app/pages/samples.h"

#include <cmath>
#include <cstdio>

#include "app/pages/strings.h"
#include "core/rig/registry.h"
#include "core/util/modules.h"
#include "core/util/json.h"
#include "core/util/strings.h"

namespace lhsync {
namespace pages {

namespace {

// The modules built into this build, with `version`.
std::vector<Module> SampleModules(const std::string &version) {
  size_t n = 0;
  const HeadsetManifest *list = HeadsetManifests(&n);
  return BuiltinModules(list, n, version);
}

// First model of the first module with this install method; empty when none.
std::string ModelOf(const char *method) {
  for (auto &m : SampleModules(""))
    if (m.method == method && !m.models.empty()) return m.models.front().name;
  return std::string();
}

std::string AdbModel() {
  std::string m = ModelOf("adb_root_module");
  return m.empty() ? std::string("Headset") : m;
}

std::string AdbCodename() {
  for (auto &m : SampleModules(""))
    if (m.method == "adb_root_module" && !m.models.empty() && !m.models.front().codenames.empty())
      return m.models.front().codenames.front();
  return "device";
}

void Station(JsonWriter &w, const char *serial, int channel, double seen_s, double support, double dist) {
  w.BeginObject().Key("serial").Str(serial).Key("generation").Int(2).Key("channel").Int(channel);
  if (seen_s >= 0) w.Key("support").Num(support).Key("seen_s").Num(seen_s).Key("distance_m").Num(dist);
  w.EndObject();
}

// LHSync QPro: a pose at p facing the point `at` (its -z axis), upright.
RoomPose Facing(float x, float y, float z, float ax, float ay, float az) {
  RoomPose r;
  r.p[0] = x, r.p[1] = y, r.p[2] = z;
  float f[3] = {ax - x, ay - y, az - z};
  float fl = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
  for (float &v : f) v /= fl;
  float rt[3] = {-f[2], 0, f[0]};  // f x up
  float rl = std::sqrt(rt[0] * rt[0] + rt[2] * rt[2]);
  rt[0] /= rl, rt[2] /= rl;
  float up[3] = {rt[1] * f[2] - rt[2] * f[1], rt[2] * f[0] - rt[0] * f[2], rt[0] * f[1] - rt[1] * f[0]};
  for (int i = 0; i < 3; i++) {
    r.r[i * 3 + 0] = rt[i];
    r.r[i * 3 + 1] = up[i];
    r.r[i * 3 + 2] = -f[i];
  }
  return r;
}

// LHSync QPro: a room of 2.4 x 3 m: the sample's two base stations and a third one in a corner, the head seated.
RoomModel SampleRoom() {
  RoomModel r;
  r.vr = true;
  r.head_ok = true;
  r.head = Facing(0.3f, 1.22f, 0.4f, -0.4f, 1.0f, -1.2f);
  r.stations.push_back({"LHB-1A2B3C4D", Facing(-1.1f, 2.21f, -1.45f, 0.2f, 1.0f, 0.3f)});
  r.stations.push_back({"LHB-5E6F7A8B", Facing(1.15f, 1.87f, 0.1f, -0.2f, 1.0f, 0.2f)});
  r.stations.push_back({"LHB-9C0D1E2F", Facing(-1.1f, 2.19f, 1.45f, 0.2f, 1.0f, 0.0f)});
  r.raw_ok = true;  // raw tracking space = standing space
  r.play_ok = true;
  const float c[4][3] = {{-1.2f, 0, -1.5f}, {1.2f, 0, -1.5f}, {1.2f, 0, 1.5f}, {-1.2f, 0, 1.5f}};
  for (int k = 0; k < 4; k++)
    for (int i = 0; i < 3; i++) r.play[k][i] = c[k][i];
  return r;
}

// LHSync QPro: 20 minutes of a session: aligned after the first minute, a pose break at 9 min, the head turned away
// from one station for a while.
void SampleHistory(PageModel &m) {
  m.history = History{};
  StatusModel st = m.status;
  for (int i = 0; i <= 1200; i++) {
    double t = 5000 + i;
    bool aligned = i >= 60 && !(i >= 540 && i < 552);
    st.state = aligned ? "aligned" : "acquiring";
    st.median_deg = 0.15 + 0.04 * std::sin(i / 37.0) + 0.02 * std::sin(i / 5.3);
    st.spots_per_s = 260 + 60 * std::sin(i / 23.0);
    st.sightings_per_s = aligned ? 140 + 50 * std::sin(i / 19.0) : 0;
    st.rtt_ms = 6 + 1.5 * std::sin(i / 11.0) + (i % 97 == 0 ? 9 : 0);
    if (st.stations.size() >= 2) {
      st.stations[0].support = aligned ? 400 + 120 * std::sin(i / 60.0) : 0;
      st.stations[1].support = aligned && (i < 700 || i > 900) ? 300 + 90 * std::cos(i / 45.0) : 0;
    }
    m.history.AddStatus(t, st);
  }
  for (const char *e : {"align.acquired", "align.locked", "head.pose_break", "align.unlocked", "align.acquired",
                        "align.locked", "align.candidate_refused", "head.pose_break"})
    m.history.AddEvent(e);
}

// LHSync QPro: a log of two sessions, the second still running.
std::vector<std::string> SampleLog() {
  std::vector<std::string> l;
  auto add = [&](int h, int m, int s, const std::string &t) {
    char b[24];
    std::snprintf(b, sizeof b, "2026-12-24 %02d:%02d:%02d ", h, m, s);
    l.push_back(b + t);
  };
  add(19, 2, 11, "service.started version=2.0.0 host=steamvr os=windows data_dir=%LOCALAPPDATA%\\LHSync");
  add(19, 2, 12, "steamvr.tap_installed");
  add(19, 2, 14, "link.connected id=43718136 model=\"Quest Pro\" address=<host>:47280 part=2.0.0");
  add(19, 2, 15, "camera.frame_period cam=2 period_ms=66.667 grid=quest60");
  add(19, 2, 31, "align.acquired yaw=125.31 t=[0.418 2.141 -1.286] support=88 tight=31");
  add(19, 5, 40, "align.locked stations=3 held=1245/803/1460");
  add(19, 48, 3, "link.ended id=43718136 reason=stopped hello=true frames=true");
  add(19, 48, 3, "service.stopped");
  add(20, 14, 52, "service.started version=2.0.0 host=steamvr os=windows data_dir=%LOCALAPPDATA%\\LHSync");
  add(20, 14, 53, "steamvr.tap_installed");
  add(20, 14, 55, "link.connected id=43718136 model=\"Quest Pro\" address=<host>:47280 part=2.0.0");
  add(20, 14, 55, "link.front_cameras on=true");
  add(20, 14, 56, "camera.frame_period cam=2 period_ms=66.667 grid=quest60");
  add(20, 14, 56, "camera.frame_period cam=3 period_ms=66.667 grid=quest60");
  add(20, 15, 9, "timing.estimate pose_delay_ms=11.8 frames=2400");
  add(20, 15, 12, "align.seeded yaw=125.30 from=state.json");
  add(20, 15, 18, "identity.ok stations=3");
  for (int i = 0; i < 12; i++)
    add(20, 16, 4 + 4 * i, "level.step tilt_deg=0." + std::to_string(10 + i % 5) + " sd_deg=0.04 stations=3");
  add(20, 18, 40, "align.locked stations=3 held=1302/911/1534");
  add(20, 31, 7, "head.pose_break gap_s=0.21 jump_cm=14");
  add(20, 31, 7, "align.unlocked reason=pose_break");
  add(20, 31, 9, "align.candidate_refused reason=held yaw=-54.70 support=21 current=6 apart_m=2.31 "
                 "(every station holds the current fit: 1210/860/1402 sightings)");
  add(20, 34, 12, "align.locked stations=3 held=1188/840/1377");
  return l;
}

void SetLanguage(PageModel &m, const char *lang) {
  JVal v;
  v.t = JVal::Str;
  v.s = lang;
  m.status.settings.t = JVal::Obj;
  m.status.settings.o.push_back({"language", v});
}

}  // namespace

const std::vector<std::string> &SampleStates() {
  static const std::vector<std::string> states = {
      "no_hmd",     "lighthouse_hmd", "disabled",        "searching",        "connecting",
      "part_error", "no_cameras",     "no_stations",     "settling",         "acquiring",
      "acquiring_still", "acquiring_frozen", "aligned", "paused",            "not_responding"};
  return states;
}

std::string SampleStatusJson(const std::string &state_in, const std::string &model_name,
                             const std::vector<std::string> &warnings) {
  std::string state = state_in;
  std::string head = "moving";
  if (state == "acquiring_still") { state = "acquiring"; head = "still"; }
  if (state == "acquiring_frozen") { state = "acquiring"; head = "frozen"; }
  bool off = state == "no_hmd" || state == "lighthouse_hmd" || state == "disabled";
  bool no_part = off || state == "searching";
  bool aligned = state == "aligned" || state == "paused";
  bool frames = !no_part && state != "connecting" && state != "part_error" && state != "no_cameras";

  JsonWriter w;
  w.BeginObject().Key("type").Str("status").Key("t").Num(5321.5).Key("state").Str(state);
  w.Key("warnings").BeginArray();
  for (auto &x : warnings) w.Str(x);
  w.EndArray();
  w.Key("hmd").BeginObject().Key("model").Str(off && state != "no_hmd" ? "Lighthouse HMD" : "")
      .Key("streamer").Str(no_part ? "" : "vrlink").EndObject();
  if (!no_part) {
    w.Key("headset").BeginObject().Key("model").Str(model_name).Key("id").Str("28bab817")
        .Key("address").Str("192.168.1.50").Key("firmware").Str("v74.1022").Key("part").Str("2.0.0")
        .Key("picked_by").Str("peers").Key("candidates").BeginArray()
        .BeginObject().Key("model").Str(model_name).Key("id").Str("28bab817").Key("address").Str("192.168.1.50")
        .EndObject()
        .BeginObject().Key("model").Str(model_name).Key("id").Str("6c0e41d2").Key("address").Str("192.168.1.62")
        .EndObject()
        .EndArray().EndObject();
  }
  w.Key("link").BeginObject().Key("state").Str(no_part ? "searching" : "connected");
  if (!no_part) {
    w.Key("rtt_ms").Num(3.2).Key("cameras_used").Int(frames ? 2 : 0).Key("camera_fps").Num(frames ? 75 : 0)
        .Key("spots_per_s").Num(frames ? 41 : 0).Key("sightings_per_s").Num(aligned ? 268 : 0)
        .Key("frame_age_s").Num(frames ? 0.02 : 9.5).Key("head").Str(head);
    if (head == "frozen") w.Key("head_s").Num(12);
  }
  if (state == "part_error")
    w.Key("error").BeginObject().Key("code").Str("camera_busy")
        .Key("text").Str("The camera service refused the capture: device busy.").EndObject();
  w.EndObject();
  w.Key("lighthouse").BeginObject().Key("driver").Str(state == "settling" ? "openhouse" : "steamvr")
      .Key("settled").Bool(state != "settling").Key("stations_listed").Int(off ? 0 : state == "no_stations" ? 1 : 2)
      .Key("tracked_devices").Int(off ? 0 : 3)
      .Key("worn_near_head").Int(off ? 0 : 2).EndObject();
  w.Key("stations").BeginArray();
  if (!off) {
    if (aligned) {
      Station(w, "LHB-1A2B3C4D", 1, 0.4, 432, 3.34);
      Station(w, "LHB-5E6F7A8B", 2, 6.2, 337, 2.48);
    } else if (state == "no_stations") {
      Station(w, "LHB-1A2B3C4D", 1, -1, 0, 0);
    } else {
      Station(w, "LHB-1A2B3C4D", 1, -1, 0, 0);
      Station(w, "LHB-5E6F7A8B", 2, -1, 0, 0);
    }
  }
  w.EndArray();
  w.Key("alignment").BeginObject().Key("has").Bool(aligned).Key("locked").Bool(aligned)
      .Key("paused").Bool(state == "paused");
  if (aligned) {
    w.Key("yaw_deg").Num(-37.42).Key("t").BeginArray().Num(1.214).Num(-0.087).Num(-2.503).EndArray()
        .Key("median_deg").Num(0.14).Key("sightings").Int(769).Key("since_s").Num(781).Key("settling_cm").Num(0.3);
  } else if (!off) {
    w.Key("since_s").Num(42);
  }
  w.EndObject();
  w.Key("timing").BeginObject().Key("pose_delay_ms").Num(aligned ? 41.6 : 38.0).Key("learned").Bool(aligned)
      .EndObject();
  w.Key("level").BeginObject().Key("source").Str(aligned ? "cameras" : "none");
  if (aligned) w.Key("tilt_deg").Num(0.42).Key("sd_deg").Num(0.05);
  w.EndObject();
  w.Key("tap").BeginObject().Key("installed").Bool(!no_part).Key("calls").Int(aligned ? 2841230 : 0)
      .Key("hmd_poses").Int(aligned ? 1120400 : 0).Key("lighthouse_poses").Int(aligned ? 1720830 : 0)
      .Key("moved").Int(aligned ? 1720830 : 0).Key("ns_per_call").Int(aligned ? 310 : 0).EndObject();
  w.Key("recording").BeginObject().Key("on").Bool(false).Key("path").Str("").EndObject();
  w.Key("settings").BeginObject().Key("version").Int(1).Key("enabled").Bool(state != "disabled")
      .Key("hosts").BeginArray().EndArray().Key("level_with_imu").Bool(true).Key("hide_unplaced").Bool(true)
      .Key("record_sessions").Bool(false).Key("show_window_on_start").Bool(true).Key("check_updates").Bool(true)
      .EndObject();
  w.EndObject();
  return w.str();
}

PageModel SampleModel(const std::string &state, const std::string &app_version) {
  PageModel m;
  m.app_version = app_version;
  m.ApplyMessage(std::string("{\"type\":\"hello\",\"protocol\":1,\"version\":") + JQuote(app_version) +
                 ",\"pid\":1234,\"host\":\"steamvr\",\"os\":\"windows\",\"data_dir\":\"%LOCALAPPDATA%\\\\LHSync\"}");
  bool nr = state == "not_responding";
  m.ApplyMessage(SampleStatusJson(nr ? "aligned" : state, AdbModel(), {}));
  m.not_responding = nr;
  const char *ev[][2] = {
      {"link.connected", "link.connected address=192.168.1.50 rtt_ms=3.2"},
      {"stations.listed", "stations.listed count=2 source=steamvr"},
      {"alignment.acquired", "alignment.acquired yaw_deg=-37.42 median_deg=0.14 sightings=212"},
      {"timing.learned", "timing.learned pose_delay_ms=41.6"},
  };
  double t = 4540;
  for (auto &e : ev) {
    m.ApplyMessage(std::string("{\"type\":\"event\",\"t\":") + JNumber(t) + ",\"code\":" + JQuote(e[0]) +
                   ",\"text\":" + JQuote(e[1]) + "}");
    t += 37.5;
  }
  return m;
}

std::vector<Sample> PreviewSamples(const std::string &app_version) {
  std::vector<Sample> out;
  // LHSync QPro: the Korean pages, then every sample in English (their language set, not the system's)
  for (const char *state : {"aligned", "acquiring", "searching"})
    for (int t = 0; t < 3; t++) {
      static const char *tabs_ko[] = {"status", "details", "settings"};
      Sample s;
      s.name = std::string("ko_") + tabs_ko[t] + "_" + state;
      s.model = SampleModel(state, app_version);
      JVal ko;
      ko.t = JVal::Str;
      ko.s = "ko";
      s.model.status.settings.t = JVal::Obj;
      s.model.status.settings.o.push_back({"language", ko});
      s.ui.tab = t;
      out.push_back(std::move(s));
    }
  const char *tabs[] = {"status", "details", "settings"};
  for (const std::string &state : SampleStates()) {
    for (int t = 0; t < 3; t++) {
      Sample s;
      s.name = std::string(tabs[t]) + "_" + state;
      s.model = SampleModel(state, app_version);
      s.ui.tab = t;
      out.push_back(std::move(s));
    }
  }

  // Message bars, one file each, over the aligned status.
  const char *warnings[] = {"restart_steamvr", "space_calibrator_loaded", "origin_offset_changed", "no_part",
                            "part_old",        "level_none",              "relay_restart",         "update_available"};
  for (const char *code : warnings) {
    Sample s;
    s.name = std::string("status_warning_") + code;
    bool searching = std::string(code) == "no_part";
    s.model = SampleModel(searching ? "searching" : "aligned", app_version);
    std::vector<std::string> wl;
    if (std::string(code) == "update_available") {
      s.model.update_version = "2.1.0";
    } else {
      wl.push_back(code);
    }
    s.model.ApplyMessage(SampleStatusJson(searching ? "searching" : "aligned", AdbModel(), wl));
    if (std::string(code) == "part_old") s.model.status.part_version = "1.28.0";
    s.ui.tab = kTabStatus;
    out.push_back(std::move(s));
  }
  {
    Sample s;
    s.name = "status_warning_all";
    s.model = SampleModel("aligned", app_version);
    std::vector<std::string> several;
    several.push_back("restart_steamvr");
    several.push_back("level_none");
    several.push_back("part_old");
    s.model.ApplyMessage(SampleStatusJson("aligned", AdbModel(), several));
    s.model.status.part_version = "1.28.0";
    s.model.update_version = "2.1.0";
    out.push_back(std::move(s));
  }

  // LHSync QPro: the alignment lock on; the channels as the cameras heard them (confirmed, another, not yet)
  {
    Sample s;
    s.name = "status_locked";
    s.model = SampleModel("aligned", app_version);
    s.model.status.align_locked = true;
    if (s.model.status.stations.size() >= 2) {
      s.model.status.stations[0].heard = s.model.status.stations[0].channel;
      s.model.status.stations[0].heard_by = 0.2;
      s.model.status.stations[1].heard = s.model.status.stations[0].channel;
      s.model.status.stations[1].heard_by = 0.2;
    }
    s.ui.tab = kTabStatus;
    out.push_back(std::move(s));
  }
  // LHSync QPro: the Room tab (aligned; a station picked; not aligned yet; without SteamVR; Korean) and the
  // Statistics tab (20 minutes; nothing yet; Korean)
  for (const char *name : {"room_aligned", "room_selected", "room_acquiring", "room_no_vr", "ko_room_selected"}) {
    Sample s;
    s.name = name;
    std::string n = name;
    s.model = SampleModel(n == "room_acquiring" ? "acquiring" : "aligned", app_version);
    if (n != "room_no_vr") s.model.room = SampleRoom();
    // the light map: the ceiling light, two monitors on the desk, a lamp by the bed, a window
    for (auto l : std::vector<LightInfo>{{{0.0f, 2.4f, 0.0f}, 5200}, {{1.05f, 1.0f, -0.55f}, 2100},
                                         {{1.05f, 1.0f, -0.05f}, 1800}, {{-1.0f, 0.6f, -1.3f}, 420},
                                         {{-1.2f, 1.5f, 0.6f}, 90}})
      s.model.status.lights.push_back(l);
    if (n.find("selected") != std::string::npos) s.ui.room.selected = "LHB-1A2B3C4D";
    for (auto &st : s.model.status.stations)  // LHSync QPro: station refinement's offset
      if (st.serial == "LHB-1A2B3C4D") st.refined_mm = 4.8;
    if (n.compare(0, 3, "ko_") == 0) SetLanguage(s.model, "ko");
    if (s.model.status.stations.size() >= 2) {
      s.model.status.stations[0].heard = s.model.status.stations[0].channel;
      s.model.status.stations[0].heard_by = 0.2;
    }
    s.ui.tab = kTabRoom;
    s.ui.room.yaw_deg = 20;
    s.ui.room.fitted = true;
    out.push_back(std::move(s));
  }
  // LHSync QPro: the Log tab (this session, the whole file, scrolled up, nothing yet; Korean) and the About tab
  for (const char *name : {"log_session", "log_all", "log_scrolled", "log_empty", "ko_log_session", "about",
                           "about_scrolled", "ko_about"}) {
    Sample s;
    s.name = name;
    std::string n = name;
    s.model = SampleModel("aligned", app_version);
    if (n.compare(0, 3, "ko_") == 0) SetLanguage(s.model, "ko");
    bool about = n.find("about") != std::string::npos;
    s.ui.tab = about ? kTabAbout : kTabLog;
    s.ui.log_fixed = true;
    if (n != "log_empty") s.ui.log_raw = SampleLog();
    s.ui.log_all = n == "log_all";
    if (n == "log_scrolled") {
      s.ui.log_all = true;
      s.ui.log_follow = false;
      s.ui.log_first = 2;
    }
    if (n == "about_scrolled") s.ui.about_first = 60;
    out.push_back(std::move(s));
  }
  for (const char *name : {"stats_session", "stats_session_all", "stats_empty", "ko_stats_session"}) {
    Sample s;
    s.name = name;
    std::string n = name;
    s.model = SampleModel("aligned", app_version);
    if (n != "stats_empty") SampleHistory(s.model);
    if (n.compare(0, 3, "ko_") == 0) SetLanguage(s.model, "ko");
    s.ui.stats_all = n == "stats_session_all";
    s.ui.tab = kTabStats;
    out.push_back(std::move(s));
  }
  {
    Sample s;
    s.name = "status_fair";
    s.model = SampleModel("aligned", app_version);
    s.model.status.median_deg = 0.38;
    s.ui.tab = kTabStatus;
    out.push_back(std::move(s));
  }
  {
    Sample s;
    s.name = "settings_dialog_reset_room";
    s.model = SampleModel("aligned", app_version);
    s.ui.tab = kTabSettings;
    s.ui.dialog = "reset_room";
    out.push_back(std::move(s));
  }
  {
    Sample s;
    s.name = "settings_headset_open";
    s.model = SampleModel("aligned", app_version);
    s.ui.tab = kTabSettings;
    s.ui.headset_open = true;
    s.ui.scroll[kTabSettings] = 10000;  // clamped to the content's end: the open expander with its footer
    out.push_back(std::move(s));
  }
  {
    Sample s;
    s.name = "settings_monado";
    s.model = SampleModel("aligned", app_version);
    s.model.host = "monado";
    s.ui.tab = kTabSettings;
    out.push_back(std::move(s));
  }
  // Settings with a headset part that takes controllers: the relay off, on with a part that has no relay key, and on.
  const char *relay[][2] = {{"off", "offered"}, {"no_key", "no_key"}, {"on", "ready"}};
  for (auto &r : relay) {
    Sample s;
    s.name = std::string("settings_relay_") + r[0];
    s.model = SampleModel("aligned", app_version);
    s.model.status.relay_part = r[1];
    JVal on;
    on.t = JVal::Bool;
    on.b = std::string(r[0]) != "off";
    s.model.status.settings.o.push_back({"controller_relay", on});
    s.ui.tab = kTabSettings;
    out.push_back(std::move(s));
  }
  {
    Sample s;
    s.name = "details_events_open";
    s.model = SampleModel("aligned", app_version);
    s.ui.tab = kTabDetails;
    s.ui.events_open = true;
    out.push_back(std::move(s));
  }
  {
    Sample s;
    s.name = "status_stations_closed";
    s.model = SampleModel("aligned", app_version);
    s.ui.stations_open = false;
    out.push_back(std::move(s));
  }

  // The two reasons the app finds while no service answers.
  for (const char *reason : {"host_off", "driver_off"}) {
    Sample s;
    s.name = std::string("status_") + reason;
    s.model.app_version = app_version;
    s.model.no_service = reason;
    out.push_back(std::move(s));
  }

  {
    Sample s;
    s.name = "status_host_off_monado";
    s.model.app_version = app_version;
    s.model.no_service = "host_off";
    s.model.setup.monado_enabled = true;
    out.push_back(std::move(s));
  }
  {
    Sample s;
    s.name = "status_report_saved";
    s.model = SampleModel("aligned", app_version);
    s.model.report = PageModel::Report::Saved;
    s.model.report_file = "LHSync-report-20261221-184700.zip";
    s.ui.scroll[kTabStatus] = 10000;  // clamped to the content's end: the report row
    out.push_back(std::move(s));
  }

  // Modules tab states.
  std::string model = AdbModel(), code = AdbCodename();
  auto modules = [&](const char *name) {
    Sample s;
    s.name = std::string("modules_") + name;
    s.model.app_version = app_version;
    s.model.setup.modules = SampleModules(app_version);
    s.ui.tab = kTabModules;
    return s;
  };
  AdbDevice dev{"SER-0001", model, code, true};
  {
    Sample s = modules("no_headset");
    out.push_back(std::move(s));
  }
  {
    Sample s = modules("usb_debugging_refused");
    AdbDevice d = dev;
    d.authorized = false;
    d.model.clear();
    d.codename.clear();
    s.model.setup.devices.push_back(d);
    out.push_back(std::move(s));
  }
  {
    Sample s = modules("root_refused");
    s.model.setup.devices.push_back(dev);
    s.model.setup.root = StepState::Failed;
    out.push_back(std::move(s));
  }
  {
    Sample s = modules("not_installed");
    s.model.setup.devices.push_back(dev);
    s.model.setup.root = StepState::Done;
    out.push_back(std::move(s));
  }
  {
    Sample s = modules("installing");
    s.model.setup.devices.push_back(dev);
    s.model.setup.root = StepState::Done;
    s.model.setup.install = StepState::Running;
    out.push_back(std::move(s));
  }
  for (const char *name : {"installed", "ko_installed"}) {  // LHSync QPro: and in Korean (the module notes)
    Sample s = modules(name);
    s.model.setup.devices.push_back(dev);
    s.model.setup.root = StepState::Done;
    s.model.setup.part_installed = app_version;
    s.model.setup.network = SetupModel::Network::Answers;
    s.model.setup.network_address = "192.168.1.50";
    if (std::string(name).compare(0, 3, "ko_") == 0) SetLanguage(s.model, "ko");
    out.push_back(std::move(s));
  }
  {
    Sample s = modules("update");
    s.model.setup.devices.push_back(dev);
    s.model.setup.root = StepState::Done;
    s.model.setup.part_installed = "1.28";
    out.push_back(std::move(s));
  }
  {
    Sample s = modules("failed");
    s.model.setup.devices.push_back(dev);
    s.model.setup.root = StepState::Done;
    s.model.setup.install = StepState::Failed;
    s.model.setup.install_output = "! Installation failed: the module zip is not readable";
    out.push_back(std::move(s));
  }
  {
    Sample s = modules("silent");
    s.model.setup.devices.push_back(dev);
    s.model.setup.root = StepState::Done;
    s.model.setup.part_installed = app_version;
    s.model.setup.network = SetupModel::Network::Silent;
    out.push_back(std::move(s));
  }
  {
    Sample s = modules("unknown_device");
    AdbDevice d = dev;
    d.model.clear();
    d.codename = "unknownboard";
    s.model.setup.devices.push_back(d);
    out.push_back(std::move(s));
  }
  {
    Sample s = modules("ssh_typing");
    s.model.setup.devices.push_back(dev);
    s.model.setup.root = StepState::Done;
    s.model.setup.part_installed = app_version;
    for (auto &m : s.model.setup.modules)
      if (m.method == "ssh_script") {
        s.ui.text["ssh." + m.id] = "admin@192.168.1.71";
        s.ui.focus = "ssh." + m.id;
        s.ui.caret = s.ui.text["ssh." + m.id].size();
        break;
      }
    out.push_back(std::move(s));
  }
  {
    Sample s = modules("ssh_ran_already");
    for (auto &m : s.model.setup.modules)
      if (m.method == "ssh_script") {
        s.ui.text["ssh." + m.id] = "admin@192.168.1.71";
        s.model.setup.ssh_id = m.id;
        s.model.setup.ssh_state = StepState::Done;
        s.model.setup.ssh_text = StrFill("modules.ssh.ran_already", {{"v", m.version}});
        break;
      }
    out.push_back(std::move(s));
  }
  {
    // A module of the modules folder, a folder that is no module, and a headset of the added module connected.
    Sample s = modules("added_module");
    Module m;
    m.id = "example";
    m.version = "0.3.1";
    m.note = "Needs root. Tested on firmware 5.13.";
    m.models.push_back({"Example One", {"exone"}, {"exampleone"}});
    m.method = "adb_root_module";
    m.file = "example-part.zip";
    m.module_id = "example_part";
    s.model.setup.modules.push_back(m);
    s.model.setup.faults.push_back({"draft", "headset.json has no version"});
    s.model.setup.devices.push_back({"SER-0002", "Example One", "exone_a", true});
    s.model.setup.root = StepState::Done;
    s.model.setup.part_installed = "0.3.0";
    out.push_back(std::move(s));
  }
  {
    // A headset on the network whose headset part updates itself, older than this app; its update failed.
    Sample s = modules("self_update");
    s.model.status.received = true;
    s.model.status.headset_model = ModelOf("ssh_script");
    s.model.status.part_version = "1.28";
    s.model.status.part_ships = app_version;
    s.model.status.part_updatable = true;
    s.model.status.part_update =
        "update failed: LHSync-frame.tar.gz: SHA-256 e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855, "
        "SHA256SUMS lists 9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08";
    s.model.status.warnings.push_back("part_old");
    out.push_back(std::move(s));
  }
  {
    Sample s = modules("linux");
    s.model.linux_rows = true;
    s.model.setup.pc_driver_installed = true;
    s.model.setup.devices.push_back(dev);
    s.model.setup.root = StepState::Done;
    s.model.setup.part_installed = "1.28";
    out.push_back(std::move(s));
  }
  {
    Sample s = modules("linux_pending");
    s.model.linux_rows = true;
    s.model.setup.monado_enabled = true;
    s.model.setup.monado_pending = true;
    out.push_back(std::move(s));
  }
  {
    Sample s = modules("linux_failed");
    s.model.linux_rows = true;
    s.model.setup.pc_error = "vrpathreg not found: start SteamVR once, then install again";
    out.push_back(std::move(s));
  }
  return out;
}

}  // namespace pages
}  // namespace lhsync
