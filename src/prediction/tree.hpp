#pragma once

#include <cstddef>
#include <unordered_set>
#include <vector>

namespace prediction {
// Per-render safety budget, shared across all trees being snapshotted.
constexpr std::size_t kMaxSnapshotNodes = 4096;
constexpr std::size_t kMaxQueuedCommands = 64;
inline bool queueWithinBudget(std::size_t count) {
  return count <= kMaxQueuedCommands;
}

// Iterative DFS: the caller's enumerator invokes enqueue(child) and propagates
// false. Repeated nodes (including cycles) and exhausted budgets are rejected.
// A failed walk can have visited nodes: callers must discard the snapshot.
template <typename Node, typename Enumerate, typename Visit>
bool walkTree(Node *root, std::size_t &remaining, Enumerate enumerate,
              Visit visit) {
  if (!root)
    return true;
  std::unordered_set<Node *> seen;
  std::vector<Node *> pending;
  auto enqueue = [&](Node *node) {
    if (!node)
      return true;
    if (remaining == 0 || !seen.insert(node).second)
      return false;
    --remaining;
    pending.push_back(node);
    return true;
  };
  if (!enqueue(root))
    return false;
  while (!pending.empty()) {
    Node *node = pending.back();
    pending.pop_back();
    visit(node);
    if (!enumerate(node, enqueue))
      return false;
  }
  return true;
}
} // namespace prediction
