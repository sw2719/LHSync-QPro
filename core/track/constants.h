// Thresholds of the head pose history (core/track/pose_history.h).
#pragma once

namespace lhsync {

constexpr int kPosesKept = 1 << 17;  // head poses in the ring.
constexpr double kBreakSettle = 0.2;   // s. A jump of the pose stream is decided this long after it.
constexpr double kBreakSpan = 0.12;    // s. Head motion is measured this long before and after a jump.
constexpr double kBreakSlack = 0.05;   // s. A pose back near one of this long before a jump makes it a glitch.
constexpr double kBreakStall = 0.05;   // s. A gap between poses longer than this before a jump is a stall.
constexpr double kBreakBefore = 0.15;  // s. Stalls are looked for this long before a jump.
// LHSync QPro: a trickle, a run of poses each over kBreakStall after the one before it (a streamer whose stream is down
// sends a few nearly still poses a second: Virtual Desktop sent 5 a second for 88 s, then the head's real pose 0.56 m
// away). A jump at its end is measured against the whole run, not only the last gap; a run of kTrickleMin or longer
// that ends is a resumption (PoseHistory::last_resume). A run ends with kTrickleEndN poses in a row each within
// kBreakStall of the one before it (a stray pair inside a trickle doesn't end it).
constexpr double kTrickleMin = 1.0;  // s
constexpr int kTrickleEndN = 3;

}  // namespace lhsync
