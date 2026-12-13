// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekBoatWorldSeamReleaseHXX
#define _iGeekBoatWorldSeamReleaseHXX
#if _Seam >= _iGeekBoatWorldRelease
#include "../../../ASCIICrabs/_Debug.h"
#else
#include "../../../ASCIICrabs/_Release.h"
#endif
namespace BoatWorldTest {
using namespace ::_;
using namespace iGeek;

inline const CHA* Release(const CHA* args) {
#if _Seam >= _iGeekBoatWorldRelease
  _ATestBegin;
  _DROut(Headingf("BoatWorld release seam..."));
  const ISC failures = RunAllTests();
  if (failures != 0) return "BOATWORLD_FAIL: release suite failed";
  _DROut("  BoatWorld release suite clean\n");
#endif
  return _NilP;
}

}  //< namespace BoatWorldTest
#endif
