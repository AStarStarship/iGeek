// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekBoatWorldOceanHXX
#define _iGeekBoatWorldOceanHXX
#include "BoatOcean.h"
#include "../../CrabsTK/Math/Blas.h"
using namespace ::_;
#if _Seam >= _iGeekBoatWorldCore
namespace iGeek {

TBoatWater TBoatOceanAt(const TBoatOcean& ocean, FPD x, FPD y, FPD t,
                        FPD seabed) {
  TBoatWater water;
  const FPD depth = BoatSeaLevel - seabed;
  const FPD shoal = BoatClamp(depth / (depth + 2.0), 1.0 / 6.0, 1.0);
  water.shoal = shoal;
  FPD height = 0, slope_x = 0, slope_y = 0;
  for (ISC i = 0; i < 4; ++i) {
    const FPD k = 2.0 * BoatPi / ocean.wavelength[i];
    const FPD omega = SquareRoot(BoatGravity * k);
    const FPD dx = cos(ocean.direction[i]);
    const FPD dy = sin(ocean.direction[i]);
    const FPD phase = k * (dx * x + dy * y) - omega * t + ocean.phase[i];
    height += ocean.amplitude[i] * sin(phase);
    const FPD slope = ocean.amplitude[i] * k * cos(phase);
    slope_x += slope * dx;
    slope_y += slope * dy;
  }
  water.height = height * shoal;
  water.slope_x = slope_x * shoal;
  water.slope_y = slope_y * shoal;
  return water;
}

FPD TBoatDraft(FPD surge) {
  const FPD lift = 0.02 * surge * surge;
  return BoatClamp(BoatDraftFlat - lift, BoatDraftMin, BoatDraftFlat);
}

}  //< namespace iGeek
#endif
#endif
