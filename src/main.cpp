#include "bot/bot.hpp"
#include "physics/collisions.hpp"
#include "physics/gjbasegamelayer.hpp"
#include "physics/player.hpp"
#include "prediction/timeline.hpp"
#include "prediction/tree.hpp"
#include "timestamp.hpp"
#include "trajectory/trajectory.hpp"
#include <Geode/Geode.hpp>
#include <Geode/binding/DashRingObject.hpp>
#include <Geode/binding/GJMGLayer.hpp>
#include <Geode/binding/GameManager.hpp>
#include <Geode/binding/LevelSettingsObject.hpp>
#include <Geode/binding/PauseLayer.hpp>
#include <Geode/modify/EnhancedGameObject.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/GJGroundLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PlayerObject.hpp>
#include <Geode/modify/RingObject.hpp>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

using namespace geode::prelude;

static bool g_softToggle = false;
static bool g_extrapolating = false;

static bool g_cbfSoftToggle = false;

$on_mod(Loaded) {
  g_softToggle = Mod::get()->getSettingValue<bool>("soft-toggle");
  listenForSettingChanges<bool>("soft-toggle",
                                [](bool value) { g_softToggle = value; });

  if (auto m = Loader::get()->getLoadedMod("syzzi.click_between_frames")) {
    g_cbfSoftToggle = m->getSettingValue<bool>("soft-toggle");
    listenForSettingChanges<bool>(
        "soft-toggle", [](bool value) { g_cbfSoftToggle = value; }, m);
  }
}

static void extrapolatePushButton(PlayerObject *player, PlayerButton button) {
  player->pushButton(button);
}

static void extrapolateReleaseButton(PlayerObject *player,
                                     PlayerButton button) {
  player->releaseButton(button);
}

// Timing of the real player's physics ticks, used to size the prediction
// window. Only the fields the window derivation needs are kept.
struct PlayerState {
  double lastTime = 0;
  double prevTime = 0;
  float lastDt = 0;
  int steps = 0;
};

static void syncFakePlayer(PlayerObject *fake, PlayerObject *real) {
  if (!fake || !real)
    return;
  fake->copyAttributes(real);

  fake->setPosition(real->getPosition());
  fake->setRotation(real->getRotation());
  fake->m_position = real->m_position;
  fake->m_positionX = real->m_positionX;
  fake->m_positionY = real->m_positionY;
  fake->m_unmodifiedPositionX = real->m_unmodifiedPositionX;
  fake->m_unmodifiedPositionY = real->m_unmodifiedPositionY;
  fake->m_lastPosition = real->m_lastPosition;
  fake->m_lastPortalPos = real->m_lastPortalPos;

  fake->m_yVelocity = real->m_yVelocity;
  fake->m_platformerXVelocity = real->m_platformerXVelocity;
  fake->m_xVelocityRelated = real->m_xVelocityRelated;
  fake->m_xVelocityRelated2 = real->m_xVelocityRelated2;
  fake->m_gravity = real->m_gravity;
  fake->m_gravityMod = real->m_gravityMod;
  fake->m_speedMultiplier = real->m_speedMultiplier;
  fake->m_playerSpeed = real->m_playerSpeed;
  fake->m_vehicleSize = real->m_vehicleSize;
  fake->m_isUpsideDown = real->m_isUpsideDown;
  fake->setFlipY(real->isFlipY());
  fake->setFlipX(real->isFlipX());

  fake->m_isOnGround = real->m_isOnGround;
  fake->m_isOnGround2 = real->m_isOnGround2;
  fake->m_isOnGround3 = real->m_isOnGround3;
  fake->m_isOnGround4 = real->m_isOnGround4;
  fake->m_isOnSlope = real->m_isOnSlope;
  fake->m_wasOnSlope = real->m_wasOnSlope;
  fake->m_slopeRotation = real->m_slopeRotation;
  fake->m_slopeAngle = real->m_slopeAngle;
  fake->m_slopeAngleRadians = real->m_slopeAngleRadians;
  fake->m_currentSlope = real->m_currentSlope;
  fake->m_currentPotentialSlope = real->m_currentPotentialSlope;
  fake->m_lastGroundObject = real->m_lastGroundObject;
  fake->m_preLastGroundObject = real->m_preLastGroundObject;
  fake->m_maybeLastGroundObject = real->m_maybeLastGroundObject;
  fake->m_collidingWithSlopeId = real->m_collidingWithSlopeId;
  fake->m_slopeFlipGravityRelated = real->m_slopeFlipGravityRelated;
  fake->m_potentialSlopeMap = real->m_potentialSlopeMap;

  fake->m_collidedObject = real->m_collidedObject;
  fake->m_collidingWithLeft = real->m_collidingWithLeft;
  fake->m_collidingWithRight = real->m_collidingWithRight;
  fake->m_isCollidingWithSlope = real->m_isCollidingWithSlope;
  fake->m_maybeIsColliding = real->m_maybeIsColliding;
  fake->m_maybeTouchedBreakableBlock = real->m_maybeTouchedBreakableBlock;
  fake->m_touchedPad = real->m_touchedPad;
  fake->m_isGoingLeft = real->m_isGoingLeft;
  fake->m_isSideways = real->m_isSideways;

  fake->m_lastCollisionBottom = real->m_lastCollisionBottom;
  fake->m_lastCollisionTop = real->m_lastCollisionTop;
  fake->m_lastCollisionLeft = real->m_lastCollisionLeft;
  fake->m_lastCollisionRight = real->m_lastCollisionRight;
  fake->m_collidedTopMinY = real->m_collidedTopMinY;
  fake->m_collidedBottomMaxY = real->m_collidedBottomMaxY;
  fake->m_collidedLeftMaxX = real->m_collidedLeftMaxX;
  fake->m_collidedRightMinX = real->m_collidedRightMinX;

  // Mirrored every frame: the simulation removes rings it consumes, so a stale
  // entry (or a stale array when the real player has none) would make the fake
  // player skip a ring or touch one it already used.
  fake->m_touchedRings = real->m_touchedRings;
  if (fake->m_touchingRings && fake->m_touchingRings != real->m_touchingRings) {
    fake->m_touchingRings->removeAllObjects();
    if (real->m_touchingRings) {
      for (unsigned int i = 0; i < real->m_touchingRings->count(); i++) {
        fake->m_touchingRings->addObject(
            real->m_touchingRings->objectAtIndex(i));
      }
    }
  }
  fake->m_touchedRing = real->m_touchedRing;
  fake->m_touchedCustomRing = real->m_touchedCustomRing;
  fake->m_touchedGravityPortal = real->m_touchedGravityPortal;
  fake->m_usedRings = real->m_usedRings;
  fake->m_lastActivatedPortal = real->m_lastActivatedPortal;

  if (fake->m_collisionLogTop)
    fake->m_collisionLogTop->removeAllObjects();
  if (fake->m_collisionLogBottom)
    fake->m_collisionLogBottom->removeAllObjects();
  if (fake->m_collisionLogLeft)
    fake->m_collisionLogLeft->removeAllObjects();
  if (fake->m_collisionLogRight)
    fake->m_collisionLogRight->removeAllObjects();

  fake->m_holdingLeft = real->m_holdingLeft;
  fake->m_holdingRight = real->m_holdingRight;
  fake->m_holdingButtons = real->m_holdingButtons;
  fake->m_jumpBuffered = real->m_jumpBuffered;
  fake->m_wasJumpBuffered = real->m_wasJumpBuffered;
  fake->m_hasEverJumped = real->m_hasEverJumped;
  fake->m_isDashing = real->m_isDashing;
  fake->m_isDead = real->m_isDead;
  fake->m_inputsLocked = real->m_inputsLocked;
  fake->m_totalTime = real->m_totalTime;

  fake->m_isShip = real->m_isShip;
  fake->m_isBird = real->m_isBird;
  fake->m_isBall = real->m_isBall;
  fake->m_isDart = real->m_isDart;
  fake->m_isRobot = real->m_isRobot;
  fake->m_isSpider = real->m_isSpider;
  fake->m_isSwing = real->m_isSwing;
  fake->m_playEffects = false;

  fake->m_stateHitHead = real->m_stateHitHead;
  fake->m_stateDartSlide = real->m_stateDartSlide;
  fake->m_stateNoAutoJump = real->m_stateNoAutoJump;
  fake->m_stateFlipGravity = real->m_stateFlipGravity;
  fake->m_stateForce = real->m_stateForce;
  fake->m_stateForceVector = real->m_stateForceVector;
  fake->m_touchedForceIds = real->m_touchedForceIds;

  fake->m_dashX = real->m_dashX;
  fake->m_dashY = real->m_dashY;
  fake->m_dashAngle = real->m_dashAngle;
  fake->m_dashStartTime = real->m_dashStartTime;
  fake->m_dashRing = real->m_dashRing;

  if (fake->m_waveTrail && fake->m_waveTrail->m_pointArray) {
    fake->m_waveTrail->m_pointArray->removeAllObjects();
  }
  if (fake->m_regularTrail) {
    fake->m_regularTrail->stopStroke();
  }
  if (fake->m_shipStreak) {
    fake->m_shipStreak->stopStroke();
  }
}

static bool isFakePlayer(PlayerObject *player);

static void cleanUpFakePlayer(PlayerObject *&player) {
  if (!player)
    return;

  if (Bot::get()->trajectory().m_fakePlayer1 == player) {
    Bot::get()->trajectory().m_fakePlayer1 = nullptr;
  }
  if (Bot::get()->trajectory().unsafeInner()->m_fakePlayer1 == player) {
    Bot::get()->trajectory().unsafeInner()->m_fakePlayer1 = nullptr;
  }
  if (Bot::get()->trajectory().m_fakePlayer2 == player) {
    Bot::get()->trajectory().m_fakePlayer2 = nullptr;
  }
  if (Bot::get()->trajectory().unsafeInner()->m_fakePlayer2 == player) {
    Bot::get()->trajectory().unsafeInner()->m_fakePlayer2 = nullptr;
  }

  // The fake player was added as a child of the layer; dropping the reference
  // without detaching it would leave an orphaned node behind (and would let the
  // layer tear down a node this function still had a reference to).
  if (player->getParent()) {
    player->removeFromParent();
  }
  player->release();
  player = nullptr;
}

class $modify(MyBGL, GJBaseGameLayer) {
  struct CameraState {
    float cameraFlip;
    float cameraWidthOffset;
    float cameraHeightOffset;
    float cameraUnzoomedHeightOffset;
    float targetCameraHeightOffset;
    bool calculateTargetHeightOffset;
    bool staticCameraShake;
    bool skipCameraShake;
    float cameraWidth;
    float cameraHeight;
    float cameraUnzoomedX;
    float halfCameraWidth;
    float unk31f8;
    bool unk322a;
    cocos2d::CCPoint cameraPosition;
    cocos2d::CCPoint cameraOffset;
    float cameraZoom;
    float cameraAngle;
  };

  CameraState saveCameraState() {
    CameraState state;
    state.cameraFlip = m_cameraFlip;
    state.cameraWidthOffset = m_cameraWidthOffset;
    state.cameraHeightOffset = m_cameraHeightOffset;
    state.cameraUnzoomedHeightOffset = m_cameraUnzoomedHeightOffset;
    state.targetCameraHeightOffset = m_targetCameraHeightOffset;
    state.calculateTargetHeightOffset = m_calculateTargetHeightOffset;
    state.staticCameraShake = m_staticCameraShake;
    state.skipCameraShake = m_skipCameraShake;
    state.cameraWidth = m_cameraWidth;
    state.cameraHeight = m_cameraHeight;
    state.cameraUnzoomedX = m_cameraUnzoomedX;
    state.halfCameraWidth = m_halfCameraWidth;
    state.unk31f8 = m_unk31f8;
    state.unk322a = m_unk322a;
    state.cameraPosition = m_gameState.m_cameraPosition;
    state.cameraOffset = m_gameState.m_cameraOffset;
    state.cameraZoom = m_gameState.m_cameraZoom;
    state.cameraAngle = m_gameState.m_cameraAngle;
    return state;
  }

  void restoreCameraState(const CameraState &state) {
    m_cameraFlip = state.cameraFlip;
    m_cameraWidthOffset = state.cameraWidthOffset;
    m_cameraHeightOffset = state.cameraHeightOffset;
    m_cameraUnzoomedHeightOffset = state.cameraUnzoomedHeightOffset;
    m_targetCameraHeightOffset = state.targetCameraHeightOffset;
    m_calculateTargetHeightOffset = state.calculateTargetHeightOffset;
    m_staticCameraShake = state.staticCameraShake;
    m_skipCameraShake = state.skipCameraShake;
    m_cameraWidth = state.cameraWidth;
    m_cameraHeight = state.cameraHeight;
    m_cameraUnzoomedX = state.cameraUnzoomedX;
    m_halfCameraWidth = state.halfCameraWidth;
    m_unk31f8 = state.unk31f8;
    m_unk322a = state.unk322a;
    m_gameState.m_cameraPosition = state.cameraPosition;
    m_gameState.m_cameraOffset = state.cameraOffset;
    m_gameState.m_cameraZoom = state.cameraZoom;
    m_gameState.m_cameraAngle = state.cameraAngle;
  }

  struct GroundState {
    float x;
    float y;
    float scaleX;
    float scaleY;
    float rotation;
    float offset;
    float unk;
    bool showGround;
    bool showGround1;
    bool showGround2;
    bool cameraRotated;
  };

  // The middleground exposes the same camera-driven state as the ground layers
  // (its sprites are restored through the snapshot, but the offsets and the
  // show flags live on the layer itself). Saving them keeps the layer's own
  // state consistent with the sprites the camera moved.
  struct MiddlegroundState {
    cocos2d::CCPoint position;
    float scaleX;
    float scaleY;
    float rotation;
    float offset;
    float unk;
    bool showGround;
    bool showGround1;
    bool showGround2;
    bool cameraRotated;
  };

  MiddlegroundState saveMiddlegroundState(GJMGLayer *ground) {
    MiddlegroundState state = {};
    if (ground) {
      state.position = ground->getPosition();
      state.scaleX = ground->getScaleX();
      state.scaleY = ground->getScaleY();
      state.rotation = ground->getRotation();
      state.offset = ground->m_ground2Offset;
      state.unk = ground->m_unk1c4;
      state.showGround = ground->m_showGround;
      state.showGround1 = ground->m_showGround1;
      state.showGround2 = ground->m_showGround2;
      state.cameraRotated = ground->m_cameraRotated;
    }
    return state;
  }

  void restoreMiddlegroundState(GJMGLayer *ground,
                                const MiddlegroundState &state) {
    if (ground) {
      ground->setPosition(state.position);
      ground->setScaleX(state.scaleX);
      ground->setScaleY(state.scaleY);
      ground->setRotation(state.rotation);
      ground->m_ground2Offset = state.offset;
      ground->m_unk1c4 = state.unk;
      ground->m_showGround = state.showGround;
      ground->m_showGround1 = state.showGround1;
      ground->m_showGround2 = state.showGround2;
      ground->m_cameraRotated = state.cameraRotated;
    }
  }

  GroundState saveGroundState(GJGroundLayer *ground) {
    GroundState state = {0};
    if (ground) {
      state.x = ground->getPositionX();
      state.y = ground->getPositionY();
      state.scaleX = ground->getScaleX();
      state.scaleY = ground->getScaleY();
      state.rotation = ground->getRotation();
      state.offset = ground->m_ground1Offset;
      state.unk = ground->m_unk1cc;
      state.showGround = ground->m_showGround;
      state.showGround1 = ground->m_showGround1;
      state.showGround2 = ground->m_showGround2;
      state.cameraRotated = ground->m_cameraRotated;
    }
    return state;
  }

  void restoreGroundState(GJGroundLayer *ground, const GroundState &state) {
    if (ground) {
      ground->setPositionX(state.x);
      ground->setPositionY(state.y);
      ground->setScaleX(state.scaleX);
      ground->setScaleY(state.scaleY);
      ground->setRotation(state.rotation);
      ground->m_ground1Offset = state.offset;
      ground->m_unk1cc = state.unk;
      ground->m_showGround = state.showGround;
      ground->m_showGround1 = state.showGround1;
      ground->m_showGround2 = state.showGround2;
      ground->m_cameraRotated = state.cameraRotated;
    }
  }

  struct SavedNodeState {
    // Keep a node alive until restoration even if rendering removes it.
    geode::Ref<cocos2d::CCNode> node;
    // Cached on the save pass so restoration does not repeat the RTTI cast for
    // every snapshotted node; the Ref above keeps it valid.
    cocos2d::CCRGBAProtocol *rgba;
    cocos2d::CCNode *parent;
    cocos2d::CCPoint position;
    float rotation;
    float scaleX;
    float scaleY;
    bool visible;
    unsigned char opacity;
  };

  bool saveNodePositions(cocos2d::CCNode *root,
                         std::vector<SavedNodeState> &saved,
                         std::size_t &remaining) {
    return prediction::walkTree(
        root, remaining,
        [](cocos2d::CCNode *node, auto enqueue) {
          if (auto children = node->getChildren()) {
            for (auto *child :
                 geode::cocos::CCArrayExt<cocos2d::CCNode *>(children)) {
              if (!enqueue(child))
                return false;
            }
          }
          return true;
        },
        [&](cocos2d::CCNode *node) {
          auto rgba = dynamic_cast<cocos2d::CCRGBAProtocol *>(node);
          saved.push_back({node, rgba, node->getParent(), node->getPosition(),
                           node->getRotation(), node->getScaleX(),
                           node->getScaleY(), node->isVisible(),
                           static_cast<unsigned char>(rgba ? rgba->getOpacity()
                                                          : 255)});
        });
  }

  void restoreNodePositions(const std::vector<SavedNodeState> &saved) {
    for (const auto &state : saved) {
      auto node = state.node.data();
      // Do not modify nodes that were reparented during the render.
      if (!node || node->getParent() != state.parent)
        continue;
      // Most snapshotted nodes are untouched by rendering. Skipping the setters
      // for those keeps them from invalidating their cached transforms.
      const auto position = node->getPosition();
      const bool moved =
          position.x != state.position.x || position.y != state.position.y;
      const bool rotated = node->getRotation() != state.rotation;
      const bool scaled =
          node->getScaleX() != state.scaleX || node->getScaleY() != state.scaleY;
      const bool toggled = node->isVisible() != state.visible;
      const bool faded = state.rgba && state.rgba->getOpacity() != state.opacity;
      if (!(moved || rotated || scaled || toggled || faded))
        continue;
      if (moved)
        node->setPosition(state.position);
      if (rotated)
        node->setRotation(state.rotation);
      if (scaled) {
        node->setScaleX(state.scaleX);
        node->setScaleY(state.scaleY);
      }
      if (toggled)
        node->setVisible(state.visible);
      if (faded)
        state.rgba->setOpacity(state.opacity);
    }
  }

  struct Fields {
    PlayerState p1;
    PlayerState p2;
    PlayerObject *m_fakePlayer1 = nullptr;
    PlayerObject *m_fakePlayer2 = nullptr;
    bool m_enableSolidCollisions = true;
    double m_teleportYOffset = 0.0;

    // Per-frame scratch reused by visit(). Rebuilding the snapshot and the
    // pending-input list by clearing them keeps the render path from
    // allocating (and freeing) these buffers on every frame.
    std::vector<SavedNodeState> m_savedNodes1;
    std::vector<SavedNodeState> m_savedNodes2;
    std::vector<SavedNodeState> m_savedMiddleground;
    std::vector<PlayerButtonCommand> m_pendingClicks1;
    std::vector<PlayerButtonCommand> m_pendingClicks2;

    ~Fields() {
      cleanUpFakePlayer(m_fakePlayer1);
      cleanUpFakePlayer(m_fakePlayer2);
    }
  };

  static void onModify(auto &self) {
    (void)self.setHookPriority("GJBaseGameLayer::update", Priority::VeryEarly);
    (void)self.setHookPriority("GJBaseGameLayer::visit", Priority::VeryLate);
    (void)self.setHookPriority("GJBaseGameLayer::flipGravity",
                               Priority::VeryEarly);
    (void)self.setHookPriority("GJBaseGameLayer::collisionCheckObjects",
                               Priority::VeryEarly);
    (void)self.setHookPriority("GJBaseGameLayer::teleportPlayer",
                               Priority::VeryEarly);
    (void)self.setHookPriority("GJBaseGameLayer::toggleFlipped",
                               Priority::VeryEarly);
  }

  void flipGravity(PlayerObject *player, bool gravity, bool unk) {
    if (g_softToggle) {
      GJBaseGameLayer::flipGravity(player, gravity, unk);
      return;
    }
    if (isFakePlayer(player)) {
      phys::flipGravity(player, gravity);
    } else {
      GJBaseGameLayer::flipGravity(player, gravity, unk);
    }
  }

  void teleportPlayer(TeleportPortalObject *obj, PlayerObject *player) {
    if (g_softToggle) {
      GJBaseGameLayer::teleportPlayer(obj, player);
      return;
    }
    if (isFakePlayer(player)) {
      double yBefore = player->getPositionY();
      phys::teleportPlayer(this, obj, player);
      double yAfter = player->getPositionY();
      m_fields->m_teleportYOffset += (yAfter - yBefore);
    } else {
      GJBaseGameLayer::teleportPlayer(obj, player);
    }
  }

  void collisionCheckObjects(PlayerObject *player,
                             std::vector<GameObject *> *objects, int length,
                             float dt) {
    if (g_softToggle) {
      GJBaseGameLayer::collisionCheckObjects(player, objects, length, dt);
      return;
    }
    if (isFakePlayer(player)) {
      phys::collisionCheckObjects(this, player, objects, length, dt,
                                  m_fields->m_enableSolidCollisions);
    } else {
      GJBaseGameLayer::collisionCheckObjects(player, objects, length, dt);
    }
  }

  void toggleFlipped(bool flip, bool noEffects) {
    if (g_softToggle) {
      GJBaseGameLayer::toggleFlipped(flip, noEffects);
      return;
    }
    if (g_extrapolating) {
      return;
    }
    GJBaseGameLayer::toggleFlipped(flip, noEffects);
  }

  void update(float dt) override {
    // Reset even on frames that bypass prediction (soft toggle or platformer
    // mode): MyPlayer::update only treats a zero count as "first tick of this
    // frame", so a stale count would drop the next prevTime.
    m_fields->p1.steps = 0;
    m_fields->p2.steps = 0;

    GJBaseGameLayer::update(dt);
  }

  PlayerObject *createFakePlayer(bool isPlayer2) {

    auto player = PlayerObject::create(1, 1, this, this, true);
    if (player) {
      player->retain();
      player->setVisible(false);
      player->m_isSecondPlayer = isPlayer2;
      player->m_playEffects = false;
      this->addChild(player);
    }
    return player;
  }

  void visit() override {
    auto playLayer = geode::cast::typeinfo_cast<PlayLayer *>(this);
    if (!playLayer) {
      GJBaseGameLayer::visit();
      return;
    }

    bool isPlatformer = (m_player1 && m_player1->m_isPlatformer) ||
                        (m_player2 && m_player2->m_isPlatformer);

    auto director = CCDirector::sharedDirector();
    auto scene = director ? director->getRunningScene() : nullptr;
    bool paused = playLayer->getChildByType<PauseLayer>(0) != nullptr ||
                  (scene && scene->getChildByType<PauseLayer>(0) != nullptr);

    bool flipping = playLayer->isFlipping();

    // On unusually large queues or incomplete scenes, render normally instead
    // of performing a partial prediction or blocking a slow device.
    if (g_softToggle || paused || isPlatformer || flipping || !scene ||
        !m_objectLayer || !m_levelSettings ||
        !prediction::queueWithinBudget(m_queuedButtons.size())) {
      GJBaseGameLayer::visit();
      return;
    }

    // Rendering hooks from other mods can remove layers or players. Keep
    // the original objects alive until all temporary state is restored.
    geode::Ref<GJBaseGameLayer> keepLayerAlive(this);
    geode::Ref<PlayerObject> originalPlayer1(m_player1);
    geode::Ref<PlayerObject> originalPlayer2(m_player2);
    geode::Ref<cocos2d::CCNode> originalObjectLayer(m_objectLayer);
    geode::Ref<GJGroundLayer> originalGround1(m_groundLayer);
    geode::Ref<GJGroundLayer> originalGround2(m_groundLayer2);
    geode::Ref<cocos2d::CCNode> originalBackground(m_background);
    geode::Ref<GJMGLayer> originalMiddleground(m_middleground);
    geode::Ref<cocos2d::CCNode> originalInShader(m_inShaderObjectLayer);
    geode::Ref<cocos2d::CCNode> originalAboveShader(m_aboveShaderObjectLayer);

    GJGameState origGameState = m_gameState;
    auto origCameraOffset = m_gameState.m_cameraOffset;
    auto origCameraZoom = m_gameState.m_cameraZoom;
    auto origCameraAngle = m_gameState.m_cameraAngle;
    auto origCameraPosition = m_gameState.m_cameraPosition;
    bool origResetActiveObjects = m_resetActiveObjects;

    bool hasCBF = !g_cbfSoftToggle || m_clickBetweenSteps;

    bool origPlayerDied = m_playerDied;
    bool hasP1 = m_player1 != nullptr;
    bool hasP2 = m_player2 != nullptr;
    // The game has two live players inside a dual-mode segment of a
    // single-player level, and for the whole of a two-player level. Only then
    // does the second player have a simulation of its own to extrapolate.
    bool dualActive =
        m_gameState.m_isDualMode ||
        (m_levelSettings && m_levelSettings->m_twoPlayerMode);

    if (m_objectLayer) {
      if (hasP1) {
        if (!m_fields->m_fakePlayer1 ||
            m_fields->m_fakePlayer1->getParent() != this) {
          cleanUpFakePlayer(m_fields->m_fakePlayer1);
          m_fields->m_fakePlayer1 = createFakePlayer(false);
        }
        Bot::get()->trajectory().m_fakePlayer1 = m_fields->m_fakePlayer1;
        Bot::get()->trajectory().unsafeInner()->m_fakePlayer1 =
            m_fields->m_fakePlayer1;
      }
      if (hasP2 && dualActive) {
        if (!m_fields->m_fakePlayer2 ||
            m_fields->m_fakePlayer2->getParent() != this) {
          cleanUpFakePlayer(m_fields->m_fakePlayer2);
          m_fields->m_fakePlayer2 = createFakePlayer(true);
        }
        Bot::get()->trajectory().m_fakePlayer2 = m_fields->m_fakePlayer2;
        Bot::get()->trajectory().unsafeInner()->m_fakePlayer2 =
            m_fields->m_fakePlayer2;
      }
    }
    Bot::get()->trajectory().deactivateAllRemembered();
    if ((hasP1 && !m_fields->m_fakePlayer1) ||
        (hasP2 && dualActive && !m_fields->m_fakePlayer2)) {
      GJBaseGameLayer::visit();
      return;
    }

    CCPoint origP1 = {0, 0};
    CCPoint origP1Rob = {0, 0};
    bool simulatedP1 = false;

    CCPoint origP2 = {0, 0};
    CCPoint origP2Rob = {0, 0};
    bool simulatedP2 = false;

    CCPoint origObj = {0, 0};
    bool hasObj = m_objectLayer != nullptr;

    float origObjScaleX = m_objectLayer ? m_objectLayer->getScaleX() : 1.f;
    float origObjScaleY = m_objectLayer ? m_objectLayer->getScaleY() : 1.f;
    GroundState groundState1 = saveGroundState(m_groundLayer);
    GroundState groundState2 = saveGroundState(m_groundLayer2);
    MiddlegroundState middlegroundState = saveMiddlegroundState(m_middleground);

    auto &savedGroundChildren1 = m_fields->m_savedNodes1;
    auto &savedGroundChildren2 = m_fields->m_savedNodes2;
    auto &savedMiddleground = m_fields->m_savedMiddleground;
    // Reuse last frame's capacity; clear() also drops the refs it held. The
    // reset runs on every return path below, including the early one.
    struct SnapshotReset {
      std::vector<SavedNodeState> *first;
      std::vector<SavedNodeState> *second;
      std::vector<SavedNodeState> *third;
      ~SnapshotReset() {
        first->clear();
        second->clear();
        third->clear();
      }
    } snapshotReset{&savedGroundChildren1, &savedGroundChildren2,
                    &savedMiddleground};
    savedGroundChildren1.clear();
    savedGroundChildren2.clear();
    savedMiddleground.clear();

    std::size_t nodesRemaining = prediction::kMaxSnapshotNodes;
    if (!saveNodePositions(m_groundLayer, savedGroundChildren1, nodesRemaining) ||
        !saveNodePositions(m_groundLayer2, savedGroundChildren2, nodesRemaining) ||
        !saveNodePositions(m_middleground, savedMiddleground, nodesRemaining)) {
      // Nothing has been extrapolated yet, so an incomplete snapshot can be
      // discarded safely and the unmodified frame rendered normally.
      GJBaseGameLayer::visit();
      return;
    }

    float origObjRot = m_objectLayer ? m_objectLayer->getRotation() : 0.f;

    if (hasObj) {
      origObj = m_objectLayer->getPosition();
    }

    float origInShaderObjScaleX =
        m_inShaderObjectLayer ? m_inShaderObjectLayer->getScaleX() : 1.f;
    float origInShaderObjScaleY =
        m_inShaderObjectLayer ? m_inShaderObjectLayer->getScaleY() : 1.f;
    float origInShaderObjRot =
        m_inShaderObjectLayer ? m_inShaderObjectLayer->getRotation() : 0.f;
    CCPoint origInShaderObjPos = m_inShaderObjectLayer
                                     ? m_inShaderObjectLayer->getPosition()
                                     : CCPoint{0, 0};

    float origAboveShaderObjScaleX =
        m_aboveShaderObjectLayer ? m_aboveShaderObjectLayer->getScaleX() : 1.f;
    float origAboveShaderObjScaleY =
        m_aboveShaderObjectLayer ? m_aboveShaderObjectLayer->getScaleY() : 1.f;
    float origAboveShaderObjRot = m_aboveShaderObjectLayer
                                      ? m_aboveShaderObjectLayer->getRotation()
                                      : 0.f;
    CCPoint origAboveShaderObjPos =
        m_aboveShaderObjectLayer ? m_aboveShaderObjectLayer->getPosition()
                                 : CCPoint{0, 0};

    CCPoint origBgPos = {0, 0};
    float origBgScaleX = 1.0f;
    float origBgScaleY = 1.0f;
    float origBgRot = 0.0f;
    bool hasBg = m_background != nullptr;
    if (hasBg) {
      origBgPos = m_background->getPosition();
      origBgScaleX = m_background->getScaleX();
      origBgScaleY = m_background->getScaleY();
      origBgRot = m_background->getRotation();
    }

    bool dead = m_playerDied;

    auto extrapolatePlayer =
        [&](PlayerObject *player, PlayerState &state,
            const std::vector<PlayerButtonCommand> &pendingClicks,
            double tCurrent, double timeScale) {
          g_extrapolating = true;

          auto updatePlayerSubstepped = [&](double dtFrames) {
            if (!std::isfinite(dtFrames) || dtFrames <= 0.0)
              return;
            double remaining = std::min(dtFrames, prediction::kMaxFrames);
            double stepSize = prediction::kMaxFrames;

            while (remaining > 0.0) {
              double currentStep = std::min(remaining, stepSize);
              float delta = static_cast<float>(currentStep);

              m_fields->m_enableSolidCollisions = true;

              player->m_playEffects = false;

              if (player->m_collisionLogTop)
                player->m_collisionLogTop->removeAllObjects();
              if (player->m_collisionLogBottom)
                player->m_collisionLogBottom->removeAllObjects();
              if (player->m_collisionLogLeft)
                player->m_collisionLogLeft->removeAllObjects();
              if (player->m_collisionLogRight)
                player->m_collisionLogRight->removeAllObjects();

              int origNoAutoJump = player->m_stateNoAutoJump;
              int origDartSlide = player->m_stateDartSlide;
              int origHitHead = player->m_stateHitHead;
              int origFlipGravity = player->m_stateFlipGravity;

              player->update(delta);

              player->m_stateNoAutoJump = origNoAutoJump;
              player->m_stateDartSlide = origDartSlide;
              player->m_stateHitHead = origHitHead;
              player->m_stateFlipGravity = origFlipGravity;

              float yBefore = player->getPositionY();
              double yVelBefore = player->m_yVelocity;
              m_fields->m_teleportYOffset = 0.0;

              this->checkCollisions(player, delta, true);
              phys::checkSpawnObjects(this, player);
              if (!player->m_isOnSlope && player->m_stateDartSlide <= 0) {
                float yAfter = player->getPositionY();
                float pushOutY = yAfter - yBefore - m_fields->m_teleportYOffset;

                if (player->m_lastCollisionLeft > 0 ||
                    player->m_lastCollisionRight > 0) {
                  if (pushOutY > 0.01f && yVelBefore > 0.05) {
                    float targetY = yBefore + m_fields->m_teleportYOffset;
                    player->setPositionY(targetY);
                    player->m_position.y = targetY;
                    player->m_yVelocity = yVelBefore;
                  } else if (pushOutY < -0.01f && yVelBefore < -0.05) {
                    float targetY = yBefore + m_fields->m_teleportYOffset;
                    player->setPositionY(targetY);
                    player->m_position.y = targetY;
                    player->m_yVelocity = yVelBefore;
                  }
                }
              }

              player->m_isDead = false;
              remaining -= currentStep;
            }

            m_fields->m_enableSolidCollisions = true;
          };

          prediction::runTimeline(
              pendingClicks, state.lastTime, tCurrent, timeScale,
              g_cbfSoftToggle && m_clickBetweenSteps, updatePlayerSubstepped,
              [&](const PlayerButtonCommand &cmd) {
                if (cmd.m_isPush)
                  extrapolatePushButton(player, cmd.m_button);
                else
                  extrapolateReleaseButton(player, cmd.m_button);
              });

          player->m_isDead = false;

          g_extrapolating = false;
        };

    // One clock reading per rendered frame: both players and the camera must be
    // extrapolated to the same instant to stay visually in sync.
    const double tCurrent = getCurrentTimestamp();

    if (hasP1 && m_fields->m_fakePlayer1) {
      auto &state = m_fields->p1;
      if (state.lastTime != 0 && !dead) {
        auto window = prediction::playerWindow(
            state.prevTime, state.lastTime, state.lastDt,
            m_gameState.m_timeWarp, tCurrent);
        const double timeScale = window.timeScale;
        const double tCurrentClamped = window.end;

        if (window.valid) {
          auto &pendingClicks = m_fields->m_pendingClicks1;
          pendingClicks.clear();
          if (hasCBF) {
            const bool isTwoPlayer =
                m_levelSettings && m_levelSettings->m_twoPlayerMode;
            for (const auto &cmd : m_queuedButtons) {
              const bool isTarget = !cmd.m_isPlayer2 || !isTwoPlayer;
              if (isTarget && cmd.m_timestamp > state.lastTime &&
                  cmd.m_timestamp <= tCurrentClamped) {
                pendingClicks.push_back(cmd);
              }
            }
          }

          syncFakePlayer(m_fields->m_fakePlayer1, m_player1);

          origP1 = m_player1->getPosition();
          origP1Rob = m_player1->m_position;

          simulatedP1 = true;

          extrapolatePlayer(m_fields->m_fakePlayer1, state, pendingClicks,
                            tCurrentClamped, timeScale);

          auto fakePos = m_fields->m_fakePlayer1->getPosition();
          auto fakeRobPos = m_fields->m_fakePlayer1->m_position;
          if (m_player1->m_stateDartSlide > 0 && !m_player1->m_isOnSlope) {
            fakePos.y = origP1.y;
            fakeRobPos.y = origP1Rob.y;
          }
          m_player1->CCNode::setPosition(fakePos);
          m_player1->m_position = fakeRobPos;
        }
      }
    }

    if (hasP2 && m_fields->m_fakePlayer2 && dualActive) {
      auto &state = m_fields->p2;
      if (state.lastTime != 0 && !dead) {
        auto window = prediction::playerWindow(
            state.prevTime, state.lastTime, state.lastDt,
            m_gameState.m_timeWarp, tCurrent);
        const double timeScale = window.timeScale;
        const double tCurrentClamped = window.end;

        if (window.valid) {
          auto &pendingClicks = m_fields->m_pendingClicks2;
          pendingClicks.clear();
          if (hasCBF) {
            const bool isTwoPlayer =
                m_levelSettings && m_levelSettings->m_twoPlayerMode;
            for (const auto &cmd : m_queuedButtons) {
              const bool isTarget = cmd.m_isPlayer2 || !isTwoPlayer;
              if (isTarget && cmd.m_timestamp > state.lastTime &&
                  cmd.m_timestamp <= tCurrentClamped) {
                pendingClicks.push_back(cmd);
              }
            }
          }

          syncFakePlayer(m_fields->m_fakePlayer2, m_player2);

          origP2 = m_player2->getPosition();
          origP2Rob = m_player2->m_position;

          simulatedP2 = true;

          extrapolatePlayer(m_fields->m_fakePlayer2, state, pendingClicks,
                            tCurrentClamped, timeScale);

          auto fakePos = m_fields->m_fakePlayer2->getPosition();
          auto fakeRobPos = m_fields->m_fakePlayer2->m_position;
          if (m_player2->m_stateDartSlide > 0 && !m_player2->m_isOnSlope) {
            fakePos.y = origP2.y;
            fakeRobPos.y = origP2Rob.y;
          }
          m_player2->CCNode::setPosition(fakePos);
          m_player2->m_position = fakeRobPos;
        }
      }
    }

    bool cameraExtrapolated = false;
    CameraState camState;

    if (hasObj && !dead && hasP1 && m_fields->p1.lastTime != 0) {
      auto window =
          prediction::playerWindow(m_fields->p1.prevTime, m_fields->p1.lastTime,
                                   m_fields->p1.lastDt, m_gameState.m_timeWarp,
                                   tCurrent);
      const double timeScale = window.timeScale;
      const double dtSeconds = window.seconds;

      if (window.valid) {
        camState = saveCameraState();
        cameraExtrapolated = true;

        double warpedDt = dtSeconds * timeScale;
        float dtFloat = static_cast<float>(warpedDt);

#ifndef GEODE_IS_IOS
        // Only camera-related tweens may be advanced during prediction. The
        // map is filtered in place: origGameState above keeps the original
        // entries, so building a second map here per frame is unnecessary.
        //
        // Neither GJGameState::updateTweenActions nor GJValueTween::step has an
        // iOS definition in the 2.2091 bindings, so the iOS build predicts the
        // camera from the current tween values and leaves the map alone. The
        // restore above puts the map back on every platform either way.
        auto &tweens = m_gameState.m_tweenActions;
        for (auto it = tweens.begin(); it != tweens.end();) {
          const int actionID = it->first;
          const bool isCameraTween =
              actionID == 1 || actionID == 2 || actionID == 7 ||
              (actionID >= 10 && actionID <= 19) || actionID == 21 ||
              actionID == 22;
          if (isCameraTween)
            ++it;
          else
            it = tweens.erase(it);
        }

        m_gameState.updateTweenActions(dtFloat);
#endif

        g_extrapolating = true;
        this->updateCamera(dtFloat);
        g_extrapolating = false;
      }
    }

    GJBaseGameLayer::visit();

    if (cameraExtrapolated) {
      restoreCameraState(camState);
      // Moving restores the tweens as well, so the frame does not pay for a
      // second copy of the game state's containers.
      m_gameState = std::move(origGameState);

      if (hasObj && m_objectLayer == originalObjectLayer.data()) {
        m_objectLayer->setPosition(origObj);
        m_objectLayer->setScaleX(origObjScaleX);
        m_objectLayer->setScaleY(origObjScaleY);
        m_objectLayer->setRotation(origObjRot);
      }
      if (m_groundLayer == originalGround1.data())
        restoreGroundState(m_groundLayer, groundState1);
      if (m_groundLayer2 == originalGround2.data())
        restoreGroundState(m_groundLayer2, groundState2);
      if (m_middleground && m_middleground == originalMiddleground.data())
        restoreMiddlegroundState(m_middleground, middlegroundState);

      restoreNodePositions(savedGroundChildren1);
      restoreNodePositions(savedGroundChildren2);
      restoreNodePositions(savedMiddleground);

      if (hasBg && m_background == originalBackground.data()) {
        m_background->setPosition(origBgPos);
        m_background->setScaleX(origBgScaleX);
        m_background->setScaleY(origBgScaleY);
        m_background->setRotation(origBgRot);
      }

      if (m_inShaderObjectLayer &&
          m_inShaderObjectLayer == originalInShader.data()) {
        m_inShaderObjectLayer->setPosition(origInShaderObjPos);
        m_inShaderObjectLayer->setScaleX(origInShaderObjScaleX);
        m_inShaderObjectLayer->setScaleY(origInShaderObjScaleY);
        m_inShaderObjectLayer->setRotation(origInShaderObjRot);
      }
      if (m_aboveShaderObjectLayer &&
          m_aboveShaderObjectLayer == originalAboveShader.data()) {
        m_aboveShaderObjectLayer->setPosition(origAboveShaderObjPos);
        m_aboveShaderObjectLayer->setScaleX(origAboveShaderObjScaleX);
        m_aboveShaderObjectLayer->setScaleY(origAboveShaderObjScaleY);
        m_aboveShaderObjectLayer->setRotation(origAboveShaderObjRot);
      }
    }

    if (hasP1 && simulatedP1 && m_player1 == originalPlayer1.data()) {
      m_player1->CCNode::setPosition(origP1);
      m_player1->m_position = origP1Rob;

    }
    if (hasP2 && simulatedP2 && m_player2 == originalPlayer2.data()) {
      m_player2->CCNode::setPosition(origP2);
      m_player2->m_position = origP2Rob;

    }

    m_playerDied = origPlayerDied;

    m_resetActiveObjects = origResetActiveObjects;
    if (!cameraExtrapolated) {
      m_gameState.m_tweenActions = std::move(origGameState.m_tweenActions);
      m_gameState.m_cameraOffset = origCameraOffset;
      m_gameState.m_cameraZoom = origCameraZoom;
      m_gameState.m_cameraAngle = origCameraAngle;
      m_gameState.m_cameraPosition = origCameraPosition;
    }

    m_fields->p1.steps = 0;
    m_fields->p2.steps = 0;
  }
};

static bool isFakePlayer(PlayerObject *player) {
  return Bot::get()->trajectory().isFakePlayer(player);
}

class $modify(MyPlayer, PlayerObject) {
  static void onModify(auto &self) {
    (void)self.setHookPriority("PlayerObject::update", Priority::VeryEarly);
    (void)self.setHookPriorityPre("PlayerObject::playDeathEffect",
                                  Priority::First - 100);
    (void)self.setHookPriority("PlayerObject::ringJump", Priority::VeryEarly);
    (void)self.setHookPriority("PlayerObject::bumpPlayer", Priority::VeryEarly);
    (void)self.setHookPriority("PlayerObject::propellPlayer",
                               Priority::VeryEarly);
    (void)self.setHookPriority("PlayerObject::startDashing",
                               Priority::VeryEarly);
    (void)self.setHookPriority("PlayerObject::spiderTestJumpInternal",
                               Priority::VeryEarly);
#ifdef GEODE_IS_WINDOWS
    (void)self.setHookPriority("PlayerObject::stopDashing",
                               Priority::VeryEarly);
#endif
  }

  void ringJump(RingObject *ring, bool unk) {
    if (g_softToggle) {
      PlayerObject::ringJump(ring, unk);
      return;
    }
    if (isFakePlayer(this)) {
      phys::ringJump(this, ring);
    } else {
      PlayerObject::ringJump(ring, unk);
    }
  }

  void bumpPlayer(float force, int objectType, bool playEffect,
                  GameObject *object) {
    if (g_softToggle) {
      PlayerObject::bumpPlayer(force, objectType, playEffect, object);
      return;
    }
    if (isFakePlayer(this)) {
      phys::bumpPlayer(this, force, objectType, playEffect, object);
    } else {
      PlayerObject::bumpPlayer(force, objectType, playEffect, object);
    }
  }

  void propellPlayer(float force, bool dontPlayEffect, int objectType) {
    if (g_softToggle) {
      PlayerObject::propellPlayer(force, dontPlayEffect, objectType);
      return;
    }
    if (isFakePlayer(this)) {
      phys::propellPlayer(this, force, dontPlayEffect, objectType);
    } else {
      PlayerObject::propellPlayer(force, dontPlayEffect, objectType);
    }
  }

  void startDashing(DashRingObject *obj) {
    if (g_softToggle) {
      PlayerObject::startDashing(obj);
      return;
    }
    if (isFakePlayer(this)) {
      phys::startDashing(this, obj);
    } else {
      PlayerObject::startDashing(obj);
    }
  }

#ifdef GEODE_IS_WINDOWS
  void stopDashing() {
    if (g_softToggle) {
      PlayerObject::stopDashing();
      return;
    }
    if (isFakePlayer(this)) {
      phys::stopDashing(this);
    } else {
      PlayerObject::stopDashing();
    }
  }
#endif

  void playDeathEffect() {
    if (g_softToggle) {
      PlayerObject::playDeathEffect();
      return;
    }
    if (g_extrapolating || isFakePlayer(this)) {
      return;
    }
    PlayerObject::playDeathEffect();
  }

  void update(float dt) override {
    if (g_softToggle || m_isPlatformer) {
      PlayerObject::update(dt);
      return;
    }

    // Checked before the RTTI cast below: predicted ticks run this hook for the
    // fake player on every substep and never need the game layer.
    if (isFakePlayer(this)) {
      PlayerObject::update(dt);
      this->m_isDead = false;
      return;
    }

    auto gameLayer = this->m_gameLayer;
    MyBGL *myGL = nullptr;
    if (gameLayer && geode::cast::typeinfo_cast<PlayLayer *>(gameLayer)) {
      myGL = static_cast<MyBGL *>(gameLayer);
    }

    // Anything that is not one of the layer's two players (another mod's
    // PlayerObject, for instance) must not be mistaken for player 2 and
    // overwrite its timing.
    PlayerState *state = nullptr;
    if (myGL) {
      if (this == gameLayer->m_player1)
        state = &myGL->m_fields->p1;
      else if (this == gameLayer->m_player2)
        state = &myGL->m_fields->p2;
    }

    if (state && state->steps == 0) {
      state->prevTime = state->lastTime;
      state->lastDt = 0;
    }

    PlayerObject::update(dt);

    if (state) {
      state->lastTime = getCurrentTimestamp();
      state->lastDt += dt;
      state->steps++;
    }
  }

  void spiderTestJumpInternal(bool dynamic) {
    if (g_softToggle) {
      PlayerObject::spiderTestJumpInternal(dynamic);
      return;
    }
    if (isFakePlayer(this)) {
      double yBefore = this->getPositionY();
      PlayerObject::spiderTestJumpInternal(dynamic);
      double yAfter = this->getPositionY();
      auto gameLayer = this->m_gameLayer;
      MyBGL *myGL = nullptr;
      if (gameLayer && geode::cast::typeinfo_cast<PlayLayer *>(gameLayer)) {
        myGL = static_cast<MyBGL *>(gameLayer);
      }
      if (myGL) {
        myGL->m_fields->m_teleportYOffset += (yAfter - yBefore);
      }
    } else {
      PlayerObject::spiderTestJumpInternal(dynamic);
    }
  }
};

class $modify(MyPlayLayer, PlayLayer) {
  static void onModify(auto &self) {
    (void)self.setHookPriority("PlayLayer::init", Priority::VeryEarly);
    (void)self.setHookPriorityPre("PlayLayer::destroyPlayer",
                                  Priority::First - 100);
    (void)self.setHookPriority("PlayLayer::resetLevel", Priority::VeryEarly);
    (void)self.setHookPriority("PlayLayer::resetLevelFromStart",
                               Priority::VeryEarly);
    (void)self.setHookPriority("PlayLayer::delayedResetLevel",
                               Priority::VeryEarly);
    (void)self.setHookPriority("PlayLayer::fullReset", Priority::VeryEarly);
  }

  bool init(GJGameLevel *level, bool dontCreateObjects) {
    if (!PlayLayer::init(level, dontCreateObjects))
      return false;

    return true;
  }

  void resetExtrapolation() {
    auto myGL = static_cast<MyBGL *>(static_cast<GJBaseGameLayer *>(this));
    if (myGL) {
      myGL->m_fields->p1 = PlayerState();
      myGL->m_fields->p2 = PlayerState();
    }
  }

  void destroyPlayer(PlayerObject *player, GameObject *object) override {
    if (g_softToggle) {
      PlayLayer::destroyPlayer(player, object);
      return;
    }
    auto myGL = static_cast<MyBGL *>(static_cast<GJBaseGameLayer *>(this));
    if (myGL) {
      if (player == myGL->m_fields->m_fakePlayer1) {
        return;
      }
      if (player == myGL->m_fields->m_fakePlayer2) {
        return;
      }
    }
    PlayLayer::destroyPlayer(player, object);
  }

  void resetLevel() override {
    PlayLayer::resetLevel();
    if (!g_softToggle) {
      resetExtrapolation();
    }
  }

  void loadFromCheckpoint(CheckpointObject *object) {
    PlayLayer::loadFromCheckpoint(object);
    if (!g_softToggle) {
      resetExtrapolation();
    }
  }

  void resetLevelFromStart() {
    PlayLayer::resetLevelFromStart();
    if (!g_softToggle) {
      resetExtrapolation();
    }
  }

  void delayedResetLevel() {
    PlayLayer::delayedResetLevel();
    if (!g_softToggle) {
      resetExtrapolation();
    }
  }

  void fullReset() {
    PlayLayer::fullReset();
    if (!g_softToggle) {
      resetExtrapolation();
    }
  }
};

class $modify(MyRingObject, RingObject) {
  void spawnCircle() {
    if (g_softToggle) {
      RingObject::spawnCircle();
      return;
    }
    if (g_extrapolating) {
      return;
    }
    RingObject::spawnCircle();
  }
};

class $modify(MyEnhancedGameObject, EnhancedGameObject) {
  void activatedByPlayer(PlayerObject *player) {
    if (g_softToggle) {
      EnhancedGameObject::activatedByPlayer(player);
      return;
    }
    if (isFakePlayer(player)) {
      phys::activateForTrajectory(reinterpret_cast<EffectGameObject *>(this),
                                  player);
    } else {
      EnhancedGameObject::activatedByPlayer(player);
    }
  }
};

class $modify(MyGJGroundLayer, GJGroundLayer) {
  void fadeInGround(float duration) {
    if (g_extrapolating) {
      return;
    }
    GJGroundLayer::fadeInGround(duration);
  }

  void fadeOutGround(float duration) {
    if (g_extrapolating) {
      return;
    }
    GJGroundLayer::fadeOutGround(duration);
  }
};
