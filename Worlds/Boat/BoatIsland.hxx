// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekBoatWorldIslandHXX
#define _iGeekBoatWorldIslandHXX
#include "BoatIsland.h"
#include "../../CrabsTK/Math/Blas.h"
using namespace ::_;
#if _Seam >= _iGeekBoatWorldCore
namespace iGeek {

FPD TBoatSeabed(FPD x, FPD y) {
  const FPD dx = x - BoatIslandCenterX;
  const FPD dy = y - BoatIslandCenterY;
  const FPD r = hypot(dx, dy);
  FPD height;
  if (r <= BoatIslandRadius) {
    const FPD t = r / BoatIslandRadius;
    height = BoatIslandCrest * (1.0 - t * t) - 2.0;
    // Two low ridges give the low-poly island a readable silhouette.
    const FPD theta = atan2(dy, dx);
    const FPD envelope = (1.0 - t) * (1.0 - t);
    height += 2.4 * sin(3.0 * theta + 0.7) * envelope;
    height += 1.6 * sin(5.0 * theta - 0.4) * envelope;
  } else {
    height = -2.0 - 0.12 * (r - BoatIslandRadius);
  }
  // Lagoon bay bowl.
  const FPD bd = hypot(x - BoatBayCenterX, y - BoatBayCenterY);
  if (bd <= BoatBayRadius) {
    const FPD u = bd / BoatBayRadius;
    const FPD bay = BoatBayFloor + 6.0 * u * u;
    if (bay < height) height = bay;
  }
  // Entrance channel from open sea to the bay's southern rim (the bay bowl
  // governs depth inside the bay; the channel mouth reaches the navigable rim
  // so a planing boat can pass, while the shallow lip traps a slow one).
  if (y >= BoatChannelMinY && y <= BoatChannelMaxY &&
      Absolute(x) <= BoatChannelHalfWidth) {
    const FPD cw = x / BoatChannelHalfWidth;
    const FPD channel = -7.0 + 3.0 * cw * cw;
    if (channel < height) height = channel;
  }
  // Shallow sill across the channel mouth.
  if (y >= BoatSillMinY && y <= BoatSillMaxY &&
      Absolute(x) <= BoatSillHalfWidth) {
    if (height < BoatSillTop) height = BoatSillTop;
  }
  return height;
}

BOL TBoatInBay(FPD x, FPD y) {
  return hypot(x - BoatBayCenterX, y - BoatBayCenterY) <= BoatBayRadius;
}

BOL TBoatInWorld(FPD x, FPD y) {
  return Absolute(x) <= BoatWorldHalf && Absolute(y) <= BoatWorldHalf;
}

}  //< namespace iGeek
#endif
#endif
