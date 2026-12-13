// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekBoatWorldScenariosHXX
#define _iGeekBoatWorldScenariosHXX
#include "BoatWorld.h"
#if _Seam >= _iGeekBoatWorldCore
namespace iGeek {

/* Four benchmark starts. They deliberately cover deep-water transit, the
   channel approach, a lagoon exit, and a coastal crossing. None of them
   carries a controller or a waypoint sequence beyond the single goal. */
static const TBoatScenario BoatScenarios[] = {
    {"open",    -240.0, -240.0,  0.1357,  200.0, -180.0, 15.0},
    {"bay",        0.0, -220.0,  1.5708,    0.0,   40.0, 12.0},
    {"escape",     0.0,   70.0, -1.5708,    0.0, -220.0, 15.0},
    {"transit", -220.0, -120.0,  0.0,     220.0, -120.0, 15.0},
};
constexpr ISC BoatScenarioCountConst =
    ISC(sizeof(BoatScenarios) / sizeof(BoatScenarios[0]));

const ISC TBoatScenarioCount() { return BoatScenarioCountConst; }

const TBoatScenario& TBoatScenarioAt(ISC index) {
  if (index < 0 || index >= BoatScenarioCountConst) index = 0;
  return BoatScenarios[index];
}

}  //< namespace iGeek
#endif
#endif
