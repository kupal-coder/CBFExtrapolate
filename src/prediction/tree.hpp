#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace prediction {
// Per-render safety budget, shared across all trees being snapshotted.
constexpr std::size_t kMaxSnapshotNodes = 4096;
constexpr std::size_t kMaxQueuedCommands = 64;
inline bool queueWithinBudget(std::size_t count) {
  return count <= kMaxQueuedCommands;
}

// Open-addressed pointer set with linear probing. Snapshotting a scene tree
// used to insert every node into a std::unordered_set, which allocates a hash
// node per visited node; this keeps a single contiguous table instead, so the
// per-frame cost is a handful of probes over memory that stays hot.
class PointerSet {
public:
  // Returns false when the key was already present.
  bool insert(void *key) {
    if (!key)
      return false;
    if ((m_count + 1) * 4 > m_slots.size() * 3)
      grow();
    const std::size_t mask = m_slots.size() - 1;
    std::size_t slot = mix(reinterpret_cast<std::uintptr_t>(key)) & mask;
    while (void *existing = m_slots[slot]) {
      if (existing == key)
        return false;
      slot = (slot + 1) & mask;
    }
    m_slots[slot] = key;
    ++m_count;
    return true;
  }

  void clear() {
    if (m_count == 0)
      return;
    for (auto &slot : m_slots)
      slot = nullptr;
    m_count = 0;
  }

private:
  static constexpr std::size_t kInitialSlots = 64;

  // Splitmix-style mix. Pointers are aligned, so the low bits carry no
  // entropy; the shifts are valid for both 32-bit and 64-bit size_t.
  static std::size_t mix(std::uintptr_t value) {
    std::size_t key = static_cast<std::size_t>(value) >> 3;
    key ^= key >> 15;
    key *= static_cast<std::size_t>(0x2c1b3c6d57121b17ULL);
    key ^= key >> 13;
    return key;
  }

  void grow() {
    const std::size_t capacity =
        m_slots.empty() ? kInitialSlots : m_slots.size() * 2;
    std::vector<void *> slots(capacity, nullptr);
    const std::size_t mask = capacity - 1;
    for (void *key : m_slots) {
      if (!key)
        continue;
      std::size_t slot = mix(reinterpret_cast<std::uintptr_t>(key)) & mask;
      while (slots[slot])
        slot = (slot + 1) & mask;
      slots[slot] = key;
    }
    m_slots.swap(slots);
  }

  std::vector<void *> m_slots;
  std::size_t m_count = 0;
};

// Scratch storage reused between walks. A render frame performs one walk per
// snapshotted layer, so keeping the buffers alive removes the per-frame
// allocation and lets the table stay warm.
struct TreeWalkScratch {
  PointerSet seen;
  std::vector<void *> pending;
};

inline TreeWalkScratch &treeWalkScratch() {
  thread_local TreeWalkScratch scratch;
  return scratch;
}

// Nested walks (a visit callback that walks another tree) must not share
// scratch state, so the thread-local buffer is leased for the walk in progress
// and a stack-local buffer is used while it is busy.
inline bool &treeWalkBusy() {
  thread_local bool busy = false;
  return busy;
}

// Iterative DFS: the caller's enumerator invokes enqueue(child) and propagates
// false. Repeated nodes (including cycles) and exhausted budgets are rejected.
// A failed walk can have visited nodes: callers must discard the snapshot.
template <typename Node, typename Enumerate, typename Visit>
bool walkTree(Node *root, std::size_t &remaining, Enumerate enumerate,
              Visit visit) {
  if (!root)
    return true;

  TreeWalkScratch local;
  TreeWalkScratch *scratch = &local;
  bool &busy = treeWalkBusy();
  const bool acquired = !busy;
  if (acquired) {
    busy = true;
    scratch = &treeWalkScratch();
  }
  struct Release {
    bool *busy;
    ~Release() {
      if (busy)
        *busy = false;
    }
  } release{acquired ? &busy : nullptr};

  PointerSet &seen = scratch->seen;
  std::vector<void *> &pending = scratch->pending;
  seen.clear();
  pending.clear();

  auto enqueue = [&](Node *node) {
    if (!node)
      return true;
    if (remaining == 0 ||
        !seen.insert(const_cast<void *>(static_cast<const void *>(node))))
      return false;
    --remaining;
    pending.push_back(const_cast<void *>(static_cast<const void *>(node)));
    return true;
  };
  if (!enqueue(root))
    return false;
  while (!pending.empty()) {
    Node *node = static_cast<Node *>(pending.back());
    pending.pop_back();
    visit(node);
    if (!enumerate(node, enqueue))
      return false;
  }
  return true;
}
} // namespace prediction
