# 2.3.9
- Added second-player extrapolation for two-player-mode levels: the second player is predicted whenever the game actually has two live players (a dual-mode segment, or a two-player level) instead of only when the game state reports dual mode. A fake second player is only created and linked while it can be used.
- Fixed the second player's prediction nearly freezing for a frame when a dual-mode segment starts after an earlier one (or after any long gap). Its recorded tick spacing then spans the part of the level where it was not simulating, which implied a near-zero time scale; a spacing longer than 0.25 s now falls back to the level's time warp. Covered by new regression cases.
- Fixed the iOS build failing to link. The camera-tween advance and a dormant collision helper referenced functions that the 2.2091 bindings only define for Windows and macOS (`GJGameState::updateTweenActions`, `PlayerObject::updateCollide`); iOS now extrapolates the camera from the current tween values. The iOS job also builds on the current macOS image, and a failing build republishes its first errors as check annotations.
- Fixed `phys::startDashing` dereferencing a missing player or dash ring, which arrive as hook arguments, and `phys::stopDashing` dereferencing a missing player. Both now match `ringJump`'s guards.

# 2.3.8
- Fixed the teleport path writing through a fabricated `PlayerObject*` (the layer's variance table plus an offset) when a teleport arrived without a player: prediction could corrupt unrelated layer memory. A teleport without a player now does nothing.
- Fixed `getGroup` reading the level's group table with `std::vector::at`, which threw out of the render hook (and terminated the game) for a group id the table does not have; it now reports no group instead. A missing group dictionary is tolerated, and the teleport caller no longer dereferences a missing group.
- Fixed `flipGravity` dereferencing all four collision logs of the player that flipped. The render path already treats them as optional for both players, so clearing them is now guarded the same way.
- Fixed the middleground's own camera state (position, scale, rotation, ground offset and show flags) being left at the extrapolated values after rendering while its sprites were restored. It is snapshotted and restored with the same identity check as the ground layers.

# 2.3.7
- Optimized the render path: the scene snapshot no longer allocates per node, so the worst-case snapshot walk is roughly 9x cheaper.
- Snapshot records and queued inputs are reused between frames instead of being allocated every frame.
- An already ordered, in-window input queue is now consumed without copying or sorting it, roughly halving the per-frame timeline cost.
- Camera tweens are filtered in place and the game state is restored by move instead of a second full copy each frame.
- Restoring the scene now skips nodes that rendering did not touch, and nodes are no longer cast to `CCRGBAProtocol` twice.
- Removed unused player-rect queries and hoisted invariant lookups out of the per-object collision loop.
- Added a prediction-path micro-benchmark (`tests/benchmark.sh`) and regression tests for the ordered-input and reused-scratch paths.
- Fixed player 2's extrapolation being corrupted by any other `PlayerObject` the layer updates: only the layer's own two players feed the timing state now.
- Fixed stale step counts after a frame that bypassed prediction (soft toggle, platformer mode), which dropped the next `prevTime` and skewed the time-scale estimate.
- Fixed both players and the camera being extrapolated from three separate clock readings within one frame; a single reading is shared and the time-scale/window math lives in one tested helper.
- Fixed fake players being released without being detached from the layer, which left an orphaned child node behind.
- Fixed the fake player's ring array going stale (or missing) when the real player has no touching rings, and `ringJump` no longer dereferences a missing array or a missing game layer.
- Fixed unconditional dereferences in `phys::flipGravity` (missing game layer, level settings, or the other fake player).
- Fixed `timestamp.hpp` failing to link on platforms without a dedicated clock, and made a failed performance-counter query fall back instead of dividing by zero.

# 2.3.6
- Fixed some levels not working correctly

# 2.3.4
- Removed shared memory reading
- Various bug fixes

# 2.3.3
- Keybind support for Linux

# 2.3.2
- Fixed D-block issue (again)

# 2.3.1
- Fixed D-block issue

# 2.3.0
- wine workaround

# 2.2.13
- Fixed a bug where the ground (or parts of it) would occasionally disappear or fade out permanently during gameplay. (probably; I can't test this because this bug is very rare)

# 2.2.12
- Fixed a bug where objects remained visually flipped (X-flipped) in place after exiting a mirror portal.
- Improved rendering stability and fixed potential visual glitches.

# 2.2.11
- Fixed player model jittering or falling through flat blocks.
- Fixed wall-climbing and corner clipping bugs.
- Fixed game lag and memory leaks (wave trails/particles accumulating) when dying or restarting.
- Added support for the game's native Click Between Steps (CBS) input setting during frame extrapolation.
- Fixed extrapolation state not resetting properly when loading from checkpoints in practice mode.
- Fixed fake player freezing in narrow corridors (such as D-block slides) and during attempts due to desynchronized position/lastPosition variables and un-cleared collision log dictionaries.

# 2.2.10
- Fixed a bug where the screen would shake infinitely upon actual player death by restoring the `!dead` (checking only `m_isDead` flag) checks to the extrapolation triggers.

# 2.2.9
- Fixed a game crash (Access Violation / DEP violation at 0x0) occurring during `MyBGL::visit` when trying to restore positions of ground child nodes that were deleted during standard visit traversal by implementing an active-tree validation check.

# 2.2.8
- Fixed a bug where crashing under Noclip (especially in Wave mode) would permanently disable extrapolation for the rest of the attempt.
- implemented explicit copying of special block states (D-blocks, J-blocks, H-blocks, force blocks) and dash attributes during player state synchronization to natively support Wave sliding and other gameplay elements.

# 2.2.7
- Expanded camera trigger extrapolation to include Static Camera, Camera Zoom, Camera Target, Gameplay Offset, and auxiliary target follow triggers.
- Fully restored all modified camera states in SafeGameState to prevent state pollution.
- Fixed a game freeze bug caused by division-by-near-zero in Player 1's extrapolation timeScale calculation.
- Fixed player interpolation stutter/freeze under Noclip mode when clipping inside solid blocks or passing through walls.
- Bypassed player simulation halts at wall impacts by enabling `ignoreDamage` natively during extrapolation.

# 2.2.6
- Fixed physics-affecting camera tween bugs that caused object misalignments.
- Fixed temporary blur/shader effect glitches occurring on restarting attempts.
- Fixed practice mode and startpos input buffering/hold click bugs by preserving queued inputs across attempts.

# 2.2.5
- Fixed game crashes occurring when resetting levels, players dying, or changing Startpos.

# 2.2.4
- Added extrapolation for camera offset and zoom triggers and etc.

# 2.2.3
- Fixed stuck input (autojump/remains pressed) bugs when resetting/restarting levels.
- Disabled player rotation extrapolation entirely to prevent bugs.

# 2.2.2
- Optimized and cleaned up internal extrapolation code.

# 2.2.1
- Fixed mirror portal issue (probably).
- Fixed player stuttering/jittering under low game speed warp settings (e.g. 0.25x).

# 2.2.0
- Fixed camera trigger overshooting by calling actual game's updateCamera function and restoring state in physics tick.
- Fixed player overshooting when player hits speed portals.

# 2.1.1
- Fixed a crash on level reset by reusing fake player objects instead of recreating them.

# 2.1.0
- Fixed ground layer position offset issue during camera y-axis interpolation.
- Fixed memory leak of fake players causing FPS drops over time.

# 2.0.11
- Added camera zoom extrapolation
- Modified soft toggle to disable all hooks

# 2.0.10
- Disabled visual extrapolation in Platformer mode.

# 2.0.9
- Added cheat tags because it could be considered a cheat on leaderboards or forums.

# 2.0.8
- changed fake player's parent to 'this'
- blocked extrapolation in editor

# 2.0.7
- Fixed the issue where the object activation state was determined by the fake player.

# 2.0.6
- added simulation for orbs, gravity portals, etc.

# 2.0.5
- fixed an issue where P2 was simulated when not in Dual Mode
- fixed an issue in MegaHack where fakeplayer was judged to be dead and hitboxes were displayed (probably)

# 2.0.3
- Support cross-platform
- Better rotation extrapolation

# 2.0.2
- Solved the problem where simulations affected actual physics.
- Fixed the issue where fake player death triggered MegaHack's death detector.

# 2.0.1
- Changed to use Silicate's physics simulation logic (to avoid affecting actual game physics)

# 2.0.0
- Refactored to mimic actual game physics (Most accurate frame extrapolation ever)

# 1.0.6
- Added soft-toggle setting

# 1.0.5
- Various optimizations

# 1.0.4
- Fixed the issue where getSettingValue was being called unnecessarily many times.

# 1.0.2
- optimized

# 1.0.0
- Initial release
