#include "prediction/safety.hpp"
#include "prediction/timeline.hpp"
#include "prediction/tree.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <random>
#include <vector>

struct Command {
  double m_timestamp;
  int id;
};

static void require(bool condition, int seed, const char *message) {
  if (!condition) {
    std::cerr << "Case " << seed << ": " << message << '\n';
    std::exit(1);
  }
}

static bool near(double a, double b, double tolerance = 1e-10) {
  return std::abs(a - b) <= tolerance * std::max({1.0, std::abs(a), std::abs(b)});
}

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

static void deviceCase(int seed) {
  // Simulate clock spacing at common and extreme FPS; these are not benchmarks
  // or claims that any particular device supports a given frame rate.
  constexpr int rates[] = {5, 15, 30, 60, 90, 120, 144, 240, 360, 1000, 10000};
  const double scale[] = {0.01, 0.25, 1.0, 4.0, 1000.0, 3e13, 1e300};
  const double start = seed % 2 ? 1.0 : 1000000.0;
  for (int fps : rates) {
    for (double warp : scale) {
      const double now = start + 1.0 / fps;
      auto window = prediction::makeWindow(start, now, warp);
      require(window.valid && window.end >= start && window.end <= now, seed,
              "invalid FPS window");
      require(window.seconds * warp * 60.0 <= 0.25 + 1e-12, seed,
              "rounded timestamp exceeded frame budget");
      require(window.seconds == window.end - start, seed,
              "inconsistent high-FPS interval");
    }
  }

  // Generate trees of various widths/depths and run the production traversal.
  std::mt19937 rng(static_cast<std::uint32_t>(seed + 1000));
  for (int i = 0; i < 20; ++i) {
    const int size = static_cast<int>(rng() % 24);
    const int count = static_cast<int>(rng() % 30) - 3;
    const int index = static_cast<int>(rng() % 30) - 3;
    const bool batchExpected = count >= 0 && count <= size;
    const bool cacheExpected = batchExpected && index >= 0 &&
                               (count >= index || count < size);
    require(prediction::collisionBatchFits(count, size) == batchExpected &&
            prediction::collisionCacheFits(count, index, size) == cacheExpected,
            seed, "collision array boundary classification");
  }
  std::vector<Node> nodes(1 + seed % 64);
  for (std::size_t i = 1; i < nodes.size(); ++i)
    nodes[rng() % i].children.push_back(&nodes[i]);
  std::vector<Node *> seen;
  std::size_t budget = nodes.size();
  require(walk(&nodes[0], budget, seen), seed, "valid tree rejected");
  require(seen.size() == nodes.size() && budget == 0, seed,
          "tree traversal missed or duplicated nodes");
  std::sort(seen.begin(), seen.end());
  require(std::adjacent_find(seen.begin(), seen.end()) == seen.end(), seed,
          "tree traversal repeated a node");
  if (nodes.size() > 1) {
    seen.clear();
    budget = nodes.size() - 1;
    require(!walk(&nodes[0], budget, seen), seed, "node budget not enforced");
  }
}

static void runCase(int seed) {
  deviceCase(seed);
  std::mt19937 random(static_cast<std::uint32_t>(seed));
  const double start = 10.0 + (seed % 31);
  const double scale = 0.25 * (1 + seed % 16);
  const double tick = 0.25 / 60.0 / scale;
  const double end = start + tick;
  std::vector<Command> inputs;
  // Include boundary events, repeated timestamps, non-finite timestamps,
  // events before and after the window, and randomized permutations.
  const double values[] = {start - tick, start, start + tick * 0.1,
                           start + tick * 0.5, start + tick * 0.5,
                           end, end + tick,
                           std::numeric_limits<double>::quiet_NaN(),
                           std::numeric_limits<double>::infinity()};
  for (int i = 0; i < 30; ++i)
    inputs.push_back({values[random() % (sizeof(values) / sizeof(values[0]))], i});
  std::shuffle(inputs.begin(), inputs.end(), random);

  for (bool quantize : {false, true}) {
    std::vector<std::pair<double, int>> expected;
    for (const auto &input : inputs) {
      double timestamp = input.m_timestamp;
      if (!std::isfinite(timestamp) || timestamp <= start || timestamp > end)
        continue;
      if (quantize) {
        // This generated window is one tick long, so the quantized midpoint
        // is the only valid bucket (an exact endpoint belongs to the next).
        double bucket = std::floor((timestamp - start) / tick);
        timestamp = start + (bucket + 0.5) * tick;
        if (!std::isfinite(timestamp) || timestamp > end)
          continue;
      }
      expected.emplace_back(timestamp, input.id);
    }
    std::stable_sort(expected.begin(), expected.end(), [](auto a, auto b) {
      return a.first < b.first;
    });

    std::vector<int> seen;
    std::vector<double> eventFrames;
    double frames = 0.0;
    bool validSteps = true;
    prediction::runTimeline(inputs, start, end, scale, quantize,
      [&](double dt) { validSteps &= std::isfinite(dt) && dt > 0.0; frames += dt; },
      [&](const Command &command) { seen.push_back(command.id); eventFrames.push_back(frames); });
    require(validSteps, seed, "invalid advance");
    require(seen.size() == expected.size(), seed, "wrong event count");
    for (std::size_t i = 0; i < seen.size(); ++i) {
      require(seen[i] == expected[i].second, seed, "event order differs");
      require(near(eventFrames[i], (expected[i].first - start) * scale * 60.0),
              seed, "event applied at wrong time");
    }
    require(near(frames, (end - start) * scale * 60.0), seed,
            "time was lost or simulated twice");
  }

  auto window = prediction::makeWindow(start, start + 10.0, scale);
  require(window.valid && window.end >= start && window.end <= start + tick + 1e-12,
          seed, "window was not bounded");
  require(window.timeScale == scale && near(window.seconds, window.end - start),
          seed, "window was inconsistent");
  auto backwards = prediction::makeWindow(start, start - 1, scale);
  require(backwards.valid && backwards.end == start && backwards.seconds == 0,
          seed, "backwards clock advanced time");
  for (double bad : {0.0, -1.0, std::numeric_limits<double>::infinity(),
                     std::numeric_limits<double>::quiet_NaN()}) {
    auto sanitized = prediction::makeWindow(start, start + 1, bad);
    require(sanitized.valid && sanitized.timeScale == 1.0, seed,
            "invalid scale was not sanitized");
  }
  auto invalid = prediction::makeWindow(start, std::numeric_limits<double>::quiet_NaN(), scale);
  require(!invalid.valid, seed, "invalid clock was accepted");
  int calls = 0;
  prediction::runTimeline(inputs, start, end, 0.0, false,
                          [&](double) { ++calls; }, [&](const Command &) { ++calls; });
  require(calls == 0, seed, "invalid timeline executed callbacks");
}

static void targetedCases() {
  require(prediction::queueWithinBudget(0) &&
          prediction::queueWithinBudget(prediction::kMaxQueuedCommands) &&
          !prediction::queueWithinBudget(prediction::kMaxQueuedCommands + 1),
          -1, "input queue budget boundary");
  std::vector<Node> deep(prediction::kMaxSnapshotNodes + 1);
  for (std::size_t i = 1; i < deep.size(); ++i)
    deep[i - 1].children.push_back(&deep[i]);
  std::vector<Node *> visited;
  std::size_t budget = prediction::kMaxSnapshotNodes;
  require(!walk(&deep[0], budget, visited) && visited.size() == prediction::kMaxSnapshotNodes,
          -1, "deep tree was not bounded");
  deep[prediction::kMaxSnapshotNodes - 1].children.clear();
  budget = prediction::kMaxSnapshotNodes;
  visited.clear();
  require(walk(&deep[0], budget, visited) && visited.size() == prediction::kMaxSnapshotNodes,
          -1, "maximum depth should not overflow the call stack");
  deep[2].children.push_back(&deep[0]);
  budget = prediction::kMaxSnapshotNodes;
  visited.clear();
  require(!walk(&deep[0], budget, visited), -1, "cycle was accepted");
  Node root, child;
  root.children = {&child, &child};
  budget = 8;
  visited.clear();
  require(!walk(&root, budget, visited), -1, "duplicate child was accepted");
  budget = 0;
  require(walk(static_cast<Node *>(nullptr), budget, visited), -1, "null root rejected");
  require(!walk(&root, budget, visited), -1, "zero-budget root accepted");

  require(prediction::collisionBatchFits(0, 0) &&
          prediction::collisionBatchFits(4, 4) &&
          !prediction::collisionBatchFits(5, 4) &&
          !prediction::collisionBatchFits(-1, 4), -1, "collision batch bounds");
  const int maxInt = std::numeric_limits<int>::max();
  require(prediction::collisionCacheFits(0, 0, 0) &&
          prediction::collisionCacheFits(2, 3, 3) &&
          !prediction::collisionCacheFits(3, 4, 3) &&
          !prediction::collisionCacheFits(4, 4, 3) &&
          !prediction::collisionCacheFits(-1, 0, 0) &&
          !prediction::collisionCacheFits(0, -1, 0) &&
          !prediction::collisionCacheFits(maxInt, maxInt, maxInt), -1,
          "collision cache bounds");
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const double inf = std::numeric_limits<double>::infinity();
  require(!prediction::makeWindow(nan, 1, 1).valid, -1, "NaN start accepted");
  require(!prediction::makeWindow(0, inf, 1).valid, -1, "infinite clock accepted");
  require(prediction::makeWindow(0, 1, 1e-300).valid, -1, "tiny scale rejected");
  require(prediction::makeWindow(0, 1, 1e300).valid, -1, "large scale rejected");

  std::vector<Command> simultaneous = {{0.005, 1}, {0.005, 2},
                                       {0, 3}, {0.01, 4}, {nan, 5}};
  std::vector<int> events;
  std::vector<double> when;
  double frames = 0;
  prediction::runTimeline(simultaneous, 0, 0.01, 1, false,
                          [&](double dt) { frames += dt; },
                          [&](const Command &cmd) {
                            events.push_back(cmd.id);
                            when.push_back(frames);
                          });
  require(events == std::vector<int>({1, 2, 4}), -1,
          "simultaneous or boundary inputs were lost or reordered");
  require(near(when[0], 0.3) && near(when[1], 0.3) && near(when[2], 0.6),
          -1, "incorrect explicit input timing");
  require(near(frames, 0.6), -1, "incorrect explicit total time");
  int calls = 0;
  prediction::runTimeline(simultaneous, 0, 0, 1, false,
                          [&](double) { ++calls; }, [&](const Command &) { ++calls; });
  require(calls == 0, -1, "zero-length timeline executed callbacks");
  prediction::runTimeline(simultaneous, 1, 0, 1, false,
                          [&](double) { ++calls; }, [&](const Command &) { ++calls; });
  require(calls == 0, -1, "reversed timeline executed callbacks");
}

// Recursively split the deterministic case range, exercising every leaf once.
static int runRange(int begin, int end) {
  if (end - begin == 1) {
    runCase(begin);
    return 1;
  }
  int middle = begin + (end - begin) / 2;
  return runRange(begin, middle) + runRange(middle, end);
}

int main() {
  auto started = std::chrono::steady_clock::now();
  targetedCases();
  int count = runRange(0, 1000);
  auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - started);
  std::cout << count << "/1000 timing and safety regression cases passed in "
            << elapsed.count() << " seconds\n";
}
