// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekArmWorldHXX
#define _iGeekArmWorldHXX
#include "ArmWorld.h"
#include "ArmWorldKinematics.hxx"
#include "ArmWorldScene.hxx"
#include "ArmWorldCollision.hxx"
#include "ArmWorldPlant.hxx"
#if _Seam >= _iGeekArmWorldCore
namespace iGeek {
using namespace ::_;
using namespace ::CTK;

/* A 6-DOF arm task: one procedural scene plus a solvable (start, goal)
   joint pair. The environment advances the 200 Hz plant; planning is the
   caller's job: an external planner hands back a joint-space trajectory and
   the plant executes it. */
class AArmWorldEnv {
 public:
  AArmWorldEnv() { Reset(ArmPillarForest, 7); }
  AArmWorldEnv(ISC archetype, IUD seed) { Reset(archetype, seed); }
  void Reset(ISC archetype, IUD seed) {
    archetype_ = archetype;
    seed_ = seed;
    ArmSceneBuild(scene_, archetype, seed);
    arm_ = TArmState6D();
    metrics_ = ArmMetrics6D();
    task_valid_ = DrawTask();
    if (task_valid_) {
      for (ISC i = 0; i < ArmWorldJoints; ++i) arm_.q[i] = start_q_[i];
    } else {
      for (ISC i = 0; i < ArmWorldJoints; ++i) {
        start_q_[i] = 0;
        goal_q_[i] = 0;
      }
    }
    ArmTip6(arm_.q, arm_.tip);
    done_ = false;
  }
  void ResetSeed(IUD seed) { Reset(archetype_, seed); }
  void ResetArchetype(ISC archetype) { Reset(archetype, seed_); }

  /* One 200 Hz frame with explicit joint torques. */
  BOL StepControl(const TArmControl6D& control) {
    if (done_) return false;
    FPD tip_before[3] = {arm_.tip[0], arm_.tip[1], arm_.tip[2]};
    if (!ArmPlantStep(arm_, control, params_)) return false;
    FPD util = 0;
    for (ISC i = 0; i < ArmWorldJoints; ++i) {
      FPD u = Absolute(control.tau[i]) / params_.torque_limit[i];
      if (u > util) util = u;
    }
    if (util > metrics_.max_torque_util) metrics_.max_torque_util = util;
    FPD dx = arm_.tip[0] - tip_before[0];
    FPD dy = arm_.tip[1] - tip_before[1];
    FPD dz = arm_.tip[2] - tip_before[2];
    FPD speed = SquareRoot(dx * dx + dy * dy + dz * dz) / params_.dt;
    if (speed > metrics_.max_tip_speed) metrics_.max_tip_speed = speed;
    if (ArmCollisionFree(scene_, arm_.q, CollisionRadius()))
      ++metrics_.collision_free_frames;
    else
      ++metrics_.collisions;
    FPD goal_tip[3];
    ArmTip6(goal_q_, goal_tip);
    FPD gx = arm_.tip[0] - goal_tip[0];
    FPD gy = arm_.tip[1] - goal_tip[1];
    FPD gz = arm_.tip[2] - goal_tip[2];
    metrics_.goal_error = SquareRoot(gx * gx + gy * gy + gz * gz);
    FPD sq = 0;
    for (ISC i = 0; i < ArmWorldJoints; ++i) {
      FPD d = goal_q_[i] - arm_.q[i];
      sq += d * d;
    }
    metrics_.tracking_rms = SquareRoot(sq / FPD(ArmWorldJoints));
    ++metrics_.frames;
    ++metrics_.physics_steps;
    return true;
  }
  /* One frame of PD control toward the goal joint vector (the plant
     validator's simple executor; the benchmark's planner supplies paths). */
  BOL StepTowardGoal() {
    TArmControl6D control;
    ArmPdControl(arm_, goal_q_, params_, control);
    return StepControl(control);
  }
  /* One frame of PD control toward an arbitrary joint waypoint. */
  BOL StepToward(const FPD waypoint[ArmWorldJoints]) {
    TArmControl6D control;
    ArmPdControl(arm_, waypoint, params_, control);
    return StepControl(control);
  }
  BOL Settled(FPD tolerance) const {
    for (ISC i = 0; i < ArmWorldJoints; ++i)
      if (Absolute(goal_q_[i] - arm_.q[i]) > tolerance) return false;
    return true;
  }

  TArmState6D& State() { return arm_; }
  ArmScene& Scene() { return scene_; }
  ArmMetrics6D& Metrics() { return metrics_; }
  ArmParams6D& Params() { return params_; }
  const FPD* Start() const { return start_q_; }
  const FPD* Goal() const { return goal_q_; }
  BOL TaskValid() const { return task_valid_; }
  ISC Archetype() const { return archetype_; }
  FPD CollisionRadius() const {
    return ArmWorldLinkRadius + params_.clearance;
  }

 private:
  ArmScene scene_;
  ArmParams6D params_;
  TArmState6D arm_;
  ArmMetrics6D metrics_;
  FPD start_q_[ArmWorldJoints] = {};
  FPD goal_q_[ArmWorldJoints] = {};
  IUD seed_ = 7;
  ISC archetype_ = ArmPillarForest;
  BOL done_ = false, task_valid_ = false;

  /* Draw a collision-free, self-collision-free (start, goal) pair whose
     tips are at least 5 cm apart. Deterministic in (archetype, seed). */
  BOL DrawTask() {
    IUD rng = seed_ * 2654435761ull + IUD(archetype_) + 0xD1B54A32D192ED03ull;
    for (ISC attempt = 0; attempt < 2000; ++attempt) {
      FPD q0[ArmWorldJoints], q1[ArmWorldJoints];
      for (ISC i = 0; i < ArmWorldJoints; ++i)
        q0[i] = (ArmUnitRandom(rng) * 2 - 1) * ArmWorldPi;
      for (ISC i = 0; i < ArmWorldJoints; ++i)
        q1[i] = (ArmUnitRandom(rng) * 2 - 1) * ArmWorldPi;
      FPD radius = ArmWorldLinkRadius + params_.clearance;
      if (!ArmCollisionFree(scene_, q0, radius) ||
          !ArmSelfCollisionFree(q0, radius)) continue;
      if (!ArmCollisionFree(scene_, q1, radius) ||
          !ArmSelfCollisionFree(q1, radius)) continue;
      FPD t0[3], t1[3];
      ArmTip6(q0, t0);
      ArmTip6(q1, t1);
      FPD dx = t0[0] - t1[0], dy = t0[1] - t1[1], dz = t0[2] - t1[2];
      if (SquareRoot(dx * dx + dy * dy + dz * dz) <= 0.05) continue;
      for (ISC i = 0; i < ArmWorldJoints; ++i) {
        start_q_[i] = q0[i];
        goal_q_[i] = q1[i];
      }
      return true;
    }
    return false;
  }
};
} //< namespace iGeek
#endif
#endif
