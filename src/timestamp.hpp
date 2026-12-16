#pragma once

#include <Geode/platform/cplatform.h>

#include <chrono>

using TimestampType = double;

#ifdef GEODE_IS_WINDOWS

#include <Geode/Geode.hpp>

inline LARGE_INTEGER freq = []() {
  LARGE_INTEGER f{};
  // A zero frequency would make every timestamp infinite and silently disable
  // prediction for the rest of the session, so treat it as unusable.
  if (!QueryPerformanceFrequency(&f) || f.QuadPart <= 0)
    f.QuadPart = 0;
  return f;
}();

inline TimestampType getCurrentTimestamp() {
  if (freq.QuadPart <= 0) {
    using Clock = std::chrono::steady_clock;
    return std::chrono::duration<TimestampType>(Clock::now().time_since_epoch())
        .count();
  }
  LARGE_INTEGER t{};
  QueryPerformanceCounter(&t);
  return static_cast<TimestampType>(t.QuadPart) /
         static_cast<TimestampType>(freq.QuadPart);
}

#elif defined(GEODE_IS_ANDROID)

#include <time.h>

inline TimestampType getCurrentTimestamp() {
  struct timespec now{};
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (double)now.tv_sec + ((double)now.tv_nsec / 1'000'000'000.0);
}

#elif defined(GEODE_IS_MACOS) || defined(GEODE_IS_IOS)

#include <time.h>

inline TimestampType getCurrentTimestamp() {
  return (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1'000'000'000.0;
}

#else

// Platforms without a dedicated clock (a native Linux build, for example) used
// to fail to link because no implementation existed at all. A steady clock in
// the same seconds domain keeps the timing logic usable there.
inline TimestampType getCurrentTimestamp() {
  using Clock = std::chrono::steady_clock;
  return std::chrono::duration<TimestampType>(Clock::now().time_since_epoch())
      .count();
}

#endif
