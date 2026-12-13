// Copyright AStarship <https://astarship.net>.
// Sagittal 7-body biped: floating base (x, z, pitch) + hip/knee/ankle per leg.
// Real rigid-body dynamics with penalty ground contact, PD joint servos and
#pragma once
#ifndef _iGeekBodyWorldH
#define _iGeekBodyWorldH
#include "Environment.h"
#include "Stringf.hpp"
#if _Seam >= _iGeekBodyWorldCore
namespace iGeek {
using namespace ::_;

enum {
  BodyJoints = 6,   // hipL, kneeL, ankleL, hipR, kneeR, ankleR
  BodyDofs = 9,     // x, z, pitch + the 6 joints
  BodyBodies = 7,   // torso, thighL, shinL, footL, thighR, shinR, footR
  BodyObservation = 18,
  BodyActions = 4,
  BodyMaxFrames = 2500
};

enum BodyStatus {
  BodyRunning = 0, BodyFallen = 1, BodyTimeout = 2, BodyInvalid = 3
};

enum BodyAction {
  BodyHold = 0, BodyCrouch = 1, BodyStepForward = 2, BodyRecover = 3
};

/* Link parameters: index matches BodyBodies. `length` is the segment
   length, `com` the fraction of that length at which the COM sits. */
struct BodyParams {
  FPD mass[BodyBodies] = {30.0, 8.0, 4.0, 1.0, 8.0, 4.0, 1.0};
  FPD length[BodyBodies] = {0.60, 0.40, 0.40, 0.16, 0.40, 0.40, 0.16};
  FPD spin[BodyBodies] = {1.200, 0.106, 0.053, 0.002, 0.106, 0.053, 0.002};
  FPD com[BodyBodies] = {0.50, 0.50, 0.50, 2.00, 0.50, 0.50, 2.00};
  FPD torque_limit[BodyJoints] = {400., 400., 200., 400., 400., 200.};
  FPD kp[BodyJoints] = {1200., 1200., 400., 1200., 1200., 400.};
  FPD kd[BodyJoints] = {60., 60., 20., 60., 60., 20.};
  FPD stand[BodyJoints] = {0.05, -0.10, 0.05, 0.05, -0.10, 0.05};
  FPD hip_offset = 0.10;     //< lateral half-width, used as sagittal hip inset
  FPD dt = 0.002;            //< control frame, 500 Hz
  ISC substeps = 4;          //< RK-free semi-implicit substeps per frame
  FPD ground_stiffness = 2.0e5;
  FPD ground_damping = 4.0e3;
  FPD friction = 0.8;
  FPD gravity = 9.81;
};

/* Generalized state. q[0..2] is the floating base (x, z, pitch); q[3..8] are
   the six joint angles in radians. */
struct BodyState {
  FPD q[BodyDofs];
  FPD qd[BodyDofs];
};

struct BodyMetrics {
  IUD frames = 0, physics_steps = 0, contact_steps = 0;
  FPD min_z = 1e9, max_abs_pitch = 0, rms_torque = 0, max_torque = 0;
  FPD final_pelvis_z = 0, final_pitch = 0;
};

/* Point/energy helpers, all in the sagittal (x, z) plane. */
void BodyFk(const BodyState& s, const BodyParams& p,
                FPD points[9][2], FPD angles[BodyBodies]);
void BodyCom(const BodyState& s, const BodyParams& p, FPD com[2]);
FPD BodyPotential(const BodyState& s, const BodyParams& p);
void BodyMass(const BodyState& s, const BodyParams& p, FPD M[BodyDofs][BodyDofs]);
BOL BodySolve(FPD M[BodyDofs][BodyDofs], FPD b[BodyDofs], FPD x[BodyDofs]);
BOL BodyStep(BodyState& s, const BodyParams& p, const FPD torque[BodyJoints],
                 BodyMetrics* metrics = nullptr);
BOL BodyStateValid(const BodyState& s);

class ABodyEnv : public Environment {
 public:
  enum { ObservationLength = BodyObservation, MaxFrames = BodyMaxFrames };
  ABodyEnv();
  ABodyEnv(const BodyParams& params, IUD seed);
  void ResetParams(const BodyParams& params) { params_ = params; }
  void Reset();
  void ResetSeed(IUD seed) { seed_ = seed; Reset(); }
  BOL Done() { return status_ != BodyRunning; }
  ISC Status() { return status_; }
  FPC Step(ISC action);
  FPC StepControl(const FPD torque[BodyJoints]);
  void Observe();
  const FPC* Observation() { return observation_; }
  BodyState& State() { return state_; }
  BodyParams& Params() { return params_; }
  BodyMetrics& Metrics() { return metrics_; }
  EnvironmentManifest& Manifest() { return manifest_; }
  /* PD torque that holds the standing pose (baseline controller). */
  void HoldTorque(FPD torque[BodyJoints]);
 private:
  BodyParams params_;
  BodyState state_;
  BodyMetrics metrics_;
  IUD seed_ = 7;
  ISC status_ = BodyRunning;
  FPD target_[BodyJoints];
  FPC observation_[ObservationLength] = {};
};
}  //< namespace iGeek
#endif
#endif
