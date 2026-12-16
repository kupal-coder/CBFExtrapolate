# Agent guide

## Project overview

CBF Extrapolate is a C++23 [Geode](https://geode-sdk.org/) mod for Geometry Dash. It predicts player movement during rendering to smooth the visuals; it must not change actual gameplay physics, hitboxes, inputs, or object activation. Click-Between-Frames (CBF) is optional, not a prerequisite. `mod.json` declares Geode 6.0.0, Geometry Dash 2.2091, supported platforms, optional dependencies, and the `soft-toggle` setting.

## Code map

- `src/main.cpp`: Geode hooks and the render-time extrapolation lifecycle. `MyBGL::update` records simulation timing; `MyBGL::visit` creates/synchronizes fake players, simulates pending inputs and collisions, temporarily applies visual positions and camera changes, renders, and restores state. Other hooks route fake-player physics and suppress effects or deaths during prediction. PlayLayer reset hooks clear tracked player state.
- `src/physics/`: prediction-specific collision, player, gravity, game-layer, and object helpers in namespace `phys`. These reproduce or adapt game behavior for fake players.
- `src/bot/` and `src/trajectory/`: lightweight compatibility scaffolding and fake-player/activation tracking. Several bot and trajectory methods intentionally return fixed values; they are not a complete bot implementation. `src/replay/system.hpp` is currently empty apart from its include guard.
- `src/prediction/timeline.hpp`, `src/prediction/tree.hpp`, and `src/prediction/safety.hpp`: SDK-independent timing, input scheduling, bounded iterative scene traversal, and safety budgets covered by the standalone regression suite. The traversal keeps its visited set in a flat open-addressed table and its stack in a reused thread-local buffer (nested walks fall back to a stack buffer), and the timeline consumes an already ordered, in-window queue without copying or sorting it, so a rendered frame performs no per-node or per-frame bookkeeping allocation.
- `src/timestamp.hpp`: platform-specific monotonic timestamps for Windows, Android, macOS, and iOS, with a `std::chrono::steady_clock` fallback elsewhere. Keep input and simulation timing in compatible units and clock domains.
- `CMakeLists.txt`: recursively includes `src/*.cpp`, builds a shared library, and delegates mod setup to the Geode SDK. `.github/workflows/multi-platform.yml` builds Windows, macOS, iOS, Android32, and Android64, and packages release artifacts.

## Build and verification

- Use a supported Geode development environment and a C++23 compiler. Set `GEODE_SDK` to the Geode SDK directory. Configure with `cmake -S . -B build` and build with `cmake --build build --config Release`, supplying the platform toolchain or generator required by Geode. Native Linux is not in the CI matrix; `timestamp.hpp` falls back to `std::chrono::steady_clock` where no dedicated clock exists, but do not assume a native Linux build is supported.
- Multi-platform build CI runs on manual dispatch and tag pushes; timing-test CI also runs on pushes and pull requests. Build CI uses `geode-sdk/build-geode-mod@main` and combines platform builds into `.geode` artifacts.
- Run `tests/run.sh` for 1,000 deterministic, recursively enumerated timing and safety regression cases without the SDK. FPS and device constraints are simulated, not hardware benchmarks. These do not test Geode hooks or game physics. `tests/benchmark.sh` measures the same SDK-independent path (timeline and snapshot walk); it is a tool for spotting regressions, not a gate, and is deliberately not part of CI. When a supported SDK/game environment is available, build and test in game; otherwise report what could not be verified and why. For runtime changes, check normal and dual play, relevant game modes, collisions/slopes, portals, rings and gravity, input timing with and without CBF, pause/reset/checkpoint/death, and camera/ground behavior as applicable. Check that soft-toggle bypasses the feature and that platformer play remains unaffected.

## Change safety

- Preserve the separation between fake prediction and real gameplay. Route fake-player interactions through the existing guards and helpers; do not allow predicted deaths, effects, triggers, or activations to leak into the real game.
- Timing lives in `prediction/timeline.hpp`. `prediction::playerWindow` derives a player's window from its recorded ticks and is the only place the time-scale formula should be duplicated; read the clock once per rendered frame so both players and the camera predict to the same instant. Only the layer's own `m_player1`/`m_player2` may write `PlayerState`.
- When modifying `visit`, pair temporary player, camera, node, ground, game-state, and global-flag changes with restoration after rendering. Consider early returns and both players. Fake players are retained and cleaned up through `Fields`/`cleanUpFakePlayer`; keep trajectory references consistent with their lifetime.
- Respect existing hook priorities, the soft-toggle pass-through, optional CBF integration, and the pause, flip, and platformer exclusions unless the task explicitly changes them. Test behavior both with and without optional mods when relevant.
- Keep the render path allocation-free per frame. `MyBGL::visit` reuses its snapshot buffers, pending-input buffers, and the traversal scratch storage; do not reintroduce per-frame vectors, per-node hash containers, or a second copy of the game state. Compare against `tests/benchmark.sh` when touching the prediction headers.
- Follow the surrounding C++ style and keep changes focused. Update `mod.json`, user-facing docs, or the changelog only when the change calls for it. Avoid committing generated build outputs or SDK files.
