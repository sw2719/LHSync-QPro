// Dashboard overlay.
#include "app/overlay.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "app/overlay_surface.h"
#include "app/pages/page_app.h"
#include "app/service_host.h"
#include "third_party/openvr/headers/openvr.h"

namespace lhsync {
namespace overlay {

static_assert(kEvMouseMove == vr::VREvent_MouseMove, "VREvent_MouseMove");
static_assert(kEvMouseButtonDown == vr::VREvent_MouseButtonDown, "VREvent_MouseButtonDown");
static_assert(kEvMouseButtonUp == vr::VREvent_MouseButtonUp, "VREvent_MouseButtonUp");
static_assert(kEvFocusLeave == vr::VREvent_FocusLeave, "VREvent_FocusLeave");
static_assert(kEvScrollDiscrete == vr::VREvent_ScrollDiscrete, "VREvent_ScrollDiscrete");
static_assert(kEvScrollSmooth == vr::VREvent_ScrollSmooth, "VREvent_ScrollSmooth");
static_assert(kEvOverlayShown == vr::VREvent_OverlayShown, "VREvent_OverlayShown");
static_assert(kEvOverlayHidden == vr::VREvent_OverlayHidden, "VREvent_OverlayHidden");
static_assert(kEvQuit == vr::VREvent_Quit, "VREvent_Quit");

namespace {

double Now() {
  using namespace std::chrono;
  return duration<double>(steady_clock::now().time_since_epoch()).count();
}

}  // namespace

struct Overlay::Impl {
  bool up = false;
  double last_attempt = -1e9;
  // LHSync QPro: when SteamVR sent its quit (kQuitHoldS); < 0: none or the driver has stopped answering since
  double quit_t = -1;
  double last_draw = -1e9;
  double t0 = Now();
  bool dirty = true;
  bool visible = false;
  vr::VROverlayHandle_t main = vr::k_ulOverlayHandleInvalid;
  vr::VROverlayHandle_t thumb = vr::k_ulOverlayHandleInvalid;
  std::unique_ptr<PageSurface> surface;
  pages::PageApp app;
  // LHSync QPro: the room as last read, and the base station labels
  double last_room = -1e9;
  struct Label {
    vr::VROverlayHandle_t h = vr::k_ulOverlayHandleInvalid;
    std::unique_ptr<PageSurface> surface;
    std::string drawn;  // StationLabel::Key() of what it shows
    bool shown = false;
  };
  Label labels[kMaxLabels];

  bool Init() {
    vr::EVRInitError err = vr::VRInitError_None;
    vr::VR_Init(&err, vr::VRApplication_Overlay);
    if (err != vr::VRInitError_None) return false;
    if (vr::VROverlay()->CreateDashboardOverlay(kKey, kName, &main, &thumb) != vr::VROverlayError_None) {
      vr::VR_Shutdown();
      return false;
    }
    TextureSize ts = PageTextureSize();
    vr::VROverlay()->SetOverlayWidthInMeters(main, kWidthMeters);
    vr::VROverlay()->SetOverlayInputMethod(main, vr::VROverlayInputMethod_Mouse);
    vr::HmdVector2_t scale{(float)ts.width, (float)ts.height};
    vr::VROverlay()->SetOverlayMouseScale(main, &scale);
    vr::VROverlay()->SetOverlayFlag(main, vr::VROverlayFlags_SendVRDiscreteScrollEvents, true);
    std::vector<uint8_t> rgba;
    if (ThumbnailRgba(rgba)) vr::VROverlay()->SetOverlayRaw(thumb, rgba.data(), kThumbSize, kThumbSize, 4);
    surface = CreatePageSurface(ts);
    app.page_h = (float)ts.height;
    up = true;
    dirty = true;
    return true;
  }

  void Shutdown() {
    surface.reset();
    for (Label &l : labels) l = Label{};  // the overlays go with VR_Shutdown
    if (up) vr::VR_Shutdown();
    up = false;
    main = thumb = vr::k_ulOverlayHandleInvalid;
  }

  void Pump(ServiceHost &host) {
    vr::VREvent_t ev;
    while (vr::VRSystem()->PollNextEvent(&ev, sizeof ev))
      if (ev.eventType == vr::VREvent_Quit) {
        quit_t = Now();  // LHSync QPro
        vr::VRSystem()->AcknowledgeQuit_Exiting();
        Shutdown();
        return;
      }
    pages::PageModel &model = host.Model();
    ui::Canvas &measure = ui::MeasureCanvas();
    while (vr::VROverlay()->PollNextOverlayEvent(main, &ev, sizeof ev)) {
      Input in = MapEvent(ev.eventType, ev.data.mouse.x, ev.data.mouse.y, ev.data.scroll.ydelta, app.page_h);
      switch (in.kind) {
        case InputKind::Move: app.MouseMove(in.x, in.y); break;
        case InputKind::Down: app.MouseDown(model, measure, in.x, in.y); break;
        case InputKind::Up:
          for (const pages::Command &c : app.MouseUp(model, measure, in.x, in.y)) host.OnCommand(c);
          break;
        case InputKind::Scroll: app.Wheel(model, measure, in.notches); break;
        case InputKind::Leave: app.MouseLeave(); break;
        default: break;
      }
      if (in.kind != InputKind::None) dirty = true;
    }
    visible = vr::VROverlay()->IsOverlayVisible(main);
    host.OverlayShowingTab(app.ui.tab, visible);
    double now = Now();
    if (now - last_room >= kRoomReadS) {
      last_room = now;
      ReadRoom(model);
      UpdateLabels(model);
    }
  }

  // LHSync QPro: the head, the base stations and the play area in SteamVR's standing space (the floor at y = 0).
  static void Pose(const vr::HmdMatrix34_t &m, pages::RoomPose &p) {
    for (int i = 0; i < 3; i++) {
      p.p[i] = m.m[i][3];
      for (int j = 0; j < 3; j++) p.r[i * 3 + j] = m.m[i][j];
    }
  }

  void ReadRoom(pages::PageModel &model) {
    pages::RoomModel r;
    r.vr = true;
    vr::TrackedDevicePose_t pose[vr::k_unMaxTrackedDeviceCount];
    vr::VRSystem()->GetDeviceToAbsoluteTrackingPose(vr::TrackingUniverseStanding, 0, pose, vr::k_unMaxTrackedDeviceCount);
    if (pose[vr::k_unTrackedDeviceIndex_Hmd].bPoseIsValid) {
      r.head_ok = true;
      Pose(pose[vr::k_unTrackedDeviceIndex_Hmd].mDeviceToAbsoluteTracking, r.head);
    }
    for (uint32_t d = 1; d < vr::k_unMaxTrackedDeviceCount; d++) {
      if (vr::VRSystem()->GetTrackedDeviceClass(d) != vr::TrackedDeviceClass_TrackingReference || !pose[d].bPoseIsValid)
        continue;
      char serial[64] = "";
      vr::VRSystem()->GetStringTrackedDeviceProperty(d, vr::Prop_SerialNumber_String, serial, sizeof serial);
      pages::RoomStation s;
      s.serial = serial;
      Pose(pose[d].mDeviceToAbsoluteTracking, s.pose);
      r.stations.push_back(s);
    }
    {  // LHSync QPro: raw tracking space to standing space, for the engine's lights
      vr::HmdMatrix34_t m = vr::VRSystem()->GetRawZeroPoseToStandingAbsoluteTrackingPose();
      r.raw_ok = true;
      for (int i = 0; i < 3; i++)
        for (int j = 0; j < 4; j++) r.raw[i * 4 + j] = m.m[i][j];
    }
    vr::HmdQuad_t q;
    if (vr::VRChaperone() && vr::VRChaperone()->GetPlayAreaRect(&q)) {
      r.play_ok = true;
      for (int k = 0; k < 4; k++)
        for (int i = 0; i < 3; i++) r.play[k][i] = q.vCorners[k].v[i];
    }
    model.room = r;
  }

  void HideLabels(int from = 0) {
    for (int i = from; i < kMaxLabels; i++)
      if (labels[i].shown) {
        vr::VROverlay()->HideOverlay(labels[i].h);
        labels[i].shown = false;
      }
  }

  // LHSync QPro: while no game runs SteamVR shows its base stations; a label floats above each one, turned about the
  // vertical to face the head (the setting station_labels).
  void UpdateLabels(const pages::PageModel &model) {
    vr::IVRApplications *apps = vr::VRApplications();
    if (!model.Setting("station_labels", false) || !apps || apps->GetCurrentSceneProcessId() != 0 ||
        !model.room.head_ok) {
      HideLabels();
      return;
    }
    const float *hp = model.room.head.p;
    int n = 0;
    for (const pages::RoomStation &st : model.room.stations) {
      if (n >= kMaxLabels) break;
      Label &l = labels[n];
      if (l.h == vr::k_ulOverlayHandleInvalid) {
        char key[64];
        std::snprintf(key, sizeof key, "lhsync.label.%d", n);
        if (vr::VROverlay()->CreateOverlay(key, "LHSync base station", &l.h) != vr::VROverlayError_None) {
          l.h = vr::k_ulOverlayHandleInvalid;
          break;
        }
        vr::VROverlay()->SetOverlayWidthInMeters(l.h, kLabelWidthMeters);
#ifdef _WIN32
        vr::VROverlay()->SetOverlayFlag(l.h, vr::VROverlayFlags_IsPremultiplied, true);  // Direct2D's alpha
#endif
        l.surface = CreatePageSurface(TextureSize{(int)(2 * pages::kLabelWidth), (int)(2 * pages::kLabelHeight)}, 2.0f);
      }
      n++;
      pages::StationLabel text = pages::StationLabelOf(model, st.serial);
      std::string key = text.Key();
      if (l.surface && key != l.drawn &&
          l.surface->Present(l.h, [&](ui::Canvas &cv) {
            cv.Clear(ui::Rgb(0, 0));
            pages::DrawStationLabel(cv, text);
          }))
        l.drawn = key;
      float p[3] = {st.pose.p[0], st.pose.p[1] + kLabelAboveMeters, st.pose.p[2]};
      float zx = hp[0] - p[0], zz = hp[2] - p[2], zl = std::hypot(zx, zz);
      if (zl > 1e-3f) zx /= zl, zz /= zl;
      else zx = 0, zz = 1;
      // x = up × z, y up, z towards the head
      vr::HmdMatrix34_t t = {{{zz, 0, zx, p[0]}, {0, 1, 0, p[1]}, {-zx, 0, zz, p[2]}}};
      vr::VROverlay()->SetOverlayTransformAbsolute(l.h, vr::TrackingUniverseStanding, &t);
      if (!l.shown) {
        vr::VROverlay()->ShowOverlay(l.h);
        l.shown = true;
      }
    }
    HideLabels(n);
  }

  void Draw(ServiceHost &host) {
    double now = Now();
    pages::PageModel &model = host.Model();
    if (app.Animated(model, ui::MeasureCanvas())) dirty = true;
    if (!DrawDue(now, last_draw, visible, dirty) || !surface) return;
    if (!surface->Present(main, [&](ui::Canvas &cv) { app.Draw(cv, model, now - t0); })) return;
    last_draw = now;
    dirty = false;
  }
};

Overlay::Overlay() : impl_(std::make_unique<Impl>()) {}
Overlay::~Overlay() { Shutdown(); }

void Overlay::Tick(ServiceHost &host, bool allowed) {
  Impl &d = *impl_;
  if (!d.up) host.Model().room = pages::RoomModel{};  // LHSync QPro: no SteamVR, no room
  if (!allowed) {
    if (d.up) d.Shutdown();
    return;
  }
  const bool live = host.Model().Live();  // LHSync QPro: the driver answers now (allowed: a status came once)
  if (!live) d.quit_t = -1;               // it stopped answering: a SteamVR started later is a new one
  if (!d.up) {
    double now = Now();
    if (!live) return;
    // LHSync QPro: an overlay app's VR_Init starts SteamVR when none runs. After SteamVR's quit, while its driver still
    // answered, the retries brought vrmonitor back ("A key component of SteamVR isn't working properly (309)"): none
    // until the driver stops answering, or kQuitHoldS. (A background-app check first made SteamVR file LHSync as a
    // background app for the session: its dashboard entry was gone.)
    if (d.quit_t >= 0 && now - d.quit_t < kQuitHoldS) return;
    if (!InitDue(now, d.last_attempt)) return;
    d.last_attempt = now;
    if (!d.Init()) return;
  }
  d.Pump(host);
  if (d.up) d.Draw(host);
}

void Overlay::Shutdown() { impl_->Shutdown(); }

bool Overlay::connected() const { return impl_->up; }

}  // namespace overlay
}  // namespace lhsync
