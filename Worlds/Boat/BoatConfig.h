// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekBoatWorldConfigH
#define _iGeekBoatWorldConfigH
#include <_Config.h>
#if _Seam >= _iGeekBoatWorldCore
namespace iGeek {

/* BoatWorld constants. All lengths in metres, times in seconds, FP64 maths.
   The control step is 60 Hz with four 240 Hz physics substeps. */
enum {
  BoatObservationLength = 24,
  BoatActionCount = 9,      //< 3 throttle x 3 rudder; see BoatAction* below.
  BoatMaxFrames = 3600,     //< 60 s at 60 Hz control.
  BoatSubsteps = 4,
};

constexpr FPD BoatWorldHalf = 320.0;      //< playable |x|,|y| <= 320 m.
constexpr FPD BoatSeaLevel = 0.0;         //< mean free surface, z up.
constexpr FPD BoatControlDt = 1.0 / 60.0;
constexpr FPD BoatPhysicsDt = 1.0 / 240.0;
constexpr FPD BoatGravity = 9.80665;
constexpr FPD BoatPi = 3.14159265358979323846;

/* Hull, in metres / kilograms / SI. A 6.5 m planing skiff: full draft at rest,
   roughly 0.55 m once on plane above ~6 m/s. */
constexpr FPD BoatDraftFlat = 1.35;
constexpr FPD BoatDraftMin = 0.55;
constexpr FPD BoatLength = 6.5;
constexpr FPD BoatBeam = 2.2;
constexpr FPD BoatMass = 900.0;
constexpr FPD BoatYawInertia = 2400.0;
constexpr FPD BoatThrustMax = 4500.0;     //< forward, N
constexpr FPD BoatThrustReverse = 1800.0; //< astern, N

inline FPD BoatClamp(FPD value, FPD low, FPD high) {
  return value < low ? low : value > high ? high : value;
}
inline FPD BoatMin(FPD a, FPD b) { return a < b ? a : b; }
inline FPD BoatMax(FPD a, FPD b) { return a > b ? a : b; }
inline FPD BoatWrapAngle(FPD angle) {
  return atan2(sin(angle), cos(angle));
}

}  //< namespace iGeek
#endif
#endif
