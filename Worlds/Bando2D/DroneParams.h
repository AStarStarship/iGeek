// Copyright AStarship <https://astarship.net>.
// Drone parameters for a quadrotor physics model.
//
// Chimera+: immutable → CamelCase, mutable → lower_snake_case.

#ifndef _iGeekDroneWorldParamsH
#define _iGeekDroneWorldParamsH
#if _Seam >= _iGeekDroneWorld2DCore
namespace iGeek {
/* Quadrotor physical parameters in SI units. */
struct DroneParams {
  FPD mass = 1.5;               //< Total mass, kg
  FPD arm_length = 0.25;        //< Arm length from center to motor, m
  FPD Ixx = 0.015;              //< Moment of inertia Ixx, kg m^2
  FPD Iyy = 0.015;              //< Moment of inertia Iyy, kg m^2
  FPD Izz = 0.030;              //< Moment of inertia Izz, kg m^2 (Ixx + Iyy for flat X)
  FPD max_thrust = 30.0;        //< Maximum total thrust, N (~3x weight)
  FPD max_torque = 5.0;         //< Maximum torque per axis, N m
  FPD dt = 0.01;                //< Control frame, s
  FPD half_step = 0.005;        //< RK4 substep, s
};
} //< namespace iGeek
#endif
#endif
