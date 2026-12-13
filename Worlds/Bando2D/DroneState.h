// Copyright AStarship <https://astarship.net>.
// Drone state: position, orientation, velocities.
//
// Chimera+: immutable → CamelCase, mutable → lower_snake_case.

#ifndef _iGeekDroneWorldStateH
#define _iGeekDroneWorldStateH
#if _Seam >= _iGeekDroneWorld2DCore
namespace iGeek {
/* Drone state aligned to cache line for SIMD-friendly access. */
struct alignas(ACPUCacheLineSize) DroneState {
  FPD x = 0, y = 0, z = 0;       //< Position, m (NED or ENU frame)
  FPD roll = 0, pitch = 0, yaw = 0; //< Tait-Bryan angles, rad (ZYX order)
  FPD vx = 0, vy = 0, vz = 0;     //< Linear velocities, m/s
  FPD wx = 0, wy = 0, wz = 0;     //< Angular velocities, rad/s
  FPD time = 0;                    //< Simulated time, s
};
} //< namespace iGeek
#endif
#endif
