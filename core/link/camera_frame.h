// A camera frame as the headset part reports it in an F line.
#pragma once
#include <cstdint>
#include <vector>

namespace lhsync {

struct Spot {
  int x10 = 0, y10 = 0;  // px * 10, blob centre
  int npx = 0;           // pixels in the blob
  int peak = 0;          // brightest pixel, 0..255
  int contrast = 0;      // LHSync QPro, a front camera's dot: peak over the brightest of its surroundings
};

struct CameraFrame {
  int cam = 0;        // camera id
  unsigned seq = 0;   // frame counter of the camera
  int64_t t_us = 0;   // us, headset CLOCK_MONOTONIC: detection time, or exposure time (RigTraits::exact_time)
  int mean10 = 0;     // mean image brightness * 10
  int nblobs = -1;    // spot count the line announces; < 0: not a short frame (no spot list)
  std::vector<Spot> spots;  // the spots the line holds; at most nblobs
  // LHSync QPro: a front camera's short frame (a G line: "G cam k t_us mean nspots [x y npx peak contrast]..."), its
  // faint dots found by local contrast; sent only when the PC asked for the front cameras
  bool front = false;
};

}  // namespace lhsync
