// Micro-benchmark for the SDK-independent prediction path. These numbers are
// per-call costs on one machine, not device guarantees; they are meant to catch
// regressions such as reintroducing a per-node allocation in the snapshot walk.
#include "prediction/safety.hpp"
#include "prediction/timeline.hpp"
#include "prediction/tree.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <random>
#include <utility>
#include <vector>

struct Command {
  double m_timestamp;
  int id;
};

struct Node {
  std::vector<Node *> children;
};

static bool walk(Node *root, std::size_t &budget, std::vector<Node *> &seen) {
  return prediction::walkTree(
      root, budget,
      [](Node *node, auto enqueue) {
        for (auto child : node->children)
          if (!enqueue(child)) return false;
        return true;
      },
      [&](Node *node) { seen.push_back(node); });
}

template <typename Measure>
static double measure(Measure measured, int iterations) {
  const auto started = std::chrono::steady_clock::now();
  for (int i = 0; i < iterations; ++i)
    measured();
  const auto elapsed = std::chrono::steady_clock::now() - started;
  return std::chrono::duration<double, std::nano>(elapsed).count() / iterations;
}

static void report(const char *label, double nanoseconds, const char *unit) {
  std::cout << std::left << std::setw(34) << label << std::fixed
            << std::setprecision(1) << std::setw(10) << nanoseconds << " ns"
            << unit << '\n';
}

int main() {
  std::cout << "prediction path micro-benchmark\n\n";

  // The frame's button queue: ordered and inside the prediction window, which
  // is what the game provides and what the allocation-free path handles.
  std::vector<Command> queue;
  for (int i = 0; i < static_cast<int>(prediction::kMaxQueuedCommands); ++i)
    queue.push_back({0.001 * (i + 1), i});
  std::vector<Command> shuffled = queue;
  std::mt19937 rng(7);
  std::shuffle(shuffled.begin(), shuffled.end(), rng);

  double frames = 0.0;
  auto advance = [&](double dt) { frames += dt; };
  auto apply = [&](const Command &command) { frames += command.id; };

  const int timelineRuns = 200000;
  report("runTimeline, ordered queue",
         measure([&] {
           prediction::runTimeline(queue, 0.0, 0.064, 1.0, false, advance,
                                   apply);
         }, timelineRuns),
         "/frame");
  report("runTimeline, unordered queue",
         measure([&] {
           prediction::runTimeline(shuffled, 0.0, 0.064, 1.0, false, advance,
                                   apply);
         }, timelineRuns),
         "/frame");
  report("runTimeline, quantized queue",
         measure([&] {
           prediction::runTimeline(queue, 0.0, 0.064, 1.0, true, advance,
                                   apply);
         }, timelineRuns),
         "/frame");

  // A scene tree that uses the whole snapshot budget, i.e. the worst case for
  // the three layer walks a rendered frame performs.
  std::vector<Node> nodes(prediction::kMaxSnapshotNodes);
  for (std::size_t i = 1; i < nodes.size(); ++i)
    nodes[(i - 1) / 4].children.push_back(&nodes[i]);
  std::vector<Node *> seen;
  seen.reserve(nodes.size());

  const int treeRuns = 2000;
  report("walkTree, full node budget",
         measure([&] {
           seen.clear();
           std::size_t budget = prediction::kMaxSnapshotNodes;
           if (!walk(&nodes[0], budget, seen))
             std::abort();
         }, treeRuns),
         "/walk");
  // The three layer walks a rendered frame performs, sharing the node budget.
  constexpr std::size_t perLayerBudget = prediction::kMaxSnapshotNodes / 3;
  const Node *layers[] = {&nodes[1], &nodes[2], &nodes[3]};
  report("snapshot: three layer walks",
         measure([&] {
           seen.clear();
           for (const Node *layer : layers) {
             std::size_t budget = perLayerBudget;
             if (!walk(const_cast<Node *>(layer), budget, seen) ||
                 seen.empty())
               std::abort();
           }
         }, treeRuns),
         "/frame");

  // Consume the results so nothing above can be optimized away.
  std::cout << "\nchecksum " << frames << ' ' << seen.size() << '\n';
}
