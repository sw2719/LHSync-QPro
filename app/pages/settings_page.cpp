// Settings tab: toggles, the controller relay, the headset choice and the Room row.
#include "app/pages/page_util.h"

namespace lhsync {
namespace pages {

using namespace ui;
using namespace ui::theme;

namespace {

struct ToggleSpec {
  const char *key;    // settings.json key
  const char *label;  // strings code
  bool def;           // value when the status carries no settings
  bool steamvr_only;  // absent under the Monado host
  const char *description = nullptr;  // strings code; nullptr: none
};

const ToggleSpec kToggles[] = {
    {"enabled", "setting.enabled", true, false},
    {"level_with_imu", "setting.level_with_imu", true, false},
    {"hide_unplaced", "setting.hide_unplaced", true, true},
    {"record_sessions", "setting.record_sessions", false, false},
    {"show_window_on_start", "setting.show_window_on_start", true, true},
    {"check_updates", "setting.check_updates", true, false},
};

// LHSync QPro: its own settings, after upstream's rows
const ToggleSpec kQproToggles[] = {
    {"lock_alignment", "setting.lock_alignment", true, false, "setting.lock_alignment.description"},
    {"refine_stations", "setting.refine_stations", true, false, "setting.refine_stations.description"},
    {"front_cameras", "setting.front_cameras", false, false, "setting.front_cameras.description"},
    {"station_labels", "setting.station_labels", false, false, "setting.station_labels.description"},
};

}  // namespace

float BuildSettingsPage(PageContext &c) {
  const PageModel &m = c.m;
  const StatusModel &s = m.status;
  bool live = m.Live();
  bool monado = m.host == "monado";
  float y = kContentTop;

  auto toggle = [&](const ToggleSpec &t) {
    if (monado && t.steamvr_only) return;
    Rect box = RowBox(c, y);
    CardRow &row = c.scene.Add<CardRow>(Scene::Content, box, Str(t.label));
    if (t.description) row.description = Str(t.description);
    bool on = m.Setting(t.key, t.def);
    c.scene.Add<ToggleSwitch>(Scene::Content, c.measure, box.Right() - kRowRightPad, box.y + box.h / 2, on,
                              Str("toggle.on"), Str("toggle.off"),
                              std::string("cmd:set:") + t.key + ":" + (on ? "false" : "true"), live);
    y += kRowHeight + kRowGap;
  };
  for (const ToggleSpec &t : kToggles) toggle(t);

  // Controller relay: shown with a headset part that takes controllers, and while the setting is on.
  {
    bool on = m.Setting("controller_relay", false);
    bool offered = !s.relay_part.empty() && s.relay_part != "none";
    if (!monado && (on || offered)) {
      Rect box = RowBox(c, y);
      CardRow &r = c.scene.Add<CardRow>(Scene::Content, box, Str("setting.controller_relay"));
      if (on) {
        if (s.relay_part == "no_key") r.description = Str("setting.controller_relay.no_key");
        else if (s.relay_part == "refused") r.description = Str("setting.controller_relay.refused");
        else if (s.relay_part == "none") r.description = Str("setting.controller_relay.none");
        else if (!s.relay_error.empty())
          r.description = StrFill("setting.controller_relay.error", {{"text", s.relay_error}});
      }
      ToggleSwitch &t = c.scene.Add<ToggleSwitch>(
          Scene::Content, c.measure, box.Right() - kRowRightPad, box.y + box.h / 2, on, Str("toggle.on"),
          Str("toggle.off"), std::string("cmd:set:controller_relay:") + (on ? "false" : "true"), live);
      r.description_right =
          box.Right() - kRowRightPad - kToggleWidth - kToggleLabelGap - t.label_width - kRowControlGap;
      y += kRowHeight + kRowGap;
    }
  }

  // Headset choice.
  {
    const std::string &choice = s.headset_choice;
    std::string choice_model;
    for (const Candidate &cd : s.candidates)
      if (cd.id == choice) choice_model = cd.model;
    int n = 1 + (int)s.candidates.size();
    Expander &e = c.scene.Add<Expander>(Scene::Content, RowBox(c, y), Str("setting.headset"), n, c.ui.headset_open);
    e.action = "expand:headset";
    e.footer = kExpanderFooterHeight;
    e.value = choice.empty()         ? std::string(Str("setting.headset.auto"))
              : choice_model.empty() ? choice
                                     : StrFill("setting.headset.candidate", {{"model", choice_model}, {"id", choice}});
    if (e.open) {
      // Footer: the addresses the search asks directly (the setting `hosts`).
      {
        float top = e.FooterTop() + (kExpanderFooterHeight - kButtonHeight) / 2;
        c.scene.Add<Label>(Scene::Content, c.measure, e.box.x + kRowTextX, top + kButtonBaseline,
                           Str("setting.headset.address"), Type::Body, kText);
        std::string t = Str("button.save");
        float bw = ButtonWidth(c.measure, t);
        Rect b{e.box.Right() - kRowRightPad - bw, top, bw, kButtonHeight};
        Rect tb{b.x - kControlGap - kTextBoxWidth, top, kTextBoxWidth, kButtonHeight};
        auto it = c.ui.text.find("hosts");
        std::string text = it == c.ui.text.end() ? HostsText(m) : it->second;
        TextBox &box_w = c.scene.Add<TextBox>(Scene::Content, tb, "hosts", text,
                                              Str("setting.headset.address.placeholder"),
                                              c.ui.focus == "hosts" ? c.ui.caret : text.size(), "focus:hosts");
        box_w.has_focus = c.ui.focus == "hosts";
        box_w.enabled = live;
        c.scene.Add<Button>(Scene::Content, b, t, Button::OnCard, "hosts:save", live);
      }
      Rect r0{e.box.x, e.RowTop(0), e.box.w, kExpanderRowHeight};
      RadioRow &a = c.scene.Add<RadioRow>(Scene::Content, r0, Str("setting.headset.auto"), "", choice.empty(),
                                          "cmd:choose_headset:auto");
      a.enabled = live;
      for (size_t i = 0; i < s.candidates.size(); i++) {
        const Candidate &cd = s.candidates[i];
        Rect r{e.box.x, e.RowTop((int)i + 1), e.box.w, kExpanderRowHeight};
        RadioRow &rr = c.scene.Add<RadioRow>(
            Scene::Content, r, StrFill("setting.headset.candidate", {{"model", OrNone(cd.model)}, {"id", cd.id}}),
            cd.address, !choice.empty() && cd.id == choice, "cmd:choose_headset:" + cd.id);
        rr.enabled = live;
      }
    }
    y += e.TotalHeight() + kRowGap;
  }

  // Room.
  {
    Rect box = RowBox(c, y);
    c.scene.Add<CardRow>(Scene::Content, box, Str("setting.room"));
    std::string t = Str("button.reset_room");
    c.scene.Add<Button>(Scene::Content, ButtonBoxInRow(box.Right() - kRowRightPad, box.y, ButtonWidth(c.measure, t)), t,
                        Button::OnCard, "dialog:reset_room", live);
    y += kRowHeight + kRowGap;
  }

  // LHSync QPro: the alignment lock, the front cameras and the language
  for (const ToggleSpec &t : kQproToggles) toggle(t);
  // LHSync QPro: the language. Unset, the system's (Korean on a Korean system, else English); a pick is kept.
  {
    const std::string lang = LanguageOf(m);
    Expander &e = c.scene.Add<Expander>(Scene::Content, RowBox(c, y), Str("setting.language"), 2, c.ui.language_open);
    e.action = "expand:language";
    e.value = Str(lang == "ko" ? "setting.language.ko" : "setting.language.en");
    if (e.open) {
      const char *codes[] = {"en", "ko"};
      for (int i = 0; i < 2; i++) {
        Rect r{e.box.x, e.RowTop(i), e.box.w, kExpanderRowHeight};
        RadioRow &rr = c.scene.Add<RadioRow>(Scene::Content, r, Str(i ? "setting.language.ko" : "setting.language.en"), "",
                                             lang == codes[i], std::string("cmd:set:language:") + codes[i]);
        rr.enabled = live;
      }
    }
    y += e.TotalHeight();
  }
  return y;
}

}  // namespace pages
}  // namespace lhsync
