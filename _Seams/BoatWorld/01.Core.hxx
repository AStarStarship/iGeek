// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekBoatWorldSeamCoreHXX
#define _iGeekBoatWorldSeamCoreHXX
#if _Seam >= _iGeekBoatWorldCore
#include "../../../ASCIICrabs/_Debug.h"
#else
#include "../../../ASCIICrabs/_Release.h"
#endif
// Tests.hxx is pulled ONCE by the rollup _Seams.hxx (unguarded); this unit
// relies on that rather than re-including it.
namespace BoatWorldTest {
using namespace ::_;
using namespace iGeek;

inline const CHA* Core(const CHA* args) {
#if _Seam >= _iGeekBoatWorldCore
  _ATestBegin;
  _DROut(Headingf("Testing BoatWorld (15 test functions)..."));
  const ISC failures = RunAllTests();
  if (failures != 0) return "BOATWORLD_FAIL: RunAllTests reported failures";
  _DROut("  BoatWorld core suite clean\n");
#endif
  return _NilP;
}

}  //< namespace BoatWorldTest
#endif
