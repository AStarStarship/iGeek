// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekBoatWorldHXX
#define _iGeekBoatWorldHXX
#include <_Config.h>
#include "BoatWorld.h"
#include "BoatIsland.hxx"
#include "BoatOcean.hxx"
#include "BoatPhysics.hxx"
#include "BoatScenarios.hxx"
#include "../../Gym.h"
#include "../../CrabsTK/Math/Blas.h"
using namespace ::_;
#if _Seam >= _iGeekBoatWorldCore
namespace iGeek {

const CHA* TBoatStatusName(ISC status) {
  const CHA* names[] = {"running", "goal", "collision", "beached", "trapped",
                       "timeout", "invalid"};
  return status >= BoatRunning && status <= BoatInvalid ? names[status] : "?";
}

ABoatEnv::ABoatEnv(const TBoatScenario& scenario, IUD seed)
    : Environment("boatworld", 9), scenario_(scenario), seed_(seed) {
  /* The boat env IS the Environment, so it owns the Room and the manifest a
     joining agent reads. The Gym only batches it. */
  TSPrint(manifest_.name, ISW(ManifestNameLen), "boatworld");
  TSPrint(manifest_.version, ISW(ManifestVersionLen), "1.0");
  manifest_.kind = ManifestKindEnv;
  manifest_.domain = ManifestDomainRobotics;
  TSPrint(manifest_.description, ISW(ManifestDescriptionLen),
          "Boat piloting on a wave sea with a lagoon island");
  TSPrint(manifest_.modality, ISW(ManifestModalityLen), "vector");
  manifest_.reward_low = FPC(-12.0);
  manifest_.reward_high = FPC(12.0);
  manifest_.reward_higher_is_better = true;
  manifest_.determinism = ManifestDeterminismSeeded;
  manifest_.observation_count = ISC(ObservationLength);
  manifest_.action_count = ISC(ActionCount);
  manifest_.max_episode_steps = ISC(MaxFrames);
  manifest_.environment_count_max = ISC(GymEnvMax);
  TSPrint(manifest_.world_name, ISW(ManifestWorldLen), "BoatWorld");
  manifest_.seam_number = _iGeekBoatWorldCore;
  manifest_.manifest_version = ISC(1);
  Reset();
}

FPD ABoatEnv::GoalDistance() {
  return hypot(scenario_.goal_x - boat_.x, scenario_.goal_y - boat_.y);
}

FPD ABoatEnv::KeelDepth() {
  return TBoatDepth(ocean_, boat_.x, boat_.y, boat_.time);
}

void ABoatEnv::Reset() {
  boat_ = {};
  boat_.x = scenario_.start_x;
  boat_.y = scenario_.start_y;
  boat_.heading = scenario_.start_heading;
  metrics_ = {};
  status_ = BoatRunning;
  aground_frames_ = 0;
  grounded_ = false;
  // Seeded, small pose perturbation. No stochastic force and no policy.
  IUD rng = seed_ + IUD(0x9E3779B97F4A7C15ull);
  rng ^= rng >> 12; rng ^= rng << 25; rng ^= rng >> 27;
  boat_.x += (FPD(rng % 2001) / 1000.0 - 1.0) * 0.5;
  boat_.y += (FPD((rng >> 16) % 2001) / 1000.0 - 1.0) * 0.5;
  boat_.heading += (FPD((rng >> 32) % 2001) / 1000.0 - 1.0) * 0.02;
  const FPD values[] = {boat_.x, boat_.y, boat_.heading, boat_.u, boat_.v,
                        boat_.r, boat_.time};
  for (FPD value : values) if (!IsFinite(value)) {
    status_ = BoatInvalid; Observe(); return;
  }
  if (!TBoatInWorld(boat_.x, boat_.y)) {
    status_ = BoatInvalid; Observe(); return;
  }
  const FPD depth = TBoatDepth(ocean_, boat_.x, boat_.y, boat_.time);
  if (TBoatSeabed(boat_.x, boat_.y) > BoatSeaLevel - 0.05 || depth < 0.30) {
    // A scenario start on land is a broken scenario. A start aground in
    // shallow water is allowed: the agent must drive itself off.
    status_ = BoatInvalid; Observe(); return;
  }
  grounded_ = depth < BoatDraftFlat;
  metrics_.min_depth = depth;
  metrics_.max_speed = hypot(boat_.u, boat_.v);
  previous_goal_distance_ = GoalDistance();
  Observe();
}

FPC ABoatEnv::Step(ISC action) {
  if (Done()) return 0;
  if (action < 0 || action >= ActionCount) {
    status_ = BoatInvalid; Observe(); return -10;
  }
  TBoatControl control;
  control.throttle = FPD(action / 3) - 1.0;   //< 0 -> astern, 2 -> ahead
  control.rudder = 1.0 - FPD(action % 3);     //< 0 -> port, 1 -> starboard
  return StepControl(control);
}

FPC ABoatEnv::StepControl(TBoatControl& control) {
  if (Done()) return 0;
  const FPD before = GoalDistance();
  for (ISC substep = 0; substep < BoatSubsteps; ++substep) {
    TBoatState previous = boat_;
    const FPD speed = hypot(boat_.u, boat_.v);
    if (!TBoatStep(boat_, params_, control, ocean_, BoatPhysicsDt)) {
      if (!TBoatInWorld(boat_.x, boat_.y)) {
        // World edge: stop at the last valid pose, like a shore contact.
        boat_ = previous;
        boat_.u = 0; boat_.v = 0; boat_.r = 0;
        grounded_ = true;
      } else {
        status_ = BoatInvalid;
        break;
      }
    }
    ++metrics_.physics_steps;
    Contact(previous, speed);
    if (Done()) break;
    const FPD depth = TBoatDepth(ocean_, boat_.x, boat_.y, boat_.time);
    metrics_.min_depth = BoatMin(metrics_.min_depth, depth);
    metrics_.max_speed = BoatMax(metrics_.max_speed,
                                 hypot(boat_.u, boat_.v));
  }
  ++metrics_.frames;
  metrics_.distance = boat_.distance;
  if (!Done() && TBoatInBay(boat_.x, boat_.y)) ++metrics_.bay_frames;

  const FPD speed = hypot(boat_.u, boat_.v);
  if (grounded_ && speed < 0.25) {
    ++aground_frames_;
  } else {
    aground_frames_ = 0;
  }
  if (!Done() && aground_frames_ >= 30) {
    const BOL on_sill = Absolute(boat_.x) <= BoatSillHalfWidth + 1.0 &&
        boat_.y >= BoatSillMinY - 2.0 && boat_.y <= BoatSillMaxY + 2.0;
    if (TBoatInBay(boat_.x, boat_.y) || on_sill) {
      status_ = BoatTrapped;
      metrics_.trapped = true;
    } else {
      status_ = BoatBeached;
    }
    metrics_.beached = true;
  }
  if (!Done() && GoalDistance() < scenario_.goal_radius) status_ = BoatGoal;
  if (!Done() && metrics_.frames >= IUD(MaxFrames)) status_ = BoatTimeout;

  FPD reward = before - GoalDistance() - 0.001 - 0.01 * speed;
  if (status_ == BoatGoal) reward += 10.0;
  if (status_ == BoatCollision || status_ == BoatBeached ||
      status_ == BoatTrapped || status_ == BoatInvalid) reward -= 10.0;
  if (status_ == BoatTimeout) reward -= 5.0;
  previous_goal_distance_ = GoalDistance();
  Observe();
  return FPC(reward);
}

/** Hard shore contact: stop the hull at the waterline (or the last navigable
 *  sample) and classify the impact. Soft grounding only sets grounded_. */
BOL ABoatEnv::Contact(TBoatState& previous, FPD previous_speed) {
  const FPD seabed = TBoatSeabed(boat_.x, boat_.y);
  const FPD depth = TBoatDepth(ocean_, boat_.x, boat_.y, boat_.time);
  const BOL land = seabed > BoatSeaLevel - 0.05;
  if (!land && depth > 0.15) {
    const FPD draft = BoatClamp(params_.draft_flat -
        params_.planing_lift * boat_.u * boat_.u, params_.draft_min,
        params_.draft_flat);
    if (depth < draft) {
      if (!grounded_) ++metrics_.groundings;
      grounded_ = true;
    } else {
      grounded_ = false;
    }
    return false;
  }
  // Walk back along the substep to the last point with navigable water.
  FPD valid_fraction = 0;
  for (ISC i = 1; i <= 8; ++i) {
    const FPD f = FPD(i) / 8.0;
    const FPD x = previous.x + f * (boat_.x - previous.x);
    const FPD y = previous.y + f * (boat_.y - previous.y);
    if (TBoatSeabed(x, y) <= BoatSeaLevel - 0.05) valid_fraction = f;
    else break;
  }
  boat_.x = previous.x + valid_fraction * (boat_.x - previous.x);
  boat_.y = previous.y + valid_fraction * (boat_.y - previous.y);
  boat_.distance = previous.distance + hypot(boat_.x - previous.x,
                                             boat_.y - previous.y);
  boat_.u = 0; boat_.v = 0; boat_.r = 0;
  grounded_ = true;
  ++metrics_.groundings;
  if (previous_speed > 4.0) status_ = BoatCollision;
  return true;
}

void ABoatEnv::Observe() {
  for (ISC i = 0; i < ObservationLength; ++i) observation_[i] = 0;
  if (status_ == BoatInvalid) return;
  FPD seabed = 0;
  TBoatWater water;
  const FPD depth = TBoatDepth(ocean_, boat_.x, boat_.y, boat_.time,
                               &water, &seabed);
  const FPD ch = cos(boat_.heading), sh = sin(boat_.heading);
  observation_[0] = FPC(BoatClamp(boat_.u / 12.0, -2, 2));
  observation_[1] = FPC(BoatClamp(boat_.v / 4.0, -2, 2));
  observation_[2] = FPC(BoatClamp(boat_.r / 0.8, -2, 2));
  observation_[3] = FPC(sh);
  observation_[4] = FPC(ch);
  observation_[5] = FPC(BoatClamp(water.height, -2, 2));
  observation_[6] = FPC(BoatClamp(water.slope_x * ch + water.slope_y * sh,
                                  -1, 1) * 10.0);
  observation_[7] = FPC(BoatClamp(-water.slope_x * sh + water.slope_y * ch,
                                  -1, 1) * 10.0);
  observation_[8] = FPC(BoatClamp(depth / 12.0, -1, 1));
  observation_[9] = FPC(BoatClamp(TBoatDepth(ocean_,
      boat_.x + 0.5 * BoatLength * ch, boat_.y + 0.5 * BoatLength * sh,
      boat_.time) / 12.0, -1, 1));
  observation_[10] = FPC(BoatClamp(TBoatDepth(ocean_,
      boat_.x - 0.5 * BoatLength * ch, boat_.y - 0.5 * BoatLength * sh,
      boat_.time) / 12.0, -1, 1));
  const FPD angles[] = {0.0, 0.44, -0.44, 0.87, -0.87};
  for (ISC i = 0; i < 5; ++i) {
    const FPD a = boat_.heading + angles[i];
    const FPD px = boat_.x + 30.0 * cos(a);
    const FPD py = boat_.y + 30.0 * sin(a);
    const FPD d = TBoatDepth(ocean_, px, py, boat_.time);
    observation_[11 + i] = FPC(BoatClamp(d / 30.0, -1, 1));
  }
  const FPD dx = scenario_.goal_x - boat_.x;
  const FPD dy = scenario_.goal_y - boat_.y;
  const FPD bearing = BoatWrapAngle(atan2(dy, dx) - boat_.heading);
  observation_[16] = FPC(sin(bearing));
  observation_[17] = FPC(cos(bearing));
  observation_[18] = FPC(BoatClamp(hypot(dx, dy) / 600.0, 0, 1));
  observation_[19] = grounded_ ? 1 : 0;
  observation_[20] = TBoatInBay(boat_.x, boat_.y) ? 1 : 0;
  observation_[21] = metrics_.beached ? 1 : 0;
  observation_[22] = FPC(FPD(metrics_.frames) / FPD(MaxFrames));
  observation_[23] = FPC(BoatClamp(TBoatDraft(boat_.u) / 2.0, 0, 1));
}

}  //< namespace iGeek
#endif
#endif
