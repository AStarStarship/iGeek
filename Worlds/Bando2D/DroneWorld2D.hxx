// Copyright AStarship <https://astarship.net>.
// Drone world environment implementation.
//
// Chimera+: immutable → CamelCase, mutable → lower_snake_case.

#pragma once
#ifndef _iGeekDroneWorld2DHXX
#define _iGeekDroneWorld2DHXX
#include "DroneWorld2D.h"
#include "DronePhysics.h"
#if _Seam >= _iGeekDroneWorld2DCore
namespace iGeek {
using namespace CTK;

DroneWorld2D::DroneWorld2D() : DroneWorld2D(DroneParams(), 42) {}

DroneWorld2D::DroneWorld2D(const DroneParams& params, IUD seed)
    : Environment("droneworld", 1), params_(params), seed_(seed) {
  /* The drone world IS the Environment, so it owns the Room and the manifest
     that a joining agent reads. The Gym only batches it. */
  TSPrint(manifest_.name, ISW(ManifestNameLen), "droneworld");
  TSPrint(manifest_.version, ISW(ManifestVersionLen), "1.0");
  manifest_.kind = ManifestKindEnv;
  manifest_.domain = ManifestDomainRobotics;
  TSPrint(manifest_.description, ISW(ManifestDescriptionLen),
          "quadrotor physics environment with SCRIPT protocol support");
  TSPrint(manifest_.modality, ISW(ManifestModalityLen), "vector");
  manifest_.reward_low = FPC(-1.0);
  manifest_.reward_high = FPC(1.0);
  manifest_.reward_higher_is_better = true;
  manifest_.determinism = ManifestDeterminismSeeded;
  manifest_.observation_count = ISC(ObservationLength);
  manifest_.action_count = ISC(DroneActionCount);
  manifest_.max_episode_steps = ISC(MaxFrames);
  manifest_.environment_count_max = ISC(GymEnvMax);
  TSPrint(manifest_.world_name, ISW(ManifestWorldLen), "DroneWorld2D");
  manifest_.seam_number = _iGeekDroneWorld2DCore;
  manifest_.manifest_version = ISC(1);
  Reset();
}

void DroneWorld2D::Reset() {
  state_ = DroneState();  // zero state
  status_ = DroneRunning;
}

FPC DroneWorld2D::Step(ISC action) {
  if (Done()) return 0;
  /* Map categorical action to DroneControl.
     Actions:
     0: hover (zero control)
     1: increase thrust
     2: decrease thrust
     3: roll left
     4: roll right
     5: pitch forward
     6: pitch backward
     7: yaw left
     8: yaw right
  */
  if (action < 0 || action >= DroneActionCount) {
    status_ = DroneInvalid;
    return -10;
  }
  DroneControl control = {};
  FPD tau = 1.0;  // control magnitude
  switch (action) {
    case 0: /* Hover: positive thrust to maintain altitude */
      control.thrust = 15.0;  // ~10N thrust (near weight of 1.5kg drone)
      break;
    case 1: /* Increase thrust */
      control.thrust = params_.max_thrust * 0.5;
      break;
    case 2: /* Decrease thrust */
      control.thrust = 5.0;
      break;
    case 3: /* Roll left */
      control.tau_phi = -tau;
      break;
    case 4: /* Roll right */
      control.tau_phi = tau;
      break;
    case 5: /* Pitch forward */
      control.tau_theta = -tau;
      break;
    case 6: /* Pitch backward */
      control.tau_theta = tau;
      break;
    case 7: /* Yaw left */
      control.tau_psi = -tau;
      break;
    case 8: /* Yaw right */
      control.tau_psi = tau;
      break;
  }
  return StepControl(control);
}

FPC DroneWorld2D::StepControl(DroneControl& control) {
  if (Done()) return 0;
  if (!DroneParamsValid(params_) || !iGeek::IsFinite(control.thrust) ||
      !iGeek::IsFinite(control.tau_phi) || !iGeek::IsFinite(control.tau_theta) ||
      !iGeek::IsFinite(control.tau_psi)) {
    status_ = DroneInvalid;
    return -10;
  }
  bool ok = DroneStep(state_, params_, control);
  if (!ok) {
    status_ = DroneInvalid;
    return -10;
  }
  /* Sparse reward: positive if we've gained height, negative if we've lost it. */
  FPC reward = 0.0;
  if (state_.z > 5.0) {
    reward = 0.1;
  } else if (state_.z < 0) {
    reward = -1.0;  // crashed
  }
  if (!Done() && state_.time >= IUD(MaxFrames * params_.dt)) status_ = DroneTimeout;
  return reward;
}

void DroneWorld2D::Observe() {
  if (status_ == DroneInvalid) return;
  observation_[0] = FPC(state_.x / 10.0);  // normalized position
  observation_[1] = FPC(state_.y / 10.0);
  observation_[2] = FPC(state_.z / 20.0);  // normalized height
  observation_[3] = FPC(state_.roll / 3.14159265358979);  // normalized roll
  observation_[4] = FPC(state_.pitch / 3.14159265358979);  // normalized pitch
  observation_[5] = FPC(state_.yaw / 6.28318530717959);  // normalized yaw
  observation_[6] = FPC(state_.vx / 5.0);  // normalized velocity
  observation_[7] = FPC(state_.vy / 5.0);
  observation_[8] = FPC(state_.vz / 5.0);
  observation_[9] = FPC(state_.wx / 2.0);  // normalized angular rates
  observation_[10] = FPC(state_.wy / 2.0);
  observation_[11] = FPC(state_.wz / 2.0);
}

} //< namespace iGeek
#endif
#endif
