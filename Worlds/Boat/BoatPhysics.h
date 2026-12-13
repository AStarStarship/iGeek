// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekBoatWorldPhysicsH
#define _iGeekBoatWorldPhysicsH
#include <_Config.h>
#if _Seam >= _iGeekBoatWorldCore
#include "BoatOcean.h"
namespace iGeek {

/* 3-DOF planar manoeuvring model: surge u, sway v, yaw rate r, in the hull
   frame, integrated in FP64. Added mass, quadratic drag, rudder side force
   and yaw moment, first-order wave drift, and shallow-water drag. No heave,
   pitch or roll dynamics: the hull is treated as always supported by the sea
   surface, and grounding is a contact condition applied by the environment.
   This is a reduced manoeuvring model, not a seakeeping or CFD model. */
struct TBoatParams
{
  FPD mass = BoatMass, yaw_inertia = BoatYawInertia;
  FPD added_surge = 0.08, added_sway = 0.90, added_yaw = 0.60;
  FPD drag_surge_linear = 120.0, drag_surge_quad = 55.0;
  FPD drag_sway_linear = 700.0, drag_sway_quad = 220.0;
  FPD drag_yaw_linear = 20000.0, drag_yaw_quad = 15000.0;
  FPD thrust_max = BoatThrustMax, thrust_reverse = BoatThrustReverse;
  FPD rudder_yaw = 180.0, rudder_sway = 45.0;
  FPD wave_force = 0.15, wave_yaw = 2000.0, sway_yaw = 100.0;
  FPD draft_flat = BoatDraftFlat, draft_min = BoatDraftMin;
  FPD planing_lift = 0.02;
  FPD shallow_drag = 2.5;
  FPD ground_drag = 24000.0;    //< N per metre of keel penetration
  FPD reverse_speed_cap = 4.0;  //< m/s astern
};

/** throttle and rudder are command fractions in [-1,1]; rudder > 0 turns
    the bow to port (counter-clockwise, +yaw). */
struct TBoatControl
{
  FPD throttle = 0, rudder = 0;
};

/** World-frame pose and body-frame velocities, FP64. */
struct alignas(ACPUCacheLineSize) TBoatState
{
  FPD x = 0, y = 0, heading = 0;
  FPD u = 0, v = 0, r = 0;
  FPD time = 0, distance = 0;
};

/** RK4 integration of the manoeuvring model.
 *  @return false for invalid input; state is untouched on invalid input.
 *  @pre dt finite in (0,0.02]; the caller applies hard grounding.
 */
BOL TBoatStep(TBoatState& boat, TBoatParams& params, TBoatControl& control,
              const TBoatOcean& ocean, FPD dt);

/** Body-frame surge at which the draft equals the given water depth. */
FPD TBoatPlaningSpeed(FPD depth);

}  //< namespace iGeek
#endif
#endif
