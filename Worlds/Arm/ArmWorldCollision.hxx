// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekArmWorldCollisionHXX
#define _iGeekArmWorldCollisionHXX
#include "ArmWorld.h"
#include "ArmWorldScene.hxx"
#include "ArmWorldKinematics.hxx"
#if _Seam >= _iGeekArmWorldCore
namespace iGeek {
using namespace ::_;
using namespace ::CTK;

/* Signed distance from every capsule sub-sample to the scene. */
void ArmCapsuleSdf(const ArmScene& scene, const FPD q[ArmWorldJoints],
                   FPD out[ArmWorldCapsulePoints]) {
  FPD pts[7][3], capsules[ArmWorldCapsulePoints][3];
  ArmFk6(q, pts);
  ArmCapsulePoints6(pts, capsules);
  for (ISC i = 0; i < ArmWorldCapsulePoints; ++i)
    out[i] = ArmSdfSample(scene, capsules[i], nullptr);
}

/* True when no capsule sub-sample penetrates the scene by more than the
   link radius: every SDF sample must be >= radius. */
BOL ArmCollisionFree(const ArmScene& scene, const FPD q[ArmWorldJoints],
                     FPD radius) {
  FPD sdf[ArmWorldCapsulePoints];
  ArmCapsuleSdf(scene, q, sdf);
  for (ISC i = 0; i < ArmWorldCapsulePoints; ++i)
    if (sdf[i] < radius) return false;
  return true;
}

/* True when no two non-adjacent links come within 2 * radius. Adjacent
   links meet at a joint by design and are skipped. */
BOL ArmSelfCollisionFree(const FPD q[ArmWorldJoints], FPD radius) {
  FPD pts[7][3], capsules[ArmWorldCapsulePoints][3];
  ArmFk6(q, pts);
  ArmCapsulePoints6(pts, capsules);
  FPD min_sq = 4 * radius * radius;
  for (ISC i = 0; i < ArmWorldCapsulePoints; ++i) {
    ISC link_i = i / ArmWorldLinkSamples;
    for (ISC j = i + 1; j < ArmWorldCapsulePoints; ++j) {
      ISC link_j = j / ArmWorldLinkSamples;
      ISC gap = link_i > link_j ? link_i - link_j : link_j - link_i;
      if (gap <= 1) continue;
      FPD dx = capsules[i][0] - capsules[j][0];
      FPD dy = capsules[i][1] - capsules[j][1];
      FPD dz = capsules[i][2] - capsules[j][2];
      if (dx * dx + dy * dy + dz * dz < min_sq) return false;
    }
  }
  return true;
}
} //< namespace iGeek
#endif
#endif
