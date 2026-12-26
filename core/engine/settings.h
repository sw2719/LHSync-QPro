// Settings: the content of settings.json in the data folder.
#pragma once
#include <string>
#include <vector>

#include "core/util/event.h"
#include "core/util/json.h"

namespace lhsync {

struct Settings {
  bool enabled = true;               // false: the service searches no headset and applies no transform
  std::vector<std::string> hosts;    // addresses of headsets the search asks directly
  bool level_with_imu = true;        // the gravity filter levels the room
  bool hide_unplaced = true;         // lighthouse devices are reported as not tracked until the first alignment
  bool record_sessions = false;      // every session is recorded to recordings/
  bool show_window_on_start = true;  // the app shows its window when the service starts it
  bool check_updates = true;         // the app asks for the latest release once per start
  bool controller_relay = false;     // the hand controllers go to a headset part that holds this PC's relay key
  bool lock_alignment = true;        // LHSync QPro: an alignment every station held is kept (Solver, kLockAfter)
  bool refine_stations = true;       // LHSync QPro: station refinement (Solver::Refine); off forgets the offsets
  bool front_cameras = false;        // LHSync QPro: the Quest Pro's front cameras' dots keep stations seen and held
  bool station_labels = false;       // LHSync QPro: the app labels the base stations in VR while no game runs
  std::string language;              // LHSync QPro: the app's language, "en" or "ko"; empty: the system's
};

// The settings as one JSON object with "version": the text of settings.json and of the status message's "settings".
std::string SettingsJson(const Settings &s);

// Reads <dir>/settings.json.
bool LoadSettings(const std::string &dir, Settings &out, EventSink *events);

// Writes <dir>/settings.json through settings.json.tmp. false when the write fails.
bool SaveSettings(const std::string &dir, const Settings &s, EventSink *events);

// Sets one key from a JSON value (the "set" command).
bool SetSetting(Settings &s, const std::string &key, const JVal &value, std::string *error);

}  // namespace lhsync
