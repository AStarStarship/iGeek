// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekBoatWorldH
#define _iGeekBoatWorldH
#include "BoatConfig.h"
#include "BoatIsland.h"
#include "BoatOcean.h"
#include "BoatPhysics.h"
#include "Environment.h"
#include "Stringf.hpp"
#if _Seam >= _iGeekBoatWorldCore
namespace iGeek {

enum {
  BoatRunning, BoatGoal, BoatCollision, BoatBeached, BoatTrapped,
  BoatTimeout, BoatInvalid
};

/* Discrete actions: throttle in {astern, idle, ahead} x rudder in
   {port, midships, starboard}. Index = throttle_index * 3 + rudder_index. */
enum {
  BoatAstern = 0, BoatIdle = 1, BoatAhead = 2,
};

const CHA* TBoatStatusName(ISC status);

struct TBoatMetrics
{
  FPD max_speed = 0, min_depth = 1e9, distance = 0;
  IUD frames = 0, physics_steps = 0, groundings = 0, bay_frames = 0;
  BOL beached = false, trapped = false;
};

/* One benchmark scenario. A scenario fixes the start pose, the goal and the
   goal radius. It contains no controller: agents drive every frame. */
struct TBoatScenario
{
  const CHA* name = "open";
  FPD start_x = 0, start_y = 0, start_heading = 0;
  FPD goal_x = 0, goal_y = 0, goal_radius = 15;
};

const ISC TBoatScenarioCount();
const TBoatScenario& TBoatScenarioAt(ISC index);

/* Native boat environment: a Room/thread an agent can join.
   The action interface is the 9-way discrete command above; StepControl is the
   raw continuous actuator interface for learned policies and physics tests.
   No autopilot, no route planner, no hidden controller. */
class ABoatEnv : public Environment
{
 public:
  enum {
    ObservationLength = BoatObservationLength,
    ActionCount = BoatActionCount,
    MaxFrames = BoatMaxFrames,
  };
  ABoatEnv(const TBoatScenario& scenario, IUD seed = 1);
  void Reset();
  void ResetSeed(IUD seed) { seed_ = seed; Reset(); }
  BOL Done() { return status_ != BoatRunning; }
  ISC Status() { return status_; }
  ISC Frames() { return ISC(metrics_.frames); }
  FPC Step(ISC action = BoatIdle * 3 + 1);
  FPC StepControl(TBoatControl& control);
  void Observe();
  const FPC* Observation() { return observation_; }
  TBoatState& State() { return boat_; }
  TBoatMetrics& Metrics() { return metrics_; }
  TBoatParams& Params() { return params_; }
  TBoatOcean& Ocean() { return ocean_; }
  const TBoatScenario& Scenario() { return scenario_; }
  FPD GoalDistance();
  /** Water depth under the keel at the current pose. */
  FPD KeelDepth();

 private:
  TBoatScenario scenario_;
  TBoatState initial_, boat_;
  TBoatParams params_;
  TBoatOcean ocean_;
  TBoatMetrics metrics_;
  FPC observation_[ObservationLength] = {};
  IUD seed_ = 1;
  ISC status_ = BoatRunning;
  IUD aground_frames_ = 0;
  BOL grounded_ = false;
  FPD previous_goal_distance_ = 0;
  BOL Contact(TBoatState& previous, FPD previous_speed);
};

}  //< namespace iGeek
#endif
#endif
