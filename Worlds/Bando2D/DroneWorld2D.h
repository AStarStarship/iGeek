// Copyright AStarship <https://astarship.net>.
// Drone world environment for iGeek simulator.
//
// Chimera+: immutable → CamelCase, mutable → lower_snake_case.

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
enum DroneStatus : ISC { DroneRunning = 0, DroneTimeout = 1, DroneInvalid = 2 };

/* Quadrotor environment simulation.
   Implements the iGeek Environment interface for use with the iGeek Gym. */
class DroneWorld2D : public Environment {
 public:
  enum { ObservationLength = 12, MaxFrames = 1000, DroneActionCount = 9 };
  static constexpr FPC GoalHeight = 5.0f;
  DroneWorld2D();
  DroneWorld2D(const DroneParams& params, IUD seed = 42);
  void ResetParams(const DroneParams& params) { params_ = params; }
  void Reset();
  void ResetSeed(IUD seed) { seed_ = seed; Reset(); }
  BOL Done() { return status_ != DroneRunning; }
  ISC Status() { return status_; }
  /* Categorical action interface (thrust + torque commands). */
  FPC Step(ISC action);
  /* Raw actuator interface for learned continuous policies. */
  FPC StepControl(DroneControl& control);
  void Observe();
  const FPC* Observation() { return observation_; }
  DroneState& State() { return state_; }
  DroneParams& Params() { return params_; }
  FPD TargetX() { return 0; }  // DroneWorld2D has no fixed target
  FPD TargetY() { return 0; }
  FPD TipError() { return 0; }
 private:
  DroneParams params_;
  DroneState state_;
  IUD seed_ = 42;
  ISC status_ = DroneRunning;
  FPC observation_[ObservationLength] = {};
};
} //< namespace iGeek
#endif
#endif
