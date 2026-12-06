// QuestLHSync.exe: the SteamVR dashboard page. Started by the driver each session, exits with SteamVR.
// Reads the driver's status from the shared memory (qlhs_status.h), draws it with GDI at 2x and downsamples
// (anti-aliased shapes and text), and sends the buttons back as commands. A sidebar switches between three pages:
// Status, Log (questlhsync.log, read from disk) and Settings (SteamVR's settings, read by the driver when it starts).
//   QuestLHSync.exe --preview out.png [locked|acquiring|still|frozen|searching|nohmd] [status|log|settings]
//     renders a sample page, no VR
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <shellapi.h>
#include <tlhelp32.h>
#undef small  // rpcndr.h (via d3d11.h): "#define small char"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include <string>
#include <vector>

#include <openvr.h>

#include "../common/qlhs_status.h"
#include "../common/fonts.h"

static const int W = 1280, H = 800, SS = 2;  // page size, supersampling
static const int X0 = 264, XR = W - 40, CW = XR - X0;  // the content area right of the sidebar

// ---------------------------------------------------------------- canvas
struct Canvas {
  int w, h;
  HDC dc;
  HBITMAP bmp;
  uint32_t *px;
  Canvas(int w_, int h_) : w(w_), h(h_) {
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    dc = CreateCompatibleDC(nullptr);
    bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&px, nullptr, 0);
    SelectObject(dc, bmp);
    SetBkMode(dc, TRANSPARENT);
  }
  ~Canvas() { DeleteDC(dc); DeleteObject(bmp); }
};

static COLORREF C(uint32_t rgb) { return RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255); }

namespace col {
const uint32_t bg = 0x14161b, card = 0x1d2027, card2 = 0x252932, line = 0x30343e, text = 0xeceef2, dim = 0x9aa1ad,
               faint = 0x6b7280, green = 0x3ccf6e, amber = 0xffb224, red = 0xff5f57, blue = 0x5b8cff, grey = 0x8e93a0,
               side = 0x191b21, hover = 0x22262e;
}

struct Font {
  HFONT f;
  Font(int px, int weight, const wchar_t *face = QLHS_FACE) {
    f = CreateFontW(-px * SS, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                    ANTIALIASED_QUALITY, DEFAULT_PITCH, face);
  }
  ~Font() { DeleteObject(f); }
};

struct Painter {
  Canvas &c;
  explicit Painter(Canvas &cv) : c(cv) {}
  void Rect(int x, int y, int w, int h, uint32_t color, int r = 0) {
    HBRUSH b = CreateSolidBrush(C(color));
    HPEN p = CreatePen(PS_SOLID, 1, C(color));
    HGDIOBJ ob = SelectObject(c.dc, b), op = SelectObject(c.dc, p);
    if (r) RoundRect(c.dc, x * SS, y * SS, (x + w) * SS, (y + h) * SS, r * 2 * SS, r * 2 * SS);
    else Rectangle(c.dc, x * SS, y * SS, (x + w) * SS, (y + h) * SS);
    SelectObject(c.dc, ob); SelectObject(c.dc, op);
    DeleteObject(b); DeleteObject(p);
  }
  void Outline(int x, int y, int w, int h, uint32_t color, int r, int width = 1) {
    HPEN p = CreatePen(PS_SOLID, width * SS, C(color));
    HGDIOBJ ob = SelectObject(c.dc, GetStockObject(NULL_BRUSH)), op = SelectObject(c.dc, p);
    RoundRect(c.dc, x * SS, y * SS, (x + w) * SS, (y + h) * SS, r * 2 * SS, r * 2 * SS);
    SelectObject(c.dc, ob); SelectObject(c.dc, op);
    DeleteObject(p);
  }
  void Dot(int cx, int cy, int r, uint32_t color) { Rect(cx - r, cy - r, 2 * r, 2 * r, color, r); }
  int Width(const std::wstring &s, const Font &f) {
    HGDIOBJ of = SelectObject(c.dc, f.f);
    SIZE sz;
    GetTextExtentPoint32W(c.dc, s.c_str(), (int)s.size(), &sz);
    SelectObject(c.dc, of);
    return sz.cx / SS;
  }
  // text; align 0 left, 1 center, 2 right (x is the anchor). returns the width
  int Text(int x, int y, const std::wstring &s, const Font &f, uint32_t color, int align = 0, int maxw = 0) {
    HGDIOBJ of = SelectObject(c.dc, f.f);
    SetTextColor(c.dc, C(color));
    SIZE sz;
    std::wstring t = s;
    GetTextExtentPoint32W(c.dc, t.c_str(), (int)t.size(), &sz);
    if (maxw > 0)
      while (sz.cx > maxw * SS && t.size() > 2) {
        t = t.substr(0, t.size() - 2) + L"…";
        GetTextExtentPoint32W(c.dc, t.c_str(), (int)t.size(), &sz);
      }
    int px = x * SS - (align == 1 ? sz.cx / 2 : align == 2 ? sz.cx : 0);
    TextOutW(c.dc, px, y * SS, t.c_str(), (int)t.size());
    SelectObject(c.dc, of);
    return sz.cx / SS;
  }
};

static std::wstring Wide(const char *s) {
  int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
  std::wstring w(n ? n - 1 : 0, L'\0');
  if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
  return w;
}

static std::string Narrow(const std::wstring &w) {
  int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
  std::string s(n ? n - 1 : 0, '\0');
  if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
  return s;
}

static std::wstring F(const wchar_t *fmt, ...) {
  wchar_t b[512];
  va_list ap;
  va_start(ap, fmt);
  _vsnwprintf_s(b, _countof(b), _TRUNCATE, fmt, ap);
  va_end(ap);
  return b;
}

static std::wstring Ago(double s) {
  if (s < 0) return L"not yet";
  if (s < 1.5) return L"now";
  if (s < 90) return F(L"%.0f s ago", s);
  if (s < 5400) return F(L"%.0f min ago", s / 60);
  return F(L"%.1f h ago", s / 3600);
}

static std::wstring Dur(double s) {
  if (s < 90) return F(L"%.0f s", s);
  if (s < 5400) return F(L"%.0f min", s / 60);
  return F(L"%.1f h", s / 3600);
}

// ---------------------------------------------------------------- log: questlhsync.log, read from disk
// The status block carries only the last 8 lines; the page reads the file itself (the driver flushes every line).
struct LogFile {
  std::wstring path;
  bool all = false;  // the whole file, else this session: from the last "driver starting"
  int scroll = 0;    // lines up from the newest
  bool follow = true;  // auto-scroll: new lines come into view; off, the view stays on the lines it shows
  std::vector<std::string> lines;
  ULONGLONG size = ~0ull;
  FILETIME mt{};
  bool loaded_all = false;

  // reads the file again if it changed; returns how many lines it grew by (0 if it was replaced)
  int Refresh() {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
      lines.clear();
      size = 0;
      return 0;
    }
    LARGE_INTEGER sz{};
    FILETIME m{};
    GetFileSizeEx(f, &sz);
    GetFileTime(f, nullptr, nullptr, &m);
    if ((ULONGLONG)sz.QuadPart == size && !CompareFileTime(&m, &mt) && loaded_all == all) {
      CloseHandle(f);
      return 0;
    }
    bool grew = (ULONGLONG)sz.QuadPart > size && loaded_all == all;
    size_t before = lines.size();
    size = (ULONGLONG)sz.QuadPart;
    mt = m;
    loaded_all = all;
    const LONGLONG cap = 4 << 20;  // the driver starts a new file past 2 MB; this is only a guard
    LONGLONG off = sz.QuadPart > cap ? sz.QuadPart - cap : 0;
    std::string buf((size_t)(sz.QuadPart - off), '\0');
    LARGE_INTEGER o;
    o.QuadPart = off;
    SetFilePointerEx(f, o, nullptr, FILE_BEGIN);
    DWORD got = 0;
    if (!buf.empty()) ReadFile(f, buf.data(), (DWORD)buf.size(), &got, nullptr);
    buf.resize(got);
    CloseHandle(f);
    lines.clear();
    size_t s = 0;
    if (off) s = buf.find('\n') == std::string::npos ? buf.size() : buf.find('\n') + 1;  // a cut line
    while (s < buf.size()) {
      size_t e = buf.find('\n', s);
      if (e == std::string::npos) e = buf.size();
      std::string l = buf.substr(s, e - s);
      if (!l.empty() && l.back() == '\r') l.pop_back();
      lines.push_back(l);
      s = e + 1;
    }
    if (!all)
      for (size_t i = lines.size(); i-- > 0;)
        if (lines[i].find(" driver starting") != std::string::npos) {
          lines.erase(lines.begin(), lines.begin() + i);
          break;
        }
    if (lines.size() > 5000) lines.erase(lines.begin(), lines.end() - 5000);
    return grew && lines.size() > before ? (int)(lines.size() - before) : 0;
  }
};

// ---------------------------------------------------------------- settings: SteamVR's, section driver_questlhsync
// Written through the SteamVR API (vrserver keeps steamvr.vrsettings, and would overwrite an edit of the file). The
// driver reads them when SteamVR starts, so a change applies then; "start" is what they were when this page first
// read them, i.e. what the driver runs with.
static const char *kSection = "driver_questlhsync";

struct BoolSetting {
  const char *key;
  bool def;
  const wchar_t *name, *desc;
  bool val, start;
};

struct Settings {
  bool loaded = false;
  static const int N = 5;
  BoolSetting b[N] = {
      {"record", false, L"Record every session",
       L"Save each session to the recordings folder. (about 1.2 MB a minute)", false, false},
      {"steadyStations", true, L"Steady base stations",
       L"Keep base stations at their averaged place, so one bad SteamVR reading doesn't move them.", true, true},
      {"gravity", true, L"Level with the trackers' accelerometers",
       L"Level the room using trackers' and controllers' accelerometers. Only used with two base stations.", true, true},
      {"anyHmd", false, L"Any headset",
       L"Run with unsupported headset (Supported: Quest Pro, Quest 3/3S, Steam Frame)", false, false},
      {"frontCameras", false, L"Front cameras",
       L"Quest Pro: also look for base stations with the front cameras, which see the ones ahead of you.", false, false},
  };
  std::string host, host_start;

  void Read() {
    auto *s = vr::VRSettings();
    if (!s) return;
    for (auto &x : b) {
      vr::EVRSettingsError e = vr::VRSettingsError_None;
      bool v = s->GetBool(kSection, x.key, &e);
      x.val = e == vr::VRSettingsError_None ? v : x.def;
    }
    char h[512] = "";
    vr::EVRSettingsError e = vr::VRSettingsError_None;
    s->GetString(kSection, "host", h, sizeof h, &e);
    host = e == vr::VRSettingsError_None ? h : "";
  }
  void Load() {
    Read();
    for (auto &x : b) x.start = x.val;
    host_start = host;
    loaded = true;
  }
  // a value equal to the default leaves the key out, as the file had it before
  void Toggle(int i) {
    auto *s = vr::VRSettings();
    if (!s || i < 0 || i >= N) return;
    vr::EVRSettingsError e;
    bool v = !b[i].val;
    if (v == b[i].def) s->RemoveKeyInSection(kSection, b[i].key, &e);
    else s->SetBool(kSection, b[i].key, v, &e);
    Read();
  }
  void SetHost(std::string h) {
    auto *s = vr::VRSettings();
    if (!s) return;
    while (!h.empty() && (h.back() == ' ' || h.back() == ',')) h.pop_back();
    while (!h.empty() && (h.front() == ' ' || h.front() == ',')) h.erase(h.begin());
    vr::EVRSettingsError e;
    if (h.empty()) s->RemoveKeyInSection(kSection, "host", &e);
    else s->SetString(kSection, "host", h.c_str(), &e);
    Read();
  }
  bool Changed() const {
    for (auto &x : b)
      if (x.val != x.start) return true;
    return host != host_start;
  }
};

// ---------------------------------------------------------------- page
enum View { kStatus, kLog, kSettings };
enum Act { kCmd, kNav, kToggle, kEditHost, kSaveHost, kCancelHost, kLogScope, kLogFollow };

struct Button { int x, y, w, h, act, arg; };

struct Page {
  std::vector<Button> buttons;
  int hover = -1;
  int view = kStatus;
  bool editing = false;  // the headset address, typed in the desktop window
  std::wstring edit;
  int log_top = 0, log_bottom = 0, log_lh = 1;  // the log's card (page y) and line height: dragging there scrolls it
  int log_n = 0, log_rows = 1;                   // its lines, and those on screen
  int bar_ty = 0, bar_th = 0, bar_y = 0, bar_h = 0;  // its scrollbar's track and thumb (page y); bar_h 0: none
};

static LogFile g_log;
// dragging the log (a controller's pointer in the dashboard, or the mouse): bar, its scrollbar's thumb (grab: where on
// the thumb it was taken); else its lines
static struct { bool on = false, bar = false; float y0 = 0, grab = 0; int s0 = 0; } g_drag;
static Settings g_set;
static bool g_vr_up = false;  // the dashboard page is up: SteamVR's settings and keyboard are there

static void StateText(const QlhsStatus &s, bool stale, std::wstring &title, std::wstring &sub, uint32_t &color) {
  if (stale) { title = L"Driver not running"; sub = L"The LHSync driver isn't updating. Restart SteamVR."; color = col::red; return; }
  switch (s.state) {
    case QLHS_NO_HMD:
      title = s.hmd[0] ? L"Headset not supported" : L"Waiting for a headset";
      sub = s.hmd[0] ? L"SteamVR's headset isn't a Quest Pro, 3, 3S or Steam Frame. Lighthouse devices are left as they are."
                     : L"Start your streaming app (Steam Link, Link, Air Link, Virtual Desktop, ALVR, ...).";
      color = col::grey;
      break;
    case QLHS_SEARCHING:
      title = L"Looking for the headset";
      sub = L"No headset with the LHSync module found. Is it awake and on the same network as this PC?";
      color = col::amber;
      break;
    case QLHS_CONNECTING: title = L"Connecting"; sub = L"Found the headset, opening the camera stream."; color = col::amber; break;
    case QLHS_NO_CAMERAS:
      title = L"No camera frames";
      sub = L"Connected, but the tracking cameras send nothing. Put the headset on or wake it.";
      color = col::red;
      break;
    case QLHS_NO_STATIONS:
      title = L"Waiting for base stations";
      sub = L"SteamVR shows base stations only while a lighthouse device (tracker, controller) is on. Turn one on.";
      color = col::amber;
      break;
    case QLHS_ACQUIRING:
      title = L"Finding the base stations";
      sub = s.head_still == 2 ? L"SteamVR isn't getting the headset's motion. Is your streaming app showing SteamVR in the headset?"
            : s.head_still   ? L"The headset is sitting still. Put it on and look around the room."
                             : L"Look around the room so the cameras catch the base stations' flashes.";
      color = col::amber;
      break;
    case QLHS_LOCKED:
      title = s.paused ? L"Locked, corrections paused" : L"Locked";
      sub = s.paused ? L"Lighthouse devices keep the last alignment until you resume."
                     : L"Lighthouse devices are aligned to the headset's tracking.";
      color = s.paused ? col::amber : col::green;
      break;
    default: title = L"Starting"; sub = L""; color = col::grey;
  }
}

// one frame's drawing: the fonts, and the clickable areas as they're drawn (hover is by their order last frame)
struct Ui {
  Canvas &cv;
  Painter p;
  Page &pg;
  Font h1{40, FW_SEMIBOLD, QLHS_FACE_SEMIBOLD}, title{32, FW_SEMIBOLD, QLHS_FACE_SEMIBOLD},
      h2{22, FW_SEMIBOLD, QLHS_FACE_SEMIBOLD}, body{21, FW_NORMAL}, sub{18, FW_NORMAL}, small{17, FW_NORMAL},
      label{16, FW_SEMIBOLD, QLHS_FACE_SEMIBOLD}, big{28, FW_SEMIBOLD, QLHS_FACE_SEMIBOLD},
      mono{16, FW_NORMAL, L"Cascadia Mono"};
  Ui(Canvas &c, Page &g) : cv(c), p(c), pg(g) {}

  bool Add(int x, int y, int w, int h, int act, int arg) {  // returns whether the pointer is on it
    bool hov = pg.hover == (int)pg.buttons.size();
    pg.buttons.push_back({x, y, w, h, act, arg});
    return hov;
  }
  void Btn(int x, int y, int w, int h, int act, int arg, const std::wstring &text, bool primary = false,
           bool record_dot = false) {
    bool hov = Add(x, y, w, h, act, arg);
    p.Rect(x, y, w, h, primary ? col::blue : hov ? col::line : col::card2, 10);
    if (record_dot) p.Dot(x + 26, y + h / 2, 6, col::red);
    p.Text(x + w / 2 + (record_dot ? 10 : 0), y + (h - 24) / 2, text, h2, col::text, 1);
  }
  void Heading(const wchar_t *t) { p.Text(X0, 30, t, title, col::text); }

  void Sidebar(uint32_t sc) {
    p.Rect(0, 0, X0 - 32, H, col::side);
    p.Text(28, 30, L"LHSync", h1, col::text);  // "LHSync QPro" in one line is wider than the sidebar
    p.Text(28, 72, L"QPro", h1, col::blue);
    p.Text(30, 128, L"fork by sw2719,", small, col::faint);
    p.Text(30, 150, L"based on QuestLHSync", small, col::faint);
    const wchar_t *names[] = {L"Status", L"Log", L"Settings"};
    for (int i = 0; i < 3; i++) {
      int x = 16, y = 200 + i * 60, w = X0 - 32 - 32, h = 50;
      bool hov = Add(x, y, w, h, kNav, i), on = pg.view == i;
      if (on || hov) p.Rect(x, y, w, h, on ? col::card2 : col::hover, 10);
      if (on) p.Rect(x, y + 13, 4, h - 26, col::blue, 2);
      p.Text(x + 24, y + 12, names[i], h2, on ? col::text : col::dim);
      if (i == kStatus) p.Dot(x + w - 22, y + h / 2, 6, sc);
      if (i == kSettings && g_set.loaded && g_set.Changed()) p.Dot(x + w - 22, y + h / 2, 6, col::amber);
    }
    p.Text(30, H - 46, L"v" + Wide(QLHS_RELEASE), small, col::faint);
  }

  void StatusPage(const QlhsStatus &s, const std::wstring &title_s, const std::wstring &sub_s, uint32_t sc) {
    // status line
    p.Rect(X0, 36, CW, 96, col::card, 14);
    p.Rect(X0, 36, 6, 96, sc, 3);
    p.Text(X0 + 28, 50, title_s, big, col::text, 0, CW - 56);
    p.Text(X0 + 28, 92, sub_s, sub, col::dim, 0, CW - 56);

    // headset and alignment cards
    int top = 152, ch = 300, gap = 20, cw = (CW - gap) / 2;
    int x1 = X0, x3 = X0 + cw + gap;
    for (int x : {x1, x3}) p.Rect(x, top, cw, ch, col::card, 14);
    auto row = [&](int x, int y, const wchar_t *k, const std::wstring &v, uint32_t vc = col::text) {
      p.Text(x + 22, y, k, small, col::dim);
      p.Text(x + cw - 22, y, v, small, vc, 2, cw - 170);
    };

    p.Text(x1 + 22, top + 18, L"HEADSET", label, col::faint);
    p.Text(x1 + 22, top + 44, s.headset[0] ? Wide(s.headset) : L"—", big, col::text, 0, cw - 44);
    row(x1, top + 100, L"Address", s.headset_addr[0] ? Wide(s.headset_addr) : L"—");
    row(x1, top + 134, L"Cameras", s.cam_fps > 0.5 ? F(L"%.0f frames/s", s.cam_fps) : L"—",
        s.cam_fps > 0.5 || s.state < QLHS_NO_CAMERAS ? col::text : col::red);
    row(x1, top + 168, L"Round trip", s.rtt_ms > 0 ? F(L"%.1f ms", s.rtt_ms) : L"—");
    row(x1, top + 202, L"Streamer", s.hmd_system[0] ? Wide(s.hmd_system) : L"—");
    row(x1, top + 236, L"Pose timing",
        s.headset_addr[0] ? F(L"%.1f ms %s", s.expo_ms, s.expo_learned ? L"(learned)" : L"(learning)") : L"—",
        s.expo_learned || !s.headset_addr[0] ? col::text : col::amber);
    row(x1, top + 270, L"Bright spots", s.cam_fps > 0.5 ? F(L"%.0f/s, %.0f/s used", s.spot_rate, s.sight_rate) : L"—",
        s.state == QLHS_ACQUIRING && s.sight_rate < 0.5 ? col::amber : col::text);

    bool has = s.locked || s.nfit > 0 || s.yaw_deg != 0;  // an alignment: sightings belong to a station
    p.Text(x3 + 22, top + 18, L"ALIGNMENT", label, col::faint);
    p.Text(x3 + 22, top + 44, has ? F(L"%.2f°", s.med_deg >= 0 ? s.med_deg : 0.0) : L"—", big,
           s.med_deg >= 0 && s.med_deg < 0.3 ? col::green : col::text);
    if (has) p.Text(x3 + 22 + 110, top + 56, L"median sighting error", small, col::dim);
    row(x3, top + 100, L"Yaw", has ? F(L"%+.2f°", s.yaw_deg) : L"—");
    row(x3, top + 134, L"Offset", has ? F(L"%.2f, %.2f, %.2f m", s.t[0], s.t[1], s.t[2]) : L"—");
    row(x3, top + 168, L"Sightings used", has ? F(L"%d", s.nfit) : L"—");
    row(x3, top + 202, L"Since acquired", s.locked_for >= 0 ? Dur(s.locked_for) : L"—");
    row(x3, top + 236, L"Settling", s.lag_cm > 0.05 ? F(L"%.1f cm to go", s.lag_cm) : has ? L"done" : L"—");

    // base stations: a row of cards, one per station (at least three slots wide, so the cards keep their size)
    int t2 = top + ch + 20;
    p.Text(X0 + 4, t2, L"BASE STATIONS", label, col::faint);
    int ct = t2 + 26;
    if (s.nst == 0) {
      p.Rect(X0, ct, CW, 110, col::card, 14);
      p.Text(X0 + 22, ct + 22, L"None in SteamVR yet", body, col::dim);
      p.Text(X0 + 22, ct + 56, L"They show up while a tracker or controller is switched on.", small, col::faint);
    }
    int n = std::min(s.nst, 4), slots = std::max(n, 3), sgap = 16, scw = (CW - (slots - 1) * sgap) / slots;
    for (int i = 0; i < n; i++) {
      const QlhsStation &st = s.st[i];
      int x = X0 + i * (scw + sgap);
      p.Rect(x, ct, scw, 160, col::card, 14);
      bool fresh = st.last_seen >= 0 && st.last_seen < 15;
      p.Dot(x + 28, ct + 32, 6, fresh ? col::green : st.last_seen >= 0 ? col::amber : col::faint);
      std::wstring role = st.anchor ? L"anchor" : st.measured ? L"measured" : L"";
      int rw = role.empty() ? 0 : p.Text(x + scw - 22, ct + 21, role, small, col::blue, 2) + 10;
      p.Text(x + 44, ct + 18, Wide(st.serial), body, col::text, 0, scw - 66 - rw);
      auto kv = [&](int y, const wchar_t *k, const std::wstring &v, uint32_t vc) {
        p.Text(x + 22, y, k, small, col::dim);
        p.Text(x + scw - 22, y, v, small, vc, 2, scw - 130);
      };
      kv(ct + 62, L"Seen", Ago(st.last_seen), st.last_seen >= 0 ? col::text : col::dim);
      kv(ct + 92, L"Sightings", has ? F(L"%d", st.support) : L"—", has ? col::text : col::dim);
      kv(ct + 122, L"Distance", st.dist > 0 ? F(L"%.1f m", st.dist) : L"—", st.dist > 0 ? col::text : col::dim);
    }

    // buttons
    int by = H - 40 - 46, bh = 46;
    Btn(X0, by, 240, bh, kCmd, s.paused ? QLHS_CMD_RESUME : QLHS_CMD_PAUSE,
        s.paused ? L"Resume corrections" : L"Pause corrections", s.paused != 0);
    Btn(X0 + 256, by, 210, bh, kCmd, s.recording ? QLHS_CMD_RECORD_OFF : QLHS_CMD_RECORD_ON,
        s.recording ? L"Stop recording" : L"Record session", false, s.recording != 0);
    Btn(X0 + 482, by, 240, bh, kCmd, QLHS_CMD_RECALIBRATE, L"Force recalibrate");
  }

  void LogPage() {
    Heading(L"Log");
    Btn(XR - 130, 36, 130, 42, kLogScope, 1, L"Whole file", g_log.all);
    Btn(XR - 130 - 8 - 150, 36, 150, 42, kLogScope, 0, L"This session", !g_log.all);

    int top = 100, ch = H - 40 - 46 - 20 - top, pad = 22, lh = 22;
    p.Rect(X0, top, CW, ch, col::card, 14);
    double cwid = std::max(1, p.Width(std::wstring(100, L'0'), mono)) / 100.0;  // a monospace font's advance
    int ncol = (int)((CW - 2 * pad - 24) / cwid);
    struct VLine { std::wstring pre, text; uint32_t color; size_t indent; };
    std::vector<VLine> v;
    for (const std::string &l : g_log.lines) {
      std::wstring w = Wide(l.c_str()), pre, msg = w;
      if (w.size() >= 20 && w[4] == L'-' && w[7] == L'-' && w[10] == L' ' && w[13] == L':' && w[16] == L':' &&
          w[19] == L' ') {
        pre = g_log.all ? w.substr(5, 14) : w.substr(11, 8);  // "MM-DD HH:MM:SS" or "HH:MM:SS"
        msg = w.substr(20);
      }
      uint32_t c = msg.find(L" driver starting") != std::wstring::npos ? col::blue : col::text;
      size_t indent = pre.empty() ? 0 : pre.size() + 2;
      size_t avail = (size_t)std::max(20, ncol - (int)indent);
      bool first = true;
      for (;;) {
        if (msg.size() <= avail) { v.push_back({first ? pre : L"", msg, c, indent}); break; }
        size_t cut = msg.rfind(L' ', avail);
        if (cut == std::wstring::npos || cut < avail / 2) cut = avail;
        v.push_back({first ? pre : L"", msg.substr(0, cut), c, indent});
        msg = msg.substr(cut);
        while (!msg.empty() && msg[0] == L' ') msg.erase(0, 1);
        first = false;
        if (msg.empty()) break;
      }
    }
    int rows = std::max(1, (ch - 2 * pad + 4) / lh), n = (int)v.size();
    pg.log_top = top;
    pg.log_bottom = top + ch;
    pg.log_lh = lh;
    pg.log_n = n;
    pg.log_rows = rows;
    pg.bar_h = 0;
    g_log.scroll = std::max(0, std::min(g_log.scroll, n - rows));
    int first = std::max(0, n - rows - g_log.scroll);
    if (!n) p.Text(X0 + pad, top + pad, L"No log yet", mono, col::dim);
    for (int i = 0; i < rows && first + i < n; i++) {
      const VLine &l = v[first + i];
      int y = top + pad + i * lh;
      if (!l.pre.empty()) p.Text(X0 + pad, y, l.pre, mono, col::faint);
      p.Text(X0 + pad + (int)std::lround(l.indent * cwid), y, l.text, mono, l.color);
    }
    if (n > rows) {  // scrollbar
      int tx = XR - 16, ty = top + 14, th = ch - 28;
      int bh = std::max(30, th * rows / n), byy = ty + (th - bh) * first / std::max(1, n - rows);
      p.Rect(tx, ty, 6, th, col::card2, 3);
      p.Rect(tx, byy, 6, bh, g_drag.on && g_drag.bar ? col::dim : col::faint, 3);
      pg.bar_ty = ty, pg.bar_th = th, pg.bar_y = byy, pg.bar_h = bh;
    }

    int by = H - 40 - 46;
    Btn(X0, by, 170, 46, kLogFollow, 0, L"Auto-scroll", g_log.follow);
    if (n) p.Text(XR, by + 13, F(L"line %d–%d of %d", first + 1, std::min(n, first + rows), n), small, col::faint, 2);
  }

  void Toggle(int x, int y, bool on) {
    p.Rect(x, y, 56, 30, on ? col::blue : col::line, 15);
    p.Dot(on ? x + 41 : x + 15, y + 15, 11, col::text);
  }

  void SettingsPage() {
    Heading(L"Settings");
    if (!g_set.loaded) {
      p.Rect(X0, 100, CW, 96, col::card, 14);
      p.Text(X0 + 24, 118, L"Not available yet", h2, col::text);
      p.Text(X0 + 24, 152, L"Settings can be changed once a headset is connected.", small, col::dim);
      return;
    }
    auto pending = [&](int x, int y, bool changed) {  // after the setting's name
      if (changed) p.Text(x, y, L"applies next start", small, col::amber);
    };
    auto boolrow = [&](int i, int y) {
      const BoolSetting &b = g_set.b[i];
      bool hov = Add(X0, y, CW, 78, kToggle, i);
      p.Rect(X0, y, CW, 78, hov ? col::hover : col::card, 12);
      int nw = p.Text(X0 + 24, y + 14, b.name, h2, col::text);
      pending(X0 + 24 + nw + 14, y + 18, b.val != b.start);
      p.Text(X0 + 24, y + 46, b.desc, small, col::dim, 0, CW - 130);
      Toggle(XR - 24 - 56, y + 24, b.val);
    };
    int y = 100;
    p.Text(X0 + 4, y, L"RECORDING", label, col::faint);
    boolrow(0, y + 26);
    y += 26 + 78 + 22;

    p.Text(X0 + 4, y, L"CONNECTION", label, col::faint);
    y += 26;
    p.Rect(X0, y, CW, 128, col::card, 12);
    int hw = p.Text(X0 + 24, y + 14, L"Headset address", h2, col::text);
    pending(X0 + 24 + hw + 14, y + 18, g_set.host != g_set.host_start);
    p.Text(X0 + 24, y + 46, L"Set the headset's IP address only if it isn't found automatically. (commas between several)", small,
           col::dim, 0, CW - 48);
    int fx = X0 + 24, fy = y + 74, fw = 520, fh = 40;
    p.Rect(fx, fy, fw, fh, col::bg, 8);
    if (pg.editing) {
      p.Outline(fx, fy, fw, fh, col::blue, 8, 2);
      int tw = p.Text(fx + 14, fy + 9, pg.edit, body, col::text, 0, fw - 40);
      p.Rect(fx + 16 + tw, fy + 9, 2, 24, col::text);
      Btn(fx + fw + 16, fy, 110, fh, kSaveHost, 0, L"Save", true);
      Btn(fx + fw + 16 + 110 + 10, fy, 110, fh, kCancelHost, 0, L"Cancel");
    } else {
      p.Outline(fx, fy, fw, fh, col::line, 8);
      if (g_set.host.empty()) p.Text(fx + 14, fy + 9, L"Automatic", body, col::faint);
      else p.Text(fx + 14, fy + 9, Wide(g_set.host.c_str()), body, col::text, 0, fw - 28);
      Btn(fx + fw + 16, fy, 110, fh, kEditHost, 0, L"Edit");
    }
    y += 128 + 22;

    p.Text(X0 + 4, y, L"ADVANCED", label, col::faint);
    y += 26;
    for (int i = 1; i < Settings::N; i++, y += 78 + 8) boolrow(i, y);

    if (g_set.Changed()) {  // in the title row: the rows fill the page
      int tw = p.Text(XR, 42, L"Changed settings apply the next time SteamVR starts.", small, col::amber, 2);
      p.Dot(XR - tw - 16, 42 + 12, 6, col::amber);
    }
  }
};

static void Draw(Canvas &cv, Page &pg, const QlhsStatus &s, bool stale) {
  Ui u(cv, pg);
  pg.buttons.clear();
  u.p.Rect(0, 0, W, H, col::bg);
  std::wstring title, sub;
  uint32_t sc;
  StateText(s, stale, title, sub, sc);
  u.Sidebar(sc);
  if (pg.view == kLog) u.LogPage();
  else if (pg.view == kSettings) u.SettingsPage();
  else u.StatusPage(s, title, sub, sc);
}

// 2x2 box filter + BGRX -> RGBA (alpha 255)
static void Downsample(const Canvas &big, std::vector<uint8_t> &rgba) {
  rgba.resize((size_t)W * H * 4);
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) {
      unsigned r = 0, g = 0, b = 0;
      for (int dy = 0; dy < SS; dy++)
        for (int dx = 0; dx < SS; dx++) {
          uint32_t v = big.px[(size_t)(y * SS + dy) * big.w + x * SS + dx];
          r += (v >> 16) & 255; g += (v >> 8) & 255; b += v & 255;
        }
      uint8_t *o = &rgba[((size_t)y * W + x) * 4];
      o[0] = (uint8_t)(r / (SS * SS)); o[1] = (uint8_t)(g / (SS * SS)); o[2] = (uint8_t)(b / (SS * SS)); o[3] = 255;
    }
}

// dashboard thumbnail: a base station's laser fan reaching a headset
static void DrawIcon(std::vector<uint8_t> &rgba, int N) {
  Canvas cv(N * SS, N * SS);
  Painter p(cv);
  auto S = [&](int v) { return v * N / 256; };
  p.Rect(0, 0, N, N, col::bg);
  p.Rect(S(16), S(16), S(224), S(224), col::card2, S(48));
  p.Rect(S(54), S(66), S(70), S(70), col::text, S(18));      // base station
  p.Dot(S(89), S(101), S(20), col::bg);
  p.Dot(S(89), S(101), S(10), col::blue);
  HPEN pen = CreatePen(PS_SOLID, S(8) * SS, C(col::blue));
  HGDIOBJ op = SelectObject(cv.dc, pen);
  for (int i = 0; i < 3; i++) {  // laser lines
    MoveToEx(cv.dc, S(118) * SS, S(112 + i * 14) * SS, nullptr);
    LineTo(cv.dc, S(170) * SS, S(140 + i * 18) * SS);
  }
  SelectObject(cv.dc, op);
  DeleteObject(pen);
  p.Rect(S(140), S(150), S(86), S(52), col::green, S(20));   // headset visor
  p.Dot(S(166), S(176), S(9), col::bg);
  p.Dot(S(200), S(176), S(9), col::bg);
  rgba.resize((size_t)N * N * 4);
  for (int y = 0; y < N; y++)
    for (int x = 0; x < N; x++) {
      unsigned r = 0, g = 0, b = 0;
      for (int dy = 0; dy < SS; dy++)
        for (int dx = 0; dx < SS; dx++) {
          uint32_t v = cv.px[(size_t)(y * SS + dy) * cv.w + x * SS + dx];
          r += (v >> 16) & 255; g += (v >> 8) & 255; b += v & 255;
        }
      uint8_t *o = &rgba[((size_t)y * N + x) * 4];
      o[0] = (uint8_t)(r / 4); o[1] = (uint8_t)(g / 4); o[2] = (uint8_t)(b / 4); o[3] = 255;
    }
}

// ---------------------------------------------------------------- PNG (stored deflate) for --preview
static uint32_t Crc(const uint8_t *d, size_t n, uint32_t c = 0xFFFFFFFFu) {
  for (size_t i = 0; i < n; i++) {
    c ^= d[i];
    for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
  }
  return c;
}

static bool WritePng(const char *path, const std::vector<uint8_t> &rgba, int w, int h) {
  std::vector<uint8_t> raw;
  for (int y = 0; y < h; y++) {
    raw.push_back(0);
    raw.insert(raw.end(), rgba.begin() + (size_t)y * w * 4, rgba.begin() + (size_t)(y + 1) * w * 4);
  }
  std::vector<uint8_t> z = {0x78, 0x01};
  for (size_t o = 0; o < raw.size(); o += 65535) {
    size_t n = std::min<size_t>(65535, raw.size() - o);
    z.push_back((uint8_t)(o + n == raw.size()));
    z.push_back((uint8_t)(n & 255)); z.push_back((uint8_t)(n >> 8)); z.push_back((uint8_t)(~n & 255)); z.push_back((uint8_t)((~n >> 8) & 255));
    z.insert(z.end(), raw.begin() + o, raw.begin() + o + n);
  }
  uint32_t a = 1, b = 0;
  for (uint8_t v : raw) { a = (a + v) % 65521; b = (b + a) % 65521; }
  uint32_t ad = (b << 16) | a;
  for (int i = 3; i >= 0; i--) z.push_back((ad >> (8 * i)) & 255);
  FILE *f = fopen(path, "wb");
  if (!f) return false;
  auto be = [&](uint32_t v) { uint8_t q[4] = {(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v}; fwrite(q, 1, 4, f); };
  auto chunk = [&](const char *t, const std::vector<uint8_t> &d) {
    be((uint32_t)d.size());
    std::vector<uint8_t> td(t, t + 4);
    td.insert(td.end(), d.begin(), d.end());
    fwrite(td.data(), 1, td.size(), f);
    be(Crc(td.data(), td.size()) ^ 0xFFFFFFFFu);
  };
  const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
  fwrite(sig, 1, 8, f);
  std::vector<uint8_t> ih = {(uint8_t)(w >> 24), (uint8_t)(w >> 16), (uint8_t)(w >> 8), (uint8_t)w,
                             (uint8_t)(h >> 24), (uint8_t)(h >> 16), (uint8_t)(h >> 8), (uint8_t)h, 8, 6, 0, 0, 0};
  chunk("IHDR", ih);
  chunk("IDAT", z);
  chunk("IEND", {});
  fclose(f);
  return true;
}

static QlhsStatus Sample(const char *kind) {
  QlhsStatus s{};
  s.magic = QLHS_MAGIC;
  s.version = QLHS_VERSION;
  strcpy(s.hmd, "Meta Quest Pro");
  strcpy(s.hmd_system, "Virtual Desktop");
  strcpy(s.headset, "Quest Pro");
  strcpy(s.headset_addr, "192.168.1.50:47280");
  s.cam_fps = 75;
  s.spot_rate = 41;
  s.sight_rate = 38;
  s.rtt_ms = 4.2;
  s.expo_ms = 15.3;
  s.expo_learned = 1;
  s.nst = 3;
  strcpy(s.st[0].serial, "LHB-1A2B3C4D");
  s.st[0].anchor = 1; s.st[0].support = 432; s.st[0].last_seen = 0.4; s.st[0].dist = 3.4;
  strcpy(s.st[1].serial, "LHB-5E6F7A8B");
  s.st[1].measured = 1; s.st[1].support = 337; s.st[1].last_seen = 6.2; s.st[1].dist = 2.1;
  strcpy(s.st[2].serial, "LHB-9C0D1E2F");
  s.st[2].support = 512; s.st[2].last_seen = 1.1; s.st[2].dist = 1.6;
  s.state = QLHS_LOCKED;
  s.locked = 1; s.cond = 1;
  s.yaw_deg = -5.76; s.t[0] = -1.071; s.t[1] = 2.124; s.t[2] = 2.432;
  s.med_deg = 0.14; s.nfit = 788; s.locked_for = 754; s.lag_cm = 0.3;
  const char *logs[] = {"04:53:10  seeded from saved stations: yaw -5.765 t [-1.0713, 2.1258, 2.4309] miss 0.0 cm",
                        "04:53:12  Quest Pro at 192.168.1.50: connected",
                        "04:53:12  camera calibration: online",
                        "04:53:41  timing for oculus_virtualdesktop: 15.3 ms (best fit 15.3 ms on 212 fast-head sightings)",
                        "04:55:02  lighthouse frame: SteamVR's is 0.75 deg from the reference"};
  for (auto l : logs) { strcpy(s.log[s.nlog % 8], l); s.nlog++; }
  if (!strcmp(kind, "still")) { s.head_still = 1; s.sight_rate = 0; s.spot_rate = 12; kind = "acquiring"; }
  if (!strcmp(kind, "frozen")) { s.head_still = 2; s.sight_rate = 0; s.spot_rate = 12; kind = "acquiring"; }
  if (!strcmp(kind, "acquiring")) { s.state = QLHS_ACQUIRING; s.locked = 0; s.med_deg = -1; s.nfit = 0; s.yaw_deg = 0; s.locked_for = -1; s.st[1].last_seen = -1; s.st[1].support = 0; s.expo_learned = 0; s.expo_ms = 15; }
  if (!strcmp(kind, "searching")) { s.state = QLHS_SEARCHING; s.headset_addr[0] = 0; s.cam_fps = 0; s.rtt_ms = 0; s.locked = 0; s.nfit = 0; s.med_deg = -1; s.yaw_deg = 0; s.locked_for = -1; }
  if (!strcmp(kind, "nohmd")) { s.state = QLHS_NO_HMD; strcpy(s.hmd, "PlayStation VR2"); }
  if (!strcmp(kind, "paused")) s.paused = 1;
  return s;
}

// ---------------------------------------------------------------- main
static QlhsStatus *g_shm;

static bool ReadStatus(QlhsStatus &out) {
  if (!g_shm) {
    HANDLE m = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, QLHS_SHM_NAME);
    if (!m) return false;
    g_shm = (QlhsStatus *)MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(QlhsStatus));
    if (!g_shm) return false;
  }
  for (int i = 0; i < 100; i++) {
    int32_t s = g_shm->seq;
    if (s & 1) { Sleep(0); continue; }
    MemoryBarrier();
    memcpy(&out, (const void *)g_shm, sizeof out);
    MemoryBarrier();
    if (g_shm->seq == s) return out.magic == QLHS_MAGIC && out.version == QLHS_VERSION;
  }
  return false;
}

static void SendCmd(int cmd) {
  if (!g_shm) return;
  g_shm->cmd = cmd;
  MemoryBarrier();
  InterlockedIncrement((volatile LONG *)&g_shm->cmd_seq);
}

// ---------------------------------------------------------------- desktop window: the same page, scaled to fit
static Canvas *g_page;
static Page *g_pg;
static bool g_dirty = true, g_ui = false;  // g_ui: hover/click, redraw now
static int g_down = -1;
static vr::VROverlayHandle_t g_main = vr::k_ulOverlayHandleInvalid;
static bool g_kbd = false;  // SteamVR's keyboard is up for the headset address

static int HitAt(float mx, float my) {
  for (size_t i = g_pg->buttons.size(); i-- > 0;) {  // the last drawn is on top
    auto &b = g_pg->buttons[i];
    if (mx >= b.x && mx < b.x + b.w && my >= b.y && my < b.y + b.h) return (int)i;
  }
  return -1;
}

static void Scroll(int lines) {
  g_log.scroll = std::max(0, g_log.scroll + lines);  // the page clamps the top
  g_log.follow = g_log.scroll == 0;  // scrolled to the newest: auto-scroll again
  g_ui = true;
}

// dragging the log's lines (a controller's pointer in the dashboard, or the mouse): they follow the pointer, a line per
// line height; a drag down shows older lines

static void SetScroll(int s) {
  s = std::max(0, s);
  if (s == g_log.scroll) return;
  g_log.scroll = s;
  g_log.follow = s == 0;
  g_ui = true;
}

static void DragMove(float my);

static void DragEnd() {
  if (g_drag.on && g_drag.bar) g_ui = true;  // the thumb no longer held
  g_drag.on = false;
}

static void DragStart(float mx, float my) {
  const Page &pg = *g_pg;
  g_drag.on = pg.view == kLog && mx >= X0 && mx < XR && my >= pg.log_top && my < pg.log_bottom;
  // the scrollbar: a strip wide enough for a controller's pointer; off the thumb, the thumb jumps there (centered)
  g_drag.bar = g_drag.on && pg.bar_h > 0 && mx >= XR - 44;
  g_drag.y0 = my;
  g_drag.s0 = g_log.scroll;
  if (g_drag.bar) {
    bool on_thumb = my >= pg.bar_y && my < pg.bar_y + pg.bar_h;
    g_drag.grab = on_thumb ? my - pg.bar_y : pg.bar_h / 2.0f;
    if (!on_thumb) DragMove(my);
    g_ui = true;  // the thumb shows it's held
  }
}

static void DragMove(float my) {
  if (!g_drag.on) return;
  const Page &pg = *g_pg;
  if (g_drag.bar) {  // the thumb's top follows the pointer; its place on the track picks the first line
    int span = pg.bar_th - pg.bar_h, extra = pg.log_n - pg.log_rows;
    if (span <= 0 || extra <= 0) return;
    float f = std::max(0.0f, std::min(1.0f, (my - g_drag.grab - pg.bar_ty) / span));
    SetScroll(extra - (int)std::lround(f * extra));
    return;
  }
  SetScroll(g_drag.s0 + (int)std::lround((my - g_drag.y0) / std::max(1, pg.log_lh)));
}

// a click on button i, from the desktop window or the dashboard (vr: the keyboard is SteamVR's)
static void Activate(int i, bool vr) {
  if (i < 0 || i >= (int)g_pg->buttons.size()) return;
  const Button b = g_pg->buttons[i];
  Page &pg = *g_pg;
  switch (b.act) {
    case kCmd: SendCmd(b.arg); break;
    case kNav:
      pg.view = b.arg;
      pg.editing = false;
      if (pg.view == kLog) { g_log.scroll = 0; g_log.follow = true; g_log.Refresh(); }
      break;
    case kToggle: g_set.Toggle(b.arg); break;
    case kEditHost:
      if (vr && g_vr_up && g_main != vr::k_ulOverlayHandleInvalid) {
        g_kbd = vr::VROverlay()->ShowKeyboardForOverlay(g_main, vr::k_EGamepadTextInputModeNormal,
                                                         vr::k_EGamepadTextInputLineModeSingleLine, vr::KeyboardFlag_Modal,
                                                         "Headset address", 200, g_set.host.c_str(), 0) ==
                vr::VROverlayError_None;
      } else {
        pg.editing = true;
        pg.edit = Wide(g_set.host.c_str());
      }
      break;
    case kSaveHost: g_set.SetHost(Narrow(pg.edit)); pg.editing = false; break;
    case kCancelHost: pg.editing = false; break;
    case kLogScope: g_log.all = b.arg != 0; g_log.scroll = 0; g_log.follow = true; g_log.Refresh(); break;
    case kLogFollow:
      g_log.follow = !g_log.follow;
      if (g_log.follow) g_log.scroll = 0;
      break;
  }
  g_ui = true;
}

static bool WinPos(HWND h, LPARAM l, float &mx, float &my) {  // the window's pixels -> page units
  RECT r;
  GetClientRect(h, &r);
  if (r.right <= 0 || r.bottom <= 0) return false;
  mx = (float)(short)LOWORD(l) * W / r.right;
  my = (float)(short)HIWORD(l) * H / r.bottom;
  return true;
}

static int WinHit(HWND h, LPARAM l) {
  float mx, my;
  return WinPos(h, l, mx, my) ? HitAt(mx, my) : -1;
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  switch (m) {
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(h, &ps);
      RECT r;
      GetClientRect(h, &r);
      SetStretchBltMode(dc, HALFTONE);
      SetBrushOrgEx(dc, 0, 0, nullptr);
      StretchBlt(dc, 0, 0, r.right, r.bottom, g_page->dc, 0, 0, g_page->w, g_page->h, SRCCOPY);
      EndPaint(h, &ps);
      return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_SIZING: {  // keep the page's shape
      RECT wr, cr, *r = (RECT *)l;
      GetWindowRect(h, &wr);
      GetClientRect(h, &cr);
      int fw = (wr.right - wr.left) - cr.right, fh = (wr.bottom - wr.top) - cr.bottom;
      int cw = r->right - r->left - fw, chh = r->bottom - r->top - fh;
      if (w == WMSZ_TOP || w == WMSZ_BOTTOM) cw = chh * W / H;
      else chh = cw * H / W;
      if (w == WMSZ_TOP || w == WMSZ_TOPLEFT || w == WMSZ_TOPRIGHT) r->top = r->bottom - chh - fh;
      else r->bottom = r->top + chh + fh;
      if (w == WMSZ_LEFT || w == WMSZ_TOPLEFT || w == WMSZ_BOTTOMLEFT) r->left = r->right - cw - fw;
      else r->right = r->left + cw + fw;
      return TRUE;
    }
    case WM_SIZE: InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_DPICHANGED: {
      RECT *r = (RECT *)l;
      SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
      return 0;
    }
    case WM_MOUSEMOVE: {
      TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h, 0};
      TrackMouseEvent(&t);
      int hit = WinHit(h, l);
      if (hit != g_pg->hover) { g_pg->hover = hit; g_ui = true; }
      float mx, my;
      if (g_drag.on && WinPos(h, l, mx, my)) DragMove(my);
      SetCursor(LoadCursor(nullptr, hit >= 0 ? IDC_HAND : IDC_ARROW));
      return 0;
    }
    case WM_MOUSELEAVE:
      if (g_pg->hover >= 0) { g_pg->hover = -1; g_ui = true; }
      return 0;
    case WM_SETCURSOR:
      if (LOWORD(l) == HTCLIENT) return TRUE;  // WM_MOUSEMOVE sets it
      break;
    case WM_MOUSEWHEEL:
      if (g_pg->view == kLog) Scroll(GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA * 3);
      return 0;
    case WM_CHAR:  // typing the headset address
      if (g_pg->view == kSettings && g_pg->editing) {
        std::wstring &e = g_pg->edit;
        if (w == VK_RETURN) { g_set.SetHost(Narrow(e)); g_pg->editing = false; }
        else if (w == VK_ESCAPE) g_pg->editing = false;
        else if (w == VK_BACK) { if (!e.empty()) e.pop_back(); }
        else if (w == 0x16 && OpenClipboard(h)) {  // Ctrl+V
          if (HANDLE c = GetClipboardData(CF_UNICODETEXT))
            if (const wchar_t *t = (const wchar_t *)GlobalLock(c)) {
              for (; *t && e.size() < 200; t++)
                if (*t >= 32) e += *t;
              GlobalUnlock(c);
            }
          CloseClipboard();
        } else if (w >= 32 && w != 127 && e.size() < 200) e += (wchar_t)w;
        g_ui = true;
      }
      return 0;
    case WM_LBUTTONDOWN: {
      g_down = WinHit(h, l);
      float mx, my;
      if (WinPos(h, l, mx, my)) DragStart(mx, my);
      SetCapture(h);
      return 0;
    }
    case WM_LBUTTONUP: {
      ReleaseCapture();
      DragEnd();
      int hit = WinHit(h, l);
      if (hit >= 0 && hit == g_down) Activate(hit, false);
      g_down = -1;
      return 0;
    }
    case WM_CLOSE: ShowWindow(h, SW_HIDE); return 0;  // the dashboard page stays; the window is back next SteamVR start
  }
  return DefWindowProcW(h, m, w, l);
}

static HICON MakeIcon(int n) {
  std::vector<uint8_t> rgba;
  DrawIcon(rgba, n);
  std::vector<uint32_t> bgra((size_t)n * n);
  for (size_t i = 0; i < bgra.size(); i++)
    bgra[i] = 0xFF000000u | (rgba[i * 4] << 16) | (rgba[i * 4 + 1] << 8) | rgba[i * 4 + 2];
  std::vector<uint8_t> mask((size_t)((n + 15) / 16) * 2 * n, 0);
  ICONINFO ii{TRUE, 0, 0, CreateBitmap(n, n, 1, 1, mask.data()), CreateBitmap(n, n, 1, 32, bgra.data())};
  HICON ic = CreateIconIndirect(&ii);
  DeleteObject(ii.hbmMask);
  DeleteObject(ii.hbmColor);
  return ic;
}

static HWND MakeWindow(HINSTANCE inst) {
  WNDCLASSEXW wc{sizeof wc};
  wc.lpfnWndProc = WndProc;
  wc.hInstance = inst;
  wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  wc.hIcon = MakeIcon(64);
  wc.hIconSm = MakeIcon(32);
  wc.lpszClassName = L"QuestLHSyncWindow";
  RegisterClassExW(&wc);
  UINT dpi = GetDpiForSystem();
  RECT r{0, 0, MulDiv(W * 3 / 4, dpi, 96), MulDiv(H * 3 / 4, dpi, 96)};
  AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
  HWND h = CreateWindowExW(0, wc.lpszClassName, L"LHSync QPro", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                           CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
  if (h) ShowWindow(h, SW_SHOWNOACTIVATE);  // SteamVR may be starting under a game: don't take the focus
  return h;
}

// ---------------------------------------------------------------- SteamVR dashboard page
struct Dash {
  vr::VROverlayHandle_t main = vr::k_ulOverlayHandleInvalid, thumb = vr::k_ulOverlayHandleInvalid;
  // the page goes up as a D3D11 texture, two of them in turn: SetOverlayRaw makes a new texture on every call and
  // the page blinks while SteamVR swaps it in
  ID3D11Device *dev = nullptr;
  ID3D11DeviceContext *ctx = nullptr;
  ID3D11Texture2D *tex[2] = {};
  int flip = 0;

  bool Start() {
    if (vr::VROverlay()->CreateDashboardOverlay("questlhsync.dashboard", "LHSync", &main, &thumb) !=
        vr::VROverlayError_None)
      return false;
    vr::VROverlay()->SetOverlayWidthInMeters(main, 2.4f);
    vr::VROverlay()->SetOverlayInputMethod(main, vr::VROverlayInputMethod_Mouse);
    vr::VROverlay()->SetOverlayFlag(main, vr::VROverlayFlags_SendVRDiscreteScrollEvents, true);  // the log page
    vr::HmdVector2_t scale{(float)W, (float)H};
    vr::VROverlay()->SetOverlayMouseScale(main, &scale);
    std::vector<uint8_t> icon;
    DrawIcon(icon, 256);
    vr::VROverlay()->SetOverlayRaw(thumb, icon.data(), 256, 256, 4);
    int32_t adapter = -1;
    vr::VRSystem()->GetDXGIOutputInfo(&adapter);
    IDXGIFactory1 *fac = nullptr;
    IDXGIAdapter1 *ad = nullptr;
    if (adapter >= 0 && SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void **)&fac))) fac->EnumAdapters1(adapter, &ad);
    D3D11CreateDevice(ad, ad ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
                      D3D11_SDK_VERSION, &dev, nullptr, &ctx);
    if (ad) ad->Release();
    if (fac) fac->Release();
    D3D11_TEXTURE2D_DESC td{};
    td.Width = W;
    td.Height = H;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    for (auto &t : tex)
      if (dev) dev->CreateTexture2D(&td, nullptr, &t);
    return true;
  }
  void Show(std::vector<uint8_t> &rgba) {
    if (tex[0] && tex[1]) {
      ID3D11Texture2D *t = tex[flip ^= 1];
      ctx->UpdateSubresource(t, 0, nullptr, rgba.data(), W * 4, 0);
      ctx->Flush();
      vr::Texture_t vt{t, vr::TextureType_DirectX, vr::ColorSpace_Gamma};
      vr::VROverlay()->SetOverlayTexture(main, &vt);
    } else {
      vr::VROverlay()->SetOverlayRaw(main, rgba.data(), W, H, 4);
    }
  }
  ~Dash() {
    for (auto t : tex)
      if (t) t->Release();
    if (ctx) ctx->Release();
    if (dev) dev->Release();
  }
};

// the headset address typed on SteamVR's keyboard (its Done comes as an overlay event and a global one: once)
static void KeyboardDone() {
  if (!g_kbd) return;
  g_kbd = false;
  char text[256] = "";
  vr::VROverlay()->GetKeyboardText(text, sizeof text);
  g_set.SetHost(text);
  g_ui = true;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
  LoadBundledFonts();
  {
    wchar_t la[MAX_PATH] = L"";
    GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH);
    g_log.path = std::wstring(la) + L"\\QuestLHSync\\questlhsync.log";
  }
  int argc = 0;
  LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (argc >= 3 && !wcscmp(argv[1], L"--preview")) {
    char path[MAX_PATH], kind[32] = "locked";
    WideCharToMultiByte(CP_UTF8, 0, argv[2], -1, path, sizeof path, nullptr, nullptr);
    if (argc >= 4) WideCharToMultiByte(CP_UTF8, 0, argv[3], -1, kind, sizeof kind, nullptr, nullptr);
    Canvas big(W * SS, H * SS);
    Page pg;
    std::vector<uint8_t> rgba;
    if (!strcmp(kind, "icon")) {
      DrawIcon(rgba, 256);
      return WritePng(path, rgba, 256, 256) ? 0 : 1;
    }
    if (argc >= 5 && !wcscmp(argv[4], L"log")) {
      pg.view = kLog;
      g_log.Refresh();
    } else if (argc >= 5 && !wcscmp(argv[4], L"settings")) {
      pg.view = kSettings;
      g_set.loaded = true;  // a sample: the defaults, recording changed since SteamVR started
      g_set.b[0].val = true;
      g_set.host = g_set.host_start = "192.168.1.50";
    }
    g_pg = &pg;
    Draw(big, pg, Sample(kind), !strcmp(kind, "stale"));
    Downsample(big, rgba);
    return WritePng(path, rgba, W, H) ? 0 : 1;
  }

  HANDLE mutex = CreateMutexW(nullptr, TRUE, QLHS_OVERLAY_MUTEX);
  if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  // The driver starts us while SteamVR is still coming up, maybe with no headset yet (it can connect much later).
  // We live as long as vrserver runs; the dashboard page joins once the driver reports a headset (VR_Init without
  // one is refused, and would start SteamVR if it weren't running).
  auto server_up = [] {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return true;
    PROCESSENTRY32W pe{sizeof pe};
    bool up = false;
    for (BOOL ok = Process32FirstW(snap, &pe); ok && !up; ok = Process32NextW(snap, &pe))
      up = !_wcsicmp(pe.szExeFile, L"vrserver.exe");
    CloseHandle(snap);
    return up;
  };

  Canvas big(W * SS, H * SS);
  Page pg;
  g_page = &big;
  g_pg = &pg;
  QlhsStatus st{}, prev{};
  ReadStatus(st);
  Draw(big, pg, st, false);
  HWND win = MakeWindow(inst);
  Dash dash;
  bool quit = false;
  std::vector<uint8_t> rgba;
  double last_upd = 0;
  DWORD last_change = GetTickCount(), last_draw = 0, next_try = 0, last_check = 0, last_log = 0;
  int down = -1;
  while (!quit) {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    DWORD now = GetTickCount();
    if (now - last_check >= 1000) {  // also when vrserver crashed or was killed, with no Quit sent
      last_check = now;
      if (!server_up()) {
        g_vr_up = false;  // nothing left to shut down
        break;
      }
    }
    bool have = ReadStatus(st);
    if (!have) memset(&st, 0, sizeof st);
    if (st.state == QLHS_WIRED) break;  // a wired headset: nothing to show, and no dashboard page to join
    if (!g_vr_up && have && st.hmd[0] && now >= next_try) {
      vr::EVRInitError err = vr::VRInitError_None;
      vr::VR_Init(&err, vr::VRApplication_Overlay);
      if (err == vr::VRInitError_None && dash.Start()) {
        g_vr_up = true;
        g_main = dash.main;
        if (!g_set.loaded) g_set.Load();
        g_dirty = true;
      } else {
        if (err == vr::VRInitError_None) vr::VR_Shutdown();
        next_try = now + 5000;
      }
    }
    if (g_vr_up) {
      vr::VREvent_t ev;
      while (vr::VRSystem()->PollNextEvent(&ev, sizeof ev)) {
        if (ev.eventType == vr::VREvent_Quit) {
          vr::VRSystem()->AcknowledgeQuit_Exiting();
          quit = true;
        }
        if (ev.eventType == vr::VREvent_KeyboardDone) KeyboardDone();
        if (ev.eventType == vr::VREvent_KeyboardClosed) g_kbd = false;
      }
      while (vr::VROverlay()->PollNextOverlayEvent(dash.main, &ev, sizeof ev)) {
        float mx = ev.data.mouse.x, my = H - ev.data.mouse.y;  // overlay mouse y is from the bottom
        switch (ev.eventType) {
          case vr::VREvent_MouseMove: {
            int h = HitAt(mx, my);
            if (h != pg.hover) { pg.hover = h; g_ui = true; }
            DragMove(my);
            break;
          }
          case vr::VREvent_MouseButtonDown:
            down = HitAt(mx, my);
            DragStart(mx, my);
            break;
          case vr::VREvent_FocusLeave: DragEnd(); break;  // the pointer left the page: no button up comes
          case vr::VREvent_MouseButtonUp: {
            DragEnd();
            int h = HitAt(mx, my);
            if (h >= 0 && h == down) Activate(h, true);
            down = -1;
            break;
          }
          case vr::VREvent_ScrollDiscrete:
            if (pg.view == kLog) Scroll((int)std::lround(ev.data.scroll.ydelta * 3));
            break;
          case vr::VREvent_KeyboardDone: KeyboardDone(); break;
          case vr::VREvent_OverlayShown: g_dirty = true; break;
        }
      }
      if (quit) break;
    }
    if (pg.view == kLog && now - last_log >= 1000) {  // new lines; a scrolled view stays on the lines it shows
      last_log = now;
      int grew = g_log.Refresh();
      if (grew) {
        if (!g_log.follow) {
          g_log.scroll += grew;
          if (g_drag.on) g_drag.s0 += grew;  // a drag keeps the lines it holds
        }
        g_dirty = true;
      }
    }
    if (st.updated != last_upd) { last_upd = st.updated; last_change = now; }
    bool stale = !have || now - last_change > 3000;
    if (memcmp(&st, &prev, sizeof st)) { prev = st; g_dirty = true; }
    bool win_vis = win && IsWindowVisible(win) && !IsIconic(win);
    bool dash_vis = g_vr_up && vr::VROverlay()->IsOverlayVisible(dash.main);
    if ((win_vis || dash_vis) && (g_ui || ((g_dirty || now - last_draw > 1000) && now - last_draw >= 200))) {
      Draw(big, pg, st, stale);
      if (win_vis) InvalidateRect(win, nullptr, FALSE);
      if (dash_vis) {
        Downsample(big, rgba);
        dash.Show(rgba);
      }
      last_draw = now;
      g_dirty = g_ui = false;
    }
    MsgWaitForMultipleObjects(0, nullptr, FALSE, 30, QS_ALLINPUT);
  }
  if (g_vr_up) vr::VR_Shutdown();
  if (win) DestroyWindow(win);
  ReleaseMutex(mutex);
  return 0;
}
