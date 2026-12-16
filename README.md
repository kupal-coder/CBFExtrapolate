# CBF Extrapolate
Extrapolate the frame with CBF.

Some codes are based on [Click-Between-Frames](https://github.com/theyareonit/Click-Between-Frames) and [Silicate](https://git.silicate.dev/silicate/silicate).

<img src="logo.png" width="150" alt="the mod's logo" />

## What does this mod do?
This mod is essentially a "Visual-Only Physics Bypass". It has absolutely no effect on in-game hitboxes or physical gameplay; it simply extrapolates the player's position and rotation during rendering to make the movement look smoother.

The name "CBF Extrapolate" was chosen mostly to attract interest (as a bit of clickbait). Although it was designed to eliminate micro-stutters and maximize responsiveness when used together with Click-Between-Frames (CBF), CBF is not actually required—the mod functions perfectly fine on its own.

## How is it different from Mega Hack's interpolation?
Standard frame interpolation, such as Mega Hack's implementation, relies on simple linear extrapolation/interpolation which does not match actual game physics. This mod, however, runs real game physics updates on a fake player object during the rendering phase while incorporating CBF input timestamps. This ensures the visual movement matches actual gameplay physics, significantly reducing perceived latency and input delay.
## Development checks

The standalone prediction-timing regression suite needs a C++23 compiler but
not the Geode SDK or Geometry Dash:

```sh
tests/run.sh
```

It runs 1,000 deterministic cases, including input ordering, timestamp
boundaries, simulated FPS, resource budgets, and scene-tree traversal. It does not replace
building with Geode 6 or testing in Geometry Dash 2.2091, especially for hooks,
collisions, camera restoration, optional CBF integration, dual-mode segments,
and two-player mode.

The prediction path is also micro-benchmarked without the SDK. The benchmark
reports per-frame costs for the input timeline and the scene snapshot; timings
depend on the machine, so it is a tool rather than a pass/fail check:

```sh
tests/benchmark.sh
```

### Render-path allocation budget

A rendered frame must stay cheap: the snapshot walk reuses a flat pointer table
and a stack buffer, so it never allocates per node, and the snapshot records and
queued inputs are cleared and refilled instead of being allocated again. An
input queue that is already ordered and inside the prediction window is consumed
in place, without the copy and sort. Keep those invariants when editing
`src/prediction/` or `MyBGL::visit`; the benchmark above exists to catch a
regression such as a per-node container or a fresh vector per frame.

### Prediction safety limits and device/FPS considerations

These are conservative per-render work limits, **not** a supported-device list
or a frame-rate cap. When a limit is exceeded, the mod renders the normal game
frame instead of attempting a partial prediction; it tries again next frame.

- At most **4,096 scene nodes total** are snapshotted across the two ground
  layers and middleground. Traversal is iterative, detects cycles or duplicate
  nodes, and holds snapshot nodes alive until restoration. An incomplete
  snapshot is discarded before extrapolation starts.
- At most **64 queued input commands** are considered per rendered frame. A
  larger game input queue skips prediction for that frame. Normally the queue
  is much smaller; this avoids sorting and simulating an unbounded backlog.
- Prediction is capped to **0.25 game frames at 60 game frames per second**:
  approximately **4.167 ms of game time**, adjusted for time warp. Backwards,
  non-finite, and rounding-sensitive timestamps are guarded, as is a tick
  spacing longer than **0.25 s** (a player that only started simulating, such as
  the second player at the start of a dual-mode segment, or a hitch): the
  level's time warp is used for that frame instead of a meaningless time scale.
  A long frame or stall therefore does not cause an unlimited catch-up loop;
  visual smoothing may temporarily be reduced. This is not a change to the
  game's physics FPS.
- Prediction is bypassed while paused, flipping, or in platformer mode, or
  when the scene, object layer, or level settings are unavailable. The soft
  toggle also bypasses it. Null spawn-object collections, missing ring sprites,
  missing collision logs, invalid collision-array bounds, group ids outside the
  level's group table, and teleports without a player are all guarded in the
  prediction path.

The test suite simulates timestamp intervals from **5 to 10,000 FPS**, several
normal and extreme time scales, small resource budgets, 4,096-node depth,
cycles, duplicates, and queue-limit boundaries. These are synthetic tests, not
measurements on physical devices. The cost of a frame still depends on level
complexity, graphics settings, CPU/GPU, other mods, and OS; no FPS or crash-free
operation is guaranteed. Before release, build on each supported platform and
run the game on representative low-memory/low-end and high-refresh-rate devices,
including long play sessions, background/resume, pause/reset, dual play, dense
levels, and CBF enabled and disabled. Capture platform crash logs for any
failure.

For an Android 64-bit package without waiting for other platforms, run the
**Android 64-bit build** workflow from the Actions tab once the workflow is on
the default branch. Download its `CBFExtrapolate-android64` artifact and
extract the `.geode` file. GitHub requires you to sign in to download Actions
artifacts. The multi-platform workflow also packages successful builds if a
platform fails, but publishes tag releases only when every build succeeds.
