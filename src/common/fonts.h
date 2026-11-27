// The dashboard app's and the installer's typeface: Pretendard (third_party/pretendard, SIL Open Font License 1.1),
// built into each exe by fonts.rc and loaded for this process only, so nothing gets installed. Without it (a resource
// that didn't load) GDI falls back to a system font by itself.
#pragma once

#define QLHS_FONT_REGULAR 101
#define QLHS_FONT_SEMIBOLD 102

#ifndef RC_INVOKED
#include <windows.h>

// the family names GDI knows them by: the SemiBold file is a family of its own, as static fonts past bold are
#define QLHS_FACE L"Pretendard"
#define QLHS_FACE_SEMIBOLD L"Pretendard SemiBold"

// call once, before the first font is created
inline void LoadBundledFonts() {
  for (int id : {QLHS_FONT_REGULAR, QLHS_FONT_SEMIBOLD}) {
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));  // RT_RCDATA
    HGLOBAL g = r ? LoadResource(nullptr, r) : nullptr;
    void *data = g ? LockResource(g) : nullptr;
    DWORD n = 0;
    if (data) AddFontMemResourceEx(data, SizeofResource(nullptr, r), nullptr, &n);
  }
}
#endif
