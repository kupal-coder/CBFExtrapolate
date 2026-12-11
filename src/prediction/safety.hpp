#pragma once

#include <cstddef>
#include <limits>

namespace prediction {
inline bool collisionBatchFits(int count, std::size_t size) {
  return count >= 0 && static_cast<std::size_t>(count) <= size;
}

// Validate counters before indexing or incrementing the game's collision cache.
inline bool collisionCacheFits(int count, int index, std::size_t size) {
  if (count < 0 || index < 0 || count == std::numeric_limits<int>::max() ||
      index == std::numeric_limits<int>::max() ||
      static_cast<std::size_t>(count) > size)
    return false;
  return count >= index || static_cast<std::size_t>(count) < size;
}
} // namespace prediction
