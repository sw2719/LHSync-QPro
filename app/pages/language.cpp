// LHSync QPro: the system's language, for an app whose language setting is unset.
#include <cstdlib>
#include <cstring>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace lhsync {
namespace pages {

// "ko" on a Korean system (Windows: the display language or the locale; elsewhere LC_ALL, LC_MESSAGES or LANG), else
// "en". LHSYNC_LANG overrides it (the previews are drawn in English).
std::string SystemLanguage() {
  if (const char *o = std::getenv("LHSYNC_LANG"); o && (!std::strcmp(o, "en") || !std::strcmp(o, "ko"))) return o;
#ifdef _WIN32
  return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_KOREAN ||
                 PRIMARYLANGID(LANGIDFROMLCID(GetUserDefaultLCID())) == LANG_KOREAN
             ? "ko"
             : "en";
#else
  const char *l = std::getenv("LC_ALL");
  if (!l || !*l) l = std::getenv("LC_MESSAGES");
  if (!l || !*l) l = std::getenv("LANG");
  return l && !std::strncmp(l, "ko", 2) ? "ko" : "en";
#endif
}

}  // namespace pages
}  // namespace lhsync
