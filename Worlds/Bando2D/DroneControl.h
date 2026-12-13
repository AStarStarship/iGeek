// Copyright AStarship <https://astarship.net>.
// Drone control inputs: thrust and torques for quadrotor.
//
// Chimera+: immutable → CamelCase, mutable → lower_snake_case.

#ifndef _iGeekDroneWorldControlH
#define _iGeekDroneWorldControlH
#if _Seam >= _iGeekDroneWorld2DCore
namespace iGeek {
/* Control inputs for a quadrotor: total thrust and body torques. */
struct DroneControl {
  FPD thrust = 0;       //< Total vertical thrust, N
  FPD tau_phi = 0;      //< Roll torque, N m (about body x-axis)
  FPD tau_theta = 0;    //< Pitch torque, N m (about body y-axis)
  FPD tau_psi = 0;      //< Yaw torque, N m (about body z-axis)
};
} //< namespace iGeek
#endif
#endif
