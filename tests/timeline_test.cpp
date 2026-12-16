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

// The window for a player is derived once per frame from the spacing of its
// physics ticks; a degenerate measurement must fall back to the time warp
// instead of producing an unusable window.
static void playerWindowCases() {
  // Tick spacing of 10 ms with 0.6 of a render tick's worth of game time
  // simulated in between implies a time scale of 1.0, not the level's 4x warp.
  auto measured = prediction::playerWindow(1.000, 1.010, 0.6, 4.0, 1.014);
  require(measured.valid, -1, "measured window rejected");
  require(near(measured.timeScale, 1.0), -1,
          "time scale was not recovered from tick spacing");
  require(near(measured.seconds, 0.004) && near(measured.end, 1.014), -1,
          "measured window covered the wrong interval");
  require(measured.seconds * measured.timeScale * prediction::kFramesPerSecond <=
              prediction::kMaxFrames + 1e-12,
          -1, "measured window exceeded the frame budget");

  const double nan = std::numeric_limits<double>::quiet_NaN();
  struct Fallback {
    double previousTick;
    double lastTick;
    double tickSeconds;
    double warp;
    const char *reason;
  };
  const Fallback fallbacks[] = {
      {0.0, 1.0, 0.6, 2.0, "missing previous tick"},
      {1.0, 1.0, 0.6, 2.0, "repeated tick"},
      {2.0, 1.0, 0.6, 2.0, "backwards tick"},
      {1.0, 1.010, 0.0, 2.0, "no simulated time"},
      {1.0, 1.010, -0.5, 2.0, "negative simulated time"},
      {1.0, 1.0005, 0.6, 2.0, "ticks too close together"},
      {nan, 1.010, 0.6, 2.0, "non-finite previous tick"},
  };
  for (const auto &fallback : fallbacks) {
    auto window = prediction::playerWindow(fallback.previousTick,
                                           fallback.lastTick, fallback.tickSeconds,
                                           fallback.warp, 2.0);
    require(window.valid && near(window.timeScale, fallback.warp), -1,
            fallback.reason);
    require(window.seconds * window.timeScale *
                    prediction::kFramesPerSecond <=
                prediction::kMaxFrames + 1e-12,
            -1, "fallback window exceeded the frame budget");
  }

  // The second player only starts ticking when a dual-mode segment begins (or
  // when an earlier one restarts), so its first recorded spacing spans the part
  // of the level where it was not simulating. Measuring that spacing would
  // imply a time scale near zero and freeze the prediction for that frame, so
  // the level's time warp is used instead.
  for (auto [previousTick, lastTick] : {std::pair{5.0, 40.0},
                                        std::pair{40.0, 41.0}}) {
    auto window = prediction::playerWindow(previousTick, lastTick, 0.6, 1.5,
                                           lastTick + 0.004);
    require(window.valid && near(window.timeScale, 1.5), -1,
            "stale tick spacing was measured");
    require(window.seconds * window.timeScale * prediction::kFramesPerSecond <=
                prediction::kMaxFrames + 1e-12,
            -1, "stale spacing window exceeded the frame budget");
  }

  // Spacing inside the bound is still measured, including the slowest frame the
  // suite simulates and the bound itself.
  auto slowFrame = prediction::playerWindow(1.0, 1.2, 0.6, 2.0, 1.204);
  require(slowFrame.valid && near(slowFrame.timeScale, 0.05), -1,
          "in-bound tick spacing was not measured");
  auto atBound = prediction::playerWindow(1.0, 1.25, 0.6, 2.0, 1.254);
  require(atBound.valid &&
              near(atBound.timeScale,
                   (0.6 / prediction::kFramesPerSecond) /
                       prediction::kMaxTickSpacing),
          -1, "tick spacing at the bound was not measured");

  // An unusable time warp is sanitized rather than propagated.
  for (double warp : {0.0, -3.0, nan}) {
    auto window = prediction::playerWindow(0.0, 1.0, 0.6, warp, 1.001);
    require(window.valid && window.timeScale == 1.0, -1,
            "invalid time warp was not sanitized");
  }

  // The shared clock reading used by both players and the camera must land on
  // the same instant, and a clock that has not advanced yields no window.
  auto stalled = prediction::playerWindow(1.0, 1.01, 0.6, 1.0, 1.01);
  require(stalled.valid && stalled.seconds == 0.0 && stalled.end == 1.01, -1,
          "stalled clock advanced time");
  auto invalid = prediction::playerWindow(1.0, 1.01, 0.6, 1.0, nan);
  require(!invalid.valid, -1, "non-finite clock was accepted");
}

// The ordered, in-window queue the game hands over each frame takes the
// allocation-free path. It must behave exactly like the filter-and-sort path,
// including ties, boundary timestamps, and rejected timestamps.
static void orderedFastPathCases() {
  const double start = 1.0;
  const double end = 1.012;
  std::vector<Command> ordered = {{1.002, 1}, {1.004, 2}, {1.004, 3},
                                  {1.006, 4}, {1.012, 5}};
  // Prepend a timestamp the interval must reject: this forces the copy and
  // sort path for the same commands.
  std::vector<Command> unfiltered = ordered;
  unfiltered.insert(unfiltered.begin(), {start - 0.001, 99});

  for (bool quantize : {false, true}) {
    std::vector<int> fastEvents;
    std::vector<double> fastWhen;
    double fastFrames = 0;
    prediction::runTimeline(ordered, start, end, 1, quantize,
                            [&](double dt) { fastFrames += dt; },
                            [&](const Command &cmd) {
                              fastEvents.push_back(cmd.id);
                              fastWhen.push_back(fastFrames);
                            });
    std::vector<int> slowEvents;
    std::vector<double> slowWhen;
    double slowFrames = 0;
    prediction::runTimeline(unfiltered, start, end, 1, quantize,
                            [&](double dt) { slowFrames += dt; },
                            [&](const Command &cmd) {
                              slowEvents.push_back(cmd.id);
                              slowWhen.push_back(slowFrames);
                            });
    require(fastEvents == slowEvents, -1, "ordered path changed event order");
    require(near(fastFrames, slowFrames), -1,
            "ordered path simulated a different amount of time");
    require(fastEvents.size() == ordered.size(), -1,
            "ordered path dropped an in-window command");
    for (std::size_t i = 0; i < fastWhen.size(); ++i)
      require(near(fastWhen[i], slowWhen[i]), -1,
              "ordered path applied an event at the wrong time");
    require(near(fastFrames, 0.72), -1, "ordered path lost time");
  }

  // Same timestamp: the fast path keeps the original order (stable sort).
  std::vector<Command> ties = {{1.004, 7}, {1.004, 8}, {1.004, 9}};
  std::vector<int> tieEvents;
  prediction::runTimeline(ties, start, end, 1, false, [](double) {},
                          [&](const Command &cmd) { tieEvents.push_back(cmd.id); });
  require(tieEvents == std::vector<int>({7, 8, 9}), -1,
          "ordered path reordered simultaneous commands");

  // A descending queue is not ordered, so it must fall back to sorting.
  std::vector<Command> reversed = {{1.010, 3}, {1.006, 2}, {1.002, 1}};
  std::vector<int> reversedEvents;
  double reversedFrames = 0;
  prediction::runTimeline(reversed, start, end, 1, false,
                          [&](double dt) { reversedFrames += dt; },
                          [&](const Command &cmd) { reversedEvents.push_back(cmd.id); });
  require(reversedEvents == std::vector<int>({1, 2, 3}), -1,
          "unordered queue was not sorted");
  require(near(reversedFrames, 0.72), -1, "unordered queue lost time");
}

// The traversal buffers are reused between walks, so a rejected walk must not
// leave state behind for the next one, and nested walks must stay independent.
static void scratchReuseCases() {
  std::vector<Node> nodes(32);
  for (std::size_t i = 1; i < nodes.size(); ++i)
    nodes[(i - 1) / 3].children.push_back(&nodes[i]);

  std::vector<Node *> first;
  std::size_t budget = nodes.size();
  require(walk(&nodes[0], budget, first), -1, "initial walk failed");
  require(first.size() == nodes.size(), -1, "initial walk missed nodes");

  // Cycle: the walk is rejected after part of the tree has been visited.
  nodes.back().children.push_back(&nodes[1]);
  std::vector<Node *> rejected;
  budget = nodes.size() + 8;
  require(!walk(&nodes[0], budget, rejected), -1, "cycle was accepted");
  nodes.back().children.clear();

  std::vector<Node *> again;
  budget = nodes.size();
  require(walk(&nodes[0], budget, again), -1, "walk after rejection failed");
  require(again.size() == first.size(), -1, "walk after rejection saw stale state");
  std::sort(again.begin(), again.end());
  std::sort(first.begin(), first.end());
  require(again == first, -1, "walk after rejection visited different nodes");

  // A zero-budget rejection must not disturb the following walk either.
  budget = 0;
  rejected.clear();
  require(!walk(&nodes[0], budget, rejected), -1, "zero budget was accepted");
  budget = nodes.size();
  again.clear();
  require(walk(&nodes[0], budget, again), -1, "walk after zero budget failed");
  require(again.size() == nodes.size(), -1,
          "walk after zero budget visited stale nodes");

  // Nested walk from inside a visitor: both walks stay complete and correct.
  Node innerRoot;
  std::vector<Node> inner(8);
  innerRoot.children.push_back(&inner[0]);
  for (std::size_t i = 1; i < inner.size(); ++i)
    inner[i - 1].children.push_back(&inner[i]);
  const std::size_t innerNodeCount = inner.size() + 1;

  auto countNodes = [](Node *root) {
    std::size_t localBudget = prediction::kMaxSnapshotNodes;
    std::vector<Node *> visited;
    if (!prediction::walkTree(
            root, localBudget,
            [](Node *node, auto enqueue) {
              for (auto child : node->children)
                if (!enqueue(child)) return false;
              return true;
            },
            [&](Node *node) { visited.push_back(node); }))
      return std::size_t{0};
    return visited.size();
  };

  std::vector<Node *> outer;
  bool nestedComplete = true;
  budget = nodes.size();
  require(prediction::walkTree(
              &nodes[0], budget,
              [](Node *node, auto enqueue) {
                for (auto child : node->children)
                  if (!enqueue(child)) return false;
                return true;
              },
              [&](Node *node) {
                outer.push_back(node);
                if (countNodes(&innerRoot) != innerNodeCount)
                  nestedComplete = false;
              }),
          -1, "nested walk rejected");
  require(outer.size() == nodes.size(), -1, "nested walk lost outer nodes");
  require(nestedComplete, -1, "nested walk visited incomplete inner trees");
  require(countNodes(&innerRoot) == innerNodeCount, -1,
          "walk after nested walk visited stale nodes");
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
  playerWindowCases();
  orderedFastPathCases();
  scratchReuseCases();
  int count = runRange(0, 1000);
  auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - started);
  std::cout << count << "/1000 timing and safety regression cases passed in "
            << elapsed.count() << " seconds\n";
}
