// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekBoatWorldSeamsHXX
#define _iGeekBoatWorldSeamsHXX
#include "../../Worlds/Boat/Tests.hxx"
#include "01.Core.hxx"
#include "02.Release.hxx"
namespace BoatWorldTest {
using namespace ::_;
using namespace iGeek;

inline const CHA* BoatWorld(const CHA* args) {
  #if _Seam == _iGeekBoatWorldRelease
    return Release(args);
  #else
    return TTestTree<Core>(args);
  #endif
}
}
#endif
