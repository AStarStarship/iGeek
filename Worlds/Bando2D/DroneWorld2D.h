// Copyright AStarship <https://astarship.net>.
// Drone world environment for iGeek simulator.
//
// Chimera+: immutable → CamelCase, mutable → lower_snake_case.
//
// Task (public, 2026-12-14): hover-at-height + reach-gate. The drone starts
// from a seed-perturbed pose and must reach GoalHeight, hold it stably, and
// (when a target is set) reach the gate target. "Bando2D" = the fast C++ 6-DOF
// quadrotor with a 2-D viewer; it is NOT planar physics and is intentionally a
// distinct model from the Python Bando world (no cross-language parity).

#ifndef _iGeekDroneWorld2DH
#define _iGeekDroneWorld2DH
#if _Seam >= _iGeekDroneWorld2DCore
#include "DronePhysics.h"
#include "DroneParams.h"
#include "DroneState.h"
#include "DroneControl.h"
#include "Environment.h"
#include "Stringf.hpp"
namespace iGeek {
/* Episode status codes for the quadrotor world. */
enum DroneStatus : ISC {
  DroneRunning = 0, DroneTimeout = 1, DroneInvalid = 2,
  DroneSuccess = 3, DroneCrash = 4
};

/* Quadrotor environment simulation.
   Implements the iGeek Environment interface for use with the iGeek Gym.
   Control has two surfaces:
   - Step(ISC)        9 categorical thrust/torque actions (discrete).
   - StepControl()    raw [thrust, tau_phi, tau_theta, tau_psi] (continuous). */
class DroneWorld2D : public Environment {
 public:
  enum {
    ObservationLength = 12,
    MaxFrames = 1000,
    DroneActionCount = 9,
    HoldSteps = 50        //< consecutive in-band steps before DroneSuccess
  };
  static constexpr FPC GoalHeight = 5.0f;       //< hover target altitude, m
  static constexpr FPC HoverTolerance = 0.25f;  //< |z - GoalHeight| success band
  static constexpr FPC HoverVelTol = 0.25f;     //< |vz| success band, m/s
  static constexpr FPC TipTol = 0.10f;          //< attitude error band, rad
  static constexpr FPC GateRadius = 1.0f;       //< gate reach radius, m

  DroneWorld2D();
  DroneWorld2D(const DroneParams& params, IUD seed = 42);
  void ResetParams(const DroneParams& params) { params_ = params; }
  void Reset();
  void ResetSeed(IUD seed) { seed_ = seed; Reset(); }
  BOL Done() { return status_ != DroneRunning; }
  ISC Status() { return status_; }
  /* Set the gate target (horizontal position, at GoalHeight). Default (0,0) =
     directly above spawn: the task reduces to stable hover. */
  void SetTarget(FPD x, FPD y) { target_x_ = x; target_y_ = y; }
  /* Categorical action interface (thrust + torque commands). */
  FPC Step(ISC action);
  /* Raw actuator interface for learned continuous policies. */
  FPC StepControl(DroneControl& control);
  void Observe();
  const FPC* Observation() { return observation_; }
  DroneState& State() { return state_; }
  DroneParams& Params() { return params_; }
  FPD TargetX() { return target_x_; }
  FPD TargetY() { return target_y_; }
  FPD TipError();
  ISC HoverHold() { return hover_hold_; }
 private:
  DroneParams params_;
  DroneState state_;
  IUD seed_ = 42;
  ISC status_ = DroneRunning;
  ISC hover_hold_ = 0;
  FPD target_x_ = 0.0;
  FPD target_y_ = 0.0;
  FPC observation_[ObservationLength] = {};
};
} //< namespace iGeek
#endif
#endif
