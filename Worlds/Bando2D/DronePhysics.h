// Copyright AStarship <https://astarship.net>.
// Quadrotor flight dynamics: thrust, torque -> acceleration.
//
// Chimera+: immutable -> CamelCase, mutable -> lower_snake_case.

#ifndef _iGeekDroneWorldPhysicsH
#define _iGeekDroneWorldPhysicsH
#include "DroneParams.h"
#include "DroneState.h"
#include "DroneControl.h"
#if _Seam >= _iGeekDroneWorld2DCore
namespace iGeek {
using namespace CTK;

/* Convert Tait-Bryan ZYX (yaw-pitch-roll) to a row-major rotation matrix. */
void TaitBryanToMat(FPD roll, FPD pitch, FPD yaw, FPD R[3][3]);

/* Body z-axis (thrust direction) in world coordinates. */
void DroneThrustDirection(FPD roll, FPD pitch, FPD yaw, FPD dir[3]);

/* dp/dt = I^-1 * (tau - omega x (I * omega)) with diagonal inertia. */
void DroneAngularAccel(FPD Ixx, FPD Iyy, FPD Izz,
                       FPD p, FPD q, FPD r,
                       FPD tau_phi, FPD tau_theta, FPD tau_psi,
                       FPD dp[3]);

/* One RK4 integration frame: advance dt with bounded substeps. */
BOL DroneStep(DroneState& state, DroneParams& params, DroneControl& control);

/* Validate parameters: positive mass/inertia, 0 < half_step <= dt. */
BOL DroneParamsValid(DroneParams& params);

/* Validate state: all fields finite. */
BOL DroneStateValid(DroneState& state);
} //< namespace iGeek
#endif
#endif
