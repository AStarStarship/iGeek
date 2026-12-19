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
          "quadrotor hover-and-reach-gate task with discrete + continuous control");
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

/* Seed-derived initial pose/attitude: deterministic per seed, varied across
   seeds. Only altitude (pose) and yaw (attitude) are perturbed so the first
   task stays a clean, provably-learnable hover; x/y/roll/pitch/velocity
   perturbation is a later increment (it couples lateral + attitude control). */
void DroneWorld2D::Reset() {
  state_ = DroneState();
  status_ = DroneRunning;
  hover_hold_ = 0;
  IUD s = seed_ ? seed_ : 1;
  auto draw = [&s]() -> FPD {
    s = s * 6364136223846793005ULL + 1442695040888963407ULL;
    return FPD((s >> 11) & 0xFFFFFFFFu) / FPD(0xFFFFFFFFu);
  };
  state_.z = 1.0 + draw() * 7.0;                 // [1, 8) m: below & above GoalHeight
  state_.yaw = (draw() * 2.0 - 1.0) * 3.14159265358979;  // [-pi, pi) rad
}

FPD DroneWorld2D::TipError() {
  return ::_::SquareRoot(state_.roll * state_.roll + state_.pitch * state_.pitch);
}

FPC DroneWorld2D::Step(ISC action) {
  if (Done()) return 0;
  /* Categorical actions: hover / thrust up / thrust down / roll / pitch / yaw.
     Hover is EXACT trim (mass * g) so it no longer climbs (the old 15 N hover
     vs 14.715 N weight induced the unbounded-climb defect); up/down are clear
     climb/descend magnitudes. */
  if (action < 0 || action >= DroneActionCount) {
    status_ = DroneInvalid;
    return -10;
  }
  DroneControl control = {};
  FPD tau = 1.0;  // control magnitude
  const FPD trim = params_.mass * 9.81;
  switch (action) {
    case 0: control.thrust = trim;                    break;  // hover (trim)
    case 1: control.thrust = params_.max_thrust * 0.8f; break;  // climb
    case 2: control.thrust = trim * 0.3f;             break;  // descend
    case 3: control.tau_phi = -tau;                   break;  // roll left
    case 4: control.tau_phi = tau;                    break;  // roll right
    case 5: control.tau_theta = -tau;                 break;  // pitch forward
    case 6: control.tau_theta = tau;                  break;  // pitch backward
    case 7: control.tau_psi = -tau;                   break;  // yaw left
    case 8: control.tau_psi = tau;                    break;  // yaw right
  }
  return StepControl(control);
}

FPC DroneWorld2D::StepControl(DroneControl& control) {
  if (Done()) return 0;
  if (!DroneParamsValid(params_) || !iGeek::IsFinite(control.thrust) ||
      !iGeek::IsFinite(control.tau_phi) || !iGeek::IsFinite(control.tau_theta) ||
      !iGeek::IsFinite(control.tau_psi)) {
    status_ = DroneInvalid;
    return -1.0f;
  }
  bool ok = DroneStep(state_, params_, control);
  if (!ok) {
    status_ = DroneInvalid;
    return -1.0f;
  }
  /* Crash: below ground. Terminal, worst reward. */
  if (state_.z < 0.0) {
    status_ = DroneCrash;
    return -1.0f;
  }
  /* Dense shaped reward toward (GoalHeight, gate target, upright). At the
     target the reward is +1.0 per step; altitude error and tilt shrink it.
     Velocity is deliberately NOT in the reward: on the discrete 9-action
     surface any velocity term makes the first climb step pay less than
     hovering, trapping PPO in the spawn pose. Settling is enforced by the
     success band and the continuous trim proof instead. Clamped to [-1,1]. */
  const FPD alt_err = ::_::Absolute(state_.z - GoalHeight);
  const FPD vz_abs = ::_::Absolute(state_.vz);
  const FPD tip = TipError();
  const FPD dx = state_.x - target_x_;
  const FPD dy = state_.y - target_y_;
  const FPD horiz = ::_::SquareRoot(dx * dx + dy * dy);
  FPC reward = 1.0f - 0.30f * FPC(alt_err) - 0.05f * FPC(tip) -
               0.005f * FPC(horiz);
  if (reward > 1.0f) reward = 1.0f;
  if (reward < -1.0f) reward = -1.0f;
  /* Success: sustained hover in the band (and inside GateRadius of the target,
     trivially true when the target is above spawn). */
  const BOL in_band = (alt_err < HoverTolerance) && (vz_abs < HoverVelTol) &&
                      (tip < TipTol) && (horiz < GateRadius);
  if (in_band) {
    if (++hover_hold_ >= HoldSteps) {
      status_ = DroneSuccess;
      return 1.0f;
    }
  } else {
    hover_hold_ = 0;
  }
  /* Timeout on the frame budget. */
  if (state_.time >= FPD(MaxFrames) * params_.dt) status_ = DroneTimeout;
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
