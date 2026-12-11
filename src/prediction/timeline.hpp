#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

// Timing logic shared by the renderer and the standalone regression tests.
namespace prediction {
constexpr double kMaxFrames = 0.25;
constexpr double kFramesPerSecond = 60.0;

struct Window {
  double end;
  double seconds;
  double timeScale;
  bool valid;
};

inline Window makeWindow(double last, double now, double timeScale) {
  if (!std::isfinite(last) || !std::isfinite(now))
    return {last, 0.0, 1.0, false};
  if (!std::isfinite(timeScale) || timeScale <= 0.0)
    timeScale = 1.0;
  const double elapsed = std::max(0.0, now - last);
  const double limit = (kMaxFrames / kFramesPerSecond) / timeScale;
  const double seconds = std::min(elapsed, limit);
  double end = last + seconds;
  if (!std::isfinite(end))
    return {last, 0.0, timeScale, false};
  // Adding a very small interval to a large clock can round upward by an
  // entire ULP, exceeding the simulation budget by an arbitrary amount.
  // Fall back toward the last tick rather than simulate that extra time.
  if (end - last > limit || end > now)
    end = std::nextafter(end, last);
  if (end < last)
    end = last;
  return {end, end - last, timeScale, true};
}

// Commands at the same timestamp are all applied in their original order.
// Invalid timestamps are discarded before sorting so the comparator remains a
// strict weak ordering. The interval is open at start and closed at end.
template <typename Command, typename Advance, typename Apply>
void runTimeline(const std::vector<Command> &commands, double start, double end,
                 double timeScale, bool quantize, Advance advance, Apply apply) {
  if (!std::isfinite(start) || !std::isfinite(end) || end < start ||
      !std::isfinite(timeScale) || timeScale <= 0.0)
    return;

  std::vector<Command> sorted;
  sorted.reserve(commands.size());
  const double step = (kMaxFrames / kFramesPerSecond) / timeScale;
  for (auto cmd : commands) {
    if (!std::isfinite(cmd.m_timestamp) || cmd.m_timestamp <= start ||
        cmd.m_timestamp > end)
      continue;
    if (quantize && std::isfinite(step) && step > 0.0) {
      const double index = std::floor((cmd.m_timestamp - start) / step);
      cmd.m_timestamp = start + (index + 0.5) * step;
      if (!std::isfinite(cmd.m_timestamp) || cmd.m_timestamp > end)
        continue;
    }
    sorted.push_back(cmd);
  }
  std::stable_sort(sorted.begin(), sorted.end(),
                   [](const Command &a, const Command &b) {
                     return a.m_timestamp < b.m_timestamp;
                   });
  double current = start;
  for (const auto &cmd : sorted) {
    if (cmd.m_timestamp > current)
      advance((cmd.m_timestamp - current) * timeScale * kFramesPerSecond);
    current = cmd.m_timestamp;
    apply(cmd);
  }
  if (end > current)
    advance((end - current) * timeScale * kFramesPerSecond);
}
} // namespace prediction
