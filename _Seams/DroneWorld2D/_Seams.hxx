// Copyright AStarship <https://astarship.net>.
#include "../../Gym.h"
#include "../../Worlds/Bando2D/DronePhysics.hxx"
#include "../../Worlds/Bando2D/DroneWorld2D.hxx"
#include "01.Core.hxx"
#include "02.Release.hxx"
namespace DroneWorld2DTest {
using namespace ::_;
using namespace iGeek;

inline const CHA* DroneWorld2D(const CHA* args) {
  #if _Seam >= _iGeekDroneWorld2DRelease
    return Release(args);
  #else
    return TTestTree<Core>(args);
  #endif
}
}
