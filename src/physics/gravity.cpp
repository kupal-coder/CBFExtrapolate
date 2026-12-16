#include "gravity.hpp"

#include <Geode/Geode.hpp>

#include "bot/bot.hpp"
#include "trajectory/trajectory.hpp"

using namespace geode::prelude;

namespace phys {
namespace {
// A player is not guaranteed to own all four collision logs (the render path
// guards the same arrays for both players), and flipGravity runs for whichever
// player flipped.
void clearCollisionLogs(PlayerObject *player) {
  if (player->m_collisionLogTop)
    player->m_collisionLogTop->removeAllObjects();
  if (player->m_collisionLogBottom)
    player->m_collisionLogBottom->removeAllObjects();
  if (player->m_collisionLogLeft)
    player->m_collisionLogLeft->removeAllObjects();
  if (player->m_collisionLogRight)
    player->m_collisionLogRight->removeAllObjects();
}
} // namespace

void flipGravityInner(PlayerObject *player, bool gravity) {
  bool ignoreUpsideDown =
      player->m_isDart && Bot::get()->replaySystem().m_maintainGravity;

  if (!ignoreUpsideDown) {
    player->m_isUpsideDown = gravity;
  }

  player->m_lastFlipTime = player->m_totalTime;
  player->m_collidedBottomMaxY = 0.;
  player->m_collidedTopMinY = 0.;
  player->m_unkA29 = false;
  if (player->m_wasOnSlope || player->m_isOnSlope) {
    player->m_slopeFlipGravityRelated = !player->m_slopeFlipGravityRelated;
  }

  clearCollisionLogs(player);

  player->m_unk50C = -1;
  player->m_unk510 = -1;
  player->m_lastCollisionBottom = -1;
  player->m_lastCollisionTop = -1;
  player->m_lastCollisionLeft = -1;
  player->m_lastCollisionRight = -1;

  player->m_yVelocity = player->m_yVelocity * 0.5;
  player->m_isOnGround = false;
  if (player->m_isBall) {
    player->m_isRotating = false;
    player->m_isBallRotating = false;
    player->m_isBallRotating2 = false;
    player->m_rotationSpeed = 0.;
    player->runBallRotation2();
  }
}

void flipGravity(PlayerObject *player, bool gravity) {
  if (!player || player->m_isUpsideDown == gravity)
    return;

  flipGravityInner(player, gravity);

  // The layer, its settings, and the other fake player are all optional here:
  // gravity can flip while a level is loading or after the fake players were
  // cleaned up, and this used to dereference them unconditionally.
  auto layer = GJBaseGameLayer::get();
  if (!layer || !layer->m_levelSettings ||
      !Bot::get()->trajectory().isFakePlayer(player))
    return;
  auto &gameState = layer->m_gameState;
  if (gameState.m_unkBool31 || !gameState.m_isDualMode ||
      layer->m_levelSettings->m_twoPlayerMode)
    return;

  auto other = Bot::get()->trajectory().getOtherPlayer(player);
  if (!other || other == player)
    return;
  // A single-player-style dual setup only mirrors gravity while both players
  // are in the same mode.
  if (player->m_isShip != other->m_isShip || player->m_isBall != other->m_isBall ||
      player->m_isBird != other->m_isBird ||
      player->m_isSpider != other->m_isSpider ||
      player->m_isRobot != other->m_isRobot ||
      player->m_isSwing != other->m_isSwing)
    return;

  flipGravityInner(other, !gravity);
}

void propellPlayer(PlayerObject *player, float force, bool, int) {
  player->m_maybeIsBoosted = true;
  player->m_isOnGround2 = false;
  player->m_isOnGround = false;
  player->m_isOnSlope = false;
  player->m_wasOnSlope = false;

  float gravity = player->m_vehicleSize != 1.0 ? 0.8 : 1.0;
  float gravityCoefficient = player->m_isUpsideDown ? -1 : 1;
  double velocity = force * gravity * gravityCoefficient * 16.0;
  player->setYVelocity(velocity, 0);

  if (player->m_isBall || player->m_isSpider || player->m_isSwing) {
    player->m_yVelocity *= 0.6;
  }

  if (!player->m_isLocked && !player->m_isDashing) {
    player->m_isRotating = false;
    player->m_isBallRotating = false;
    player->m_isBallRotating2 = false;
    player->m_rotationSpeed = 0.;

    if (!player->m_isBall) {
      player->runBallRotation(velocity);
    } else {
      player->runNormalRotation(0, 1.0);
    }
  }

  player->m_lastGroundedPos = player->getPosition();
}

void bumpPlayer(PlayerObject *player, float force, int p2, bool playBumpEffect,
                GameObject *object) {
  if (player->m_isPlatformer || !player->m_fixRobotJump) {
    player->m_touchedPad = true;
  }

  if (p2 != 0x2c) {
    propellPlayer(player, force, playBumpEffect, p2);
    player->m_isAccelerating = false;
    if (p2 == 0x22) {
      player->m_isAccelerating = true;
      player->m_lastGroundedPos = CCPoint{0.0, 0.0};
    }

    return;
  }

  // Spider pad
  if (!object) {
    player->spiderTestJumpInternal(false);
    return;
  }

  if (!player->m_isSideways) {
    if (player->m_isUpsideDown != object->isFacingDown()) {
      flipGravity(player, !player->m_isUpsideDown);
    }
  } else {
    if (player->m_isUpsideDown != object->isFacingLeft()) {
      flipGravity(player, !player->m_isUpsideDown);
    }
  }

  player->spiderTestJumpInternal(false);
}
} // namespace phys
