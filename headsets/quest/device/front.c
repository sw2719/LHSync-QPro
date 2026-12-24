// front (LHSync QPro): the front tracking cameras' search for base station dots, compiled with the NDK (front_image.py) into a flat
// code blob that lhsight.js copies into executable memory: no imports, no globals, no relocations, so it runs wherever
// it is copied (no dlopen, nothing left in the HAL). Frida's own compiler (TinyCC, lhsight.c) runs this ~15x slower.
//
// On the Quest Pro's front cameras (OG01A, 1280x1024) a station's laser shows in the short frame as a 2-3 px dot that
// never saturates (+60..+190 over its surroundings, dim or lit room), so lhsight's thresholds miss it. A dot here: the
// brightest pixel of its 3x3, at least floor, and at least d brighter than the brightest of 8 samples on a ring of
// radius r around it (an edge or a lit area has a bright ring sample too). That also finds monitor text, lamp edges and
// highlights; the driver keeps only spots near a station's predicted direction.
typedef unsigned char u8;
typedef unsigned int u32;
#if defined(__GNUC__) || defined(__clang__)
#define EXPORT __attribute__((visibility("default")))
#else
#define EXPORT __declspec(dllexport)
#endif

static inline u8 mx(u8 a, u8 b) { return a > b ? a : b; }

// Rows [y0, y1) of the w x h frame a (a slice: lhsight scans a frame a few rows at a time between polls). Spots go to
// out, 5 ints each: x and y in pixels * 10 (pixel centres at +5, like lhsight's), pixels of the dot (its 3x3 ones at
// least d/2 over the ring), peak, contrast (peak - ring). n: spots already in out; at most max; past that, a spot
// replaces the weakest when it stands out more. flag: w bytes of scratch. Returns the new count.
EXPORT int front_scan(const u8 *a, int w, int h, int y0, int y1, int d, int r, int floor, int *out, int n, int max,
                      u8 *flag) {
  int e = (r * 7071 + 5000) / 10000;
  if (y0 < r) y0 = r;
  if (y1 > h - r) y1 = h - r;
  for (int y = y0; y < y1; y++) {
    const u8 *c = a + y * w, *up = c - r * w, *dn = c + r * w, *ue = c - e * w, *de = c + e * w, *u1 = c - w, *d1 = c + w;
    u8 any = 0;
    // every pixel at once, without branches (vectorised: ~6.5 ms a 1280x1024 frame on the Quest Pro)
    for (int x = r; x < w - r; x++) {
      u8 v = c[x];
      u8 m = mx(mx(mx(c[x - r], c[x + r]), mx(up[x], dn[x])), mx(mx(ue[x - e], ue[x + e]), mx(de[x - e], de[x + e])));
      u8 nb = mx(mx(mx(c[x - 1], c[x + 1]), mx(u1[x], d1[x])), mx(mx(u1[x - 1], u1[x + 1]), mx(d1[x - 1], d1[x + 1])));
      short dv = (short)v - (short)m;
      u8 ok = (u8)((v >= floor) & (v >= nb) & (dv >= d));
      flag[x] = ok;
      any |= ok;
    }
    if (!any) continue;
    for (int x = r; x < w - r; x++) {
      if (!flag[x]) continue;
      int v = c[x];
      int m = mx(mx(mx(c[x - r], c[x + r]), mx(up[x], dn[x])), mx(mx(ue[x - e], ue[x + e]), mx(de[x - e], de[x + e])));
      int con = v - m, half = m + d / 2, sw = 0, sx = 0, sy = 0, np = 0;
      for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
          int p = c[dy * w + x + dx], wt = p - m;
          if (wt <= 0) continue;
          sw += wt;
          sx += wt * ((x + dx) * 10 + 5);
          sy += wt * ((y + dy) * 10 + 5);
          np += p >= half;
        }
      int x10 = sx / sw, y10 = sy / sw;
      // a plateau (equal neighbours) gives several candidates: one spot within 3 px, the one that stands out most
      int dup = -1;
      for (int j = n - 1; j >= 0 && out[j * 5 + 1] >= y10 - 30; j--)
        if (out[j * 5] - x10 <= 30 && x10 - out[j * 5] <= 30) { dup = j; break; }
      if (dup >= 0) {
        if (con <= out[dup * 5 + 4]) continue;
      } else if (n < max) {
        dup = n++;
      } else {
        int lo = 0;
        for (int j = 1; j < n; j++)
          if (out[j * 5 + 4] < out[lo * 5 + 4]) lo = j;
        if (con <= out[lo * 5 + 4]) continue;
        dup = lo;
      }
      int *o = out + dup * 5;
      o[0] = x10; o[1] = y10; o[2] = np; o[3] = v; o[4] = con;
    }
  }
  return n;
}
