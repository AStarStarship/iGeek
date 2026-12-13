// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekBoatWorldOceanH
#define _iGeekBoatWorldOceanH
#include <_Config.h>
#if _Seam >= _iGeekBoatWorldCore
#include "BoatConfig.h"
namespace iGeek {

/* Four directional deep-water waves. Deterministic: identical inputs give
   identical heights in every process and on every host. Phase offsets are
   fixed per sea state, not drawn per episode, so replay is exact. */
struct TBoatOcean
{
  FPD amplitude[4] = {0.55, 0.38, 0.26, 0.18};      //< m
  FPD wavelength[4] = {64.0, 41.0, 27.0, 17.0};     //< m
  FPD direction[4] = {0.35, -0.55, 1.10, 2.35};     //< radians from +X
  FPD phase[4] = {0.0, 1.7, 4.1, 5.6};              //< radians
};

/** Local free-surface sample. */
struct TBoatWater
{
  FPD height = 0;      //< eta above mean sea level, m
  FPD slope_x = 0;     //< d eta / d x
  FPD slope_y = 0;     //< d eta / d y
  FPD shoal = 1;       //< shallow-water attenuation actually applied
};

/** Evaluates the wave field at (x,y,t) and attenuates it by local depth.
 *  @param seabed  terrain height (negative underwater) at (x,y).
 *  Deep-water dispersion w = sqrt(g k) is used; shoaling scales height and
 *  slope by depth/(depth+2) clamped to [1/6, 1]. No current, no breaking. */
TBoatWater TBoatOceanAt(const TBoatOcean& ocean, FPD x, FPD y, FPD t,
                        FPD seabed);

/** Effective hull draft: full draft at rest, planing lift at speed.
 *  Draft(u) = clamp(DraftFlat - PlaningLift*u*u, DraftMin, DraftFlat). */
FPD TBoatDraft(FPD surge);

}  //< namespace iGeek
#endif
#endif
