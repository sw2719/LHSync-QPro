#include "app/preview.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <system_error>

#include "app/pages/page_app.h"
#include "app/pages/samples.h"
#include "core/util/strings.h"
#include "ui/offscreen.h"
#include "ui/theme.h"

namespace lhsync {

int RenderPreview(const std::string &folder, const std::string &app_version) {
  // LHSync QPro: the samples without a language setting are drawn in English, whatever the system's
#ifdef _WIN32
  _putenv_s("LHSYNC_LANG", "en");
#else
  setenv("LHSYNC_LANG", "en", 1);
#endif
  std::error_code ec;
  std::filesystem::create_directories(std::filesystem::u8path(folder), ec);
  if (ec) {
    std::fprintf(stderr, "preview: cannot create %s: %s\n", folder.c_str(), ec.message().c_str());
    return -1;
  }
  const int w = (int)ui::theme::kPageWidth, h = (int)ui::theme::kPageHeight;
  std::unique_ptr<ui::OffscreenTarget> target = ui::CreateOffscreenTarget(w, h, 1.0f);
  if (!target) {
    std::fprintf(stderr, "preview: no drawing target\n");
    return -1;
  }
  int written = 0, failed = 0;
  for (pages::Sample &s : pages::PreviewSamples(app_version)) {
    pages::PageApp app;
    app.ui = s.ui;
    app.page_h = (float)h;
    ui::Canvas &cv = target->Begin();
    app.Draw(cv, s.model, 0.0);
    bool ok = target->End();
    std::string path = JoinPath(folder, s.name + ".png");
    if (!ok || !target->SavePng(path)) {
      std::fprintf(stderr, "preview: %s failed\n", path.c_str());
      failed++;
      continue;
    }
    std::printf("%s\n", path.c_str());
    written++;
  }
  // LHSync QPro: a base station's label in VR, at the texture's size (two pixels a unit)
  {
    std::vector<pages::Sample> all = pages::PreviewSamples(app_version);
    const pages::PageModel &m = all.front().model;  // ko_status_aligned: its stations
    for (const char *lang : {"en", "ko"}) {
      pages::PageModel lm = m;
      lm.status.align_locked = true;
      pages::PageApp a;
      if (std::string(lang) == "en") {
        for (auto &kv : lm.status.settings.o)
          if (kv.first == "language") kv.second.s = "en";
      }
      a.Build(lm, ui::MeasureCanvas());  // the language as the model has it
      std::unique_ptr<ui::OffscreenTarget> lt =
          ui::CreateOffscreenTarget((int)(2 * pages::kLabelWidth), (int)(2 * pages::kLabelHeight), 2.0f);
      if (!lt) continue;
      ui::Canvas &cv = lt->Begin();
      cv.Clear(ui::Rgb(0x404040));
      pages::DrawStationLabel(cv, pages::StationLabelOf(lm, lm.status.stations.empty() ? "" : lm.status.stations[0].serial));
      std::string path = JoinPath(folder, std::string("vr_label_") + lang + ".png");
      if (lt->End() && lt->SavePng(path)) {
        std::printf("%s\n", path.c_str());
        written++;
      } else {
        failed++;
      }
    }
  }
  std::printf("preview: %d files, %d failed\n", written, failed);
  return failed ? -1 : written;
}

}  // namespace lhsync
