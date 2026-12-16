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

// Thresholds for the tick measurement: outside these values the recorded ticks
// are missing, too close together, or too far apart for their spacing to be a
// usable estimate of the rendered frame time, so the level's time warp is used
// instead.
constexpr double kMinTickTime = 0.0001;
constexpr double kMinTickSpacing = 0.001;
// A spacing this long (in seconds) cannot describe the rendered frame rate. It
// comes from a player that was not simulating until this frame - the second
// player at the start of a dual-mode segment, or one whose segment ended and
// restarted - or from a long hitch. Such a spacing implies a time scale near
// zero, which would freeze the predicted movement for that frame.
constexpr double kMaxTickSpacing = 0.25;

// Window for a player whose previous physics tick started at previousTick and
// whose latest one started at lastTick, with tickSeconds of game time simulated
// between them. The spacing of the physics ticks is used to recover the time
// scale actually in effect (which differs from the level's time warp while the
// game catches up or runs slow), falling back to timeWarp when a tick has not
// been recorded, the spacing is outside kMinTickSpacing..kMaxTickSpacing, or
// the measurement is otherwise unusable.
inline Window playerWindow(double previousTick, double lastTick,
                           double tickSeconds, double timeWarp, double now) {
  double timeScale = timeWarp;
  if (previousTick > kMinTickTime && lastTick > previousTick &&
      tickSeconds > kMinTickTime) {
    const double spacing = lastTick - previousTick;
    if (spacing > kMinTickSpacing && spacing <= kMaxTickSpacing)
      timeScale = (tickSeconds / kFramesPerSecond) / spacing;
  }
  return makeWindow(lastTick, now, timeScale);
}

namespace detail {
// True when every command is usable as-is: a finite timestamp inside the open
// interval (start, end] and in non-decreasing order, which is what the game's
// own button queue provides. Ties keep their original order, matching the
// stable sort used by the general path.
template <typename Command>
bool orderedWithinWindow(const std::vector<Command> &commands, double start,
                         double end) {
  double previous = start;
  for (const auto &cmd : commands) {
    const double timestamp = cmd.m_timestamp;
    if (!std::isfinite(timestamp) || timestamp <= start || timestamp > end ||
        timestamp < previous)
      return false;
    previous = timestamp;
  }
  return true;
}

// Advances through commands that are already filtered and ordered.
template <typename Command, typename Advance, typename Apply>
void runOrdered(const std::vector<Command> &commands, double start, double end,
                double timeScale, Advance &advance, Apply &apply) {
  double current = start;
  for (const auto &cmd : commands) {
    if (cmd.m_timestamp > current)
      advance((cmd.m_timestamp - current) * timeScale * kFramesPerSecond);
    current = cmd.m_timestamp;
    apply(cmd);
  }
  if (end > current)
    advance((end - current) * timeScale * kFramesPerSecond);
}
} // namespace detail

// Commands at the same timestamp are all applied in their original order.
// Invalid timestamps are discarded before sorting so the comparator remains a
// strict weak ordering. The interval is open at start and closed at end.
// An ordered, already-filtered queue (the common case, since the game hands
// over its button queue in timestamp order) is consumed without copying or
// sorting it, which keeps the per-frame path allocation-free.
template <typename Command, typename Advance, typename Apply>
void runTimeline(const std::vector<Command> &commands, double start, double end,
                 double timeScale, bool quantize, Advance advance, Apply apply) {
  if (!std::isfinite(start) || !std::isfinite(end) || end < start ||
      !std::isfinite(timeScale) || timeScale <= 0.0)
    return;

  if (!quantize && detail::orderedWithinWindow(commands, start, end)) {
    detail::runOrdered(commands, start, end, timeScale, advance, apply);
    return;
  }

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
  detail::runOrdered(sorted, start, end, timeScale, advance, apply);
}
} // namespace prediction
