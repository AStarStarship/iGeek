// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekArmWorldConfigH
#define _iGeekArmWorldConfigH
#if _Seam >= _iGeekArmWorldCore
namespace iGeek {
/* ArmWorld: 6-DOF UR5e-class manipulator planning through a 32^3 voxel
   scene. All geometry is FP64, SI units (m, rad, s, N, kg). */
enum {
  ArmWorldJoints = 6,        //< Revolute joints in the DH chain.
  ArmWorldGrid = 32,         //< Voxel grid edge (cells).
  ArmWorldLinkSamples = 4,   //< Capsule sub-samples per link.
  ArmWorldCapsulePoints = 24 //< 6 links * 4 samples.
};
inline constexpr FPD ArmWorldCube = 1.6;         //< Workspace cube edge, m.
inline constexpr FPD ArmWorldDelta = 0.05;       //< Voxel cell size, m.
inline constexpr FPD ArmWorldLinkRadius = 0.04;  //< Link capsule radius, m.
inline constexpr FPD ArmWorldGravity = 9.81;     //< Gravity, m/s^2.
inline constexpr FPD ArmWorldPi = 3.14159265358979323846;
inline constexpr FPD ArmWorldDt = 0.005;         //< Plant frame, s (200 Hz).
} //< namespace iGeek
#endif
#endif
