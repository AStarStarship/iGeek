// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekBoatWorldIslandH
#define _iGeekBoatWorldIslandH
#include <_Config.h>
#if _Seam >= _iGeekBoatWorldCore
#include "BoatConfig.h"
namespace iGeek {

/* Procedural island with a lagoon bay, in the x/y plane, z up.
   Land is h > 0; water is h < 0. The single analytic function below is the
   source of truth for the seabed; the geometry generator mirrors it for
   rendering. No grid, no noise tables: exact and replayable everywhere.

   Layout (metres):
     - island centred (0,0), base radius 150, crest ~22 m;
     - lagoon bay centred (0,40), radius 55, floor -6 m;
     - entrance channel |x| <= 7 from open sea (y < -150) to the bay;
     - sill across the channel at y in [-118,-108], |x| <= 9, raised to -1 m.

   A boat at rest drafts 1.35 m, so the sill is impassable slowly and passable
   on plane; a boat that loses speed inside the bay is stuck until it can build
   a run-up. That is the trapping mechanism, not a scripted wall. */
constexpr FPD BoatIslandCenterX = 0.0;
constexpr FPD BoatIslandCenterY = 0.0;
constexpr FPD BoatIslandRadius = 150.0;
constexpr FPD BoatIslandCrest = 24.0;     //< before the -2 m shore offset
constexpr FPD BoatBayCenterX = 0.0;
constexpr FPD BoatBayCenterY = 40.0;
constexpr FPD BoatBayRadius = 55.0;
constexpr FPD BoatBayFloor = -6.0;
constexpr FPD BoatChannelHalfWidth = 7.0;
constexpr FPD BoatChannelMinY = -165.0;
constexpr FPD BoatChannelMaxY = -12.0;   //< mouth meets the navigable bay rim
constexpr FPD BoatSillHalfWidth = 9.0;
constexpr FPD BoatSillTop = -1.0;         //< 1 m of water over the bar
constexpr FPD BoatSillMinY = -118.0;
constexpr FPD BoatSillMaxY = -108.0;

/** Seabed height at (x,y): negative underwater, positive on land. */
FPD TBoatSeabed(FPD x, FPD y);

/** True when (x,y) is inside the bay bowl (the trap region). */
BOL TBoatInBay(FPD x, FPD y);

/** True when (x,y) is inside the playable square. */
BOL TBoatInWorld(FPD x, FPD y);

}  //< namespace iGeek
#endif
#endif
