// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekArmWorldH
#define _iGeekArmWorldH
#include "ArmConfig.h"
#if _Seam >= _iGeekArmWorldCore
namespace iGeek {
using namespace ::_;
using namespace ::CTK;

/* UR5e-class 6R parameters. Link i spans joint i to joint i+1; its COM sits
   at the segment midpoint and inertia_i is the scalar COM spin inertia.
   Torque/velocity limits follow the UR5e datasheet (150 N m shoulder,
   28 N m wrist, ~3.15 rad/s). */
struct ArmParams6D {
  FPD mass[ArmWorldJoints] =
      {3.7, 8.393, 2.275, 1.219, 1.219, 0.1879};
  FPD inertia[ArmWorldJoints] =
      {0.0103, 0.0522, 0.0228, 0.0032, 0.0032, 0.0100};
  FPD torque_limit[ArmWorldJoints] =
      {150.0, 150.0, 150.0, 28.0, 28.0, 28.0};
  FPD velocity_limit[ArmWorldJoints] =
      {3.15, 3.15, 3.15, 3.20, 3.20, 3.20};
  FPD damping[ArmWorldJoints] = {0.10, 0.10, 0.10, 0.02, 0.02, 0.01};
  FPD kp[ArmWorldJoints] = {600, 600, 600, 200, 200, 150};
  FPD kd[ArmWorldJoints] = {45, 45, 45, 15, 15, 10};
  FPD dt = ArmWorldDt;          //< Plant frame, s (200 Hz).
  FPD clearance = 0.01;         //< Extra collision margin, m.
};

/* Joint-space state of the plant. */
struct alignas(ACPUCacheLineSize) TArmState6D {
  FPD q[ArmWorldJoints] = {};   //< Joint angles, rad.
  FPD qd[ArmWorldJoints] = {};  //< Joint velocities, rad/s.
  FPD time = 0;                 //< Simulated time, s.
  FPD tip[3] = {};              //< Tool tip position, m (FK cache).
};

/* Joint torques, N m. Clamped to torque_limit in ArmPlantStep. */
struct TArmControl6D {
  FPD tau[ArmWorldJoints] = {};
};

/* Plant telemetry. */
struct ArmMetrics6D {
  FPD max_torque_util = 0;   //< max |tau| / limit over the run.
  FPD max_tip_speed = 0;     //< max |tip velocity|, m/s.
  FPD goal_error = 0;        //< |tip(q) - tip(goal)|, m.
  FPD tracking_rms = 0;      //< RMS joint tracking error, rad.
  IUD frames = 0, physics_steps = 0;
  IUD collisions = 0, collision_free_frames = 0;
};

/* One 0.005 s frame of the PD torque-limited rigid-body plant.
   Torques are clamped, accelerations come from M(q) qdd = tau - C(q,qd)qd
   - g(q), integration is semi-implicit Euler. Joint angles wrap-free clamp
   to [-pi, pi]; velocities clamp to velocity_limit.
   @return false for invalid inputs; state is untouched. */
BOL ArmPlantStepPd(TArmState6D& state, const FPD target[ArmWorldJoints],
                   const ArmParams6D& params);
BOL ArmPlantStep(TArmState6D& state, const TArmControl6D& control,
                 const ArmParams6D& params);

/* PD torque toward a joint target: tau = kp (target - q) - kd qd, clamped
   by ArmPlantStep. Writes control.tau. */
void ArmPdControl(const TArmState6D& state, const FPD target[ArmWorldJoints],
                  const ArmParams6D& params, TArmControl6D& control);

/* True when every field is finite. */
BOL ArmStateValid6(const TArmState6D& state);
/* True when parameters are positive and finite. */
BOL ArmParamsValid6(const ArmParams6D& params);
} //< namespace iGeek
#endif
#endif
