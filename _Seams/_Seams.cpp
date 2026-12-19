// Copyright AStarship <https://astarship.net>.
#include "pch.h"
#include "SeamTable.h"
#define _SeamN _iGeekRelease


/* ASCIICrabs/_ConfigHeader.h unconditionally #undef's _Seam, so _Config.h has
   to be pulled in *before* the restore below. World and seam headers re-include
   it; restoring afterwards keeps every "#if _Seam >= gate" in the tree alive for
   the rest of the translation unit. Without the restore, _Seam is undefined and
   "#if _Seam >= _CrabsCore" degrades to "0 >= 0" (true), which compiles blocks
   whose dependencies were never included. */
#include "../../ASCIICrabs/_Config.h"

/* Preludes: ROut/RefOut, Error/IsError, String/CATypeCH and the math kernels
   are used by Test.hpp and Dic.hpp with two-phase lookup, so they must be
   declared before those headers are parsed. */
#include "../../ASCIICrabs/Math.hxx"
/* Restored after Math.hxx: that include pulls _Config.h, whose _ConfigHeader.h
   #undefs _Seam, so setting it once before the includes does not survive. */
#define _Seam _SeamN
#include "../../ASCIICrabs/_Package.hxx"
#include "../../ASCIICrabs/Test.hpp"
#include "../_Package.hxx"

#include "Core/_Seams.hxx"
#include "MazeWorld/_Seams.hxx"
#include "Arm2D/_Seams.hxx"
#include "BikeWorld/_Seams.hxx"
#include "CarWorld/_Seams.hxx"
#include "Arm/_Seams.hxx"
#include "CardsWorld/_Seams.hxx"
#include "Classical/_Seams.hxx"
#include "PacWorld/_Seams.hxx"
#include "PolygonWorld/_Seams.hxx"
#include "PrisonerWorld/_Seams.hxx"
#include "SpaceWorld/_Seams.hxx"
#include "SudokuWorld/_Seams.hxx"
#include "TileWorld/_Seams.hxx"
#include "TypingWorld/_Seams.hxx"
#include "Gym/_Seams.hxx"
#include "BoatWorld/_Seams.hxx"
#include "DroneWorld2D/_Seams.hxx"
#include "TerminalWorld/_Seams.hxx"
#include "BodyWorld/_Seams.hxx"
#include "Release.hxx"

using namespace ::_;

ISN main(ISN arg_count, CHA** args) {
  const CHA* argss = ArgsToString(arg_count, args);
  #if _Seam == _SeamN
  return SeamResult(iGeekTest::iGeekRelease(argss));
  #else
  return SeamResult(TTestTree<iGeekTest::CoreMain,
    MazeWorldTest::MazeWorld,
    Arm2DTest::Arm2D,
    BikeWorldTest::BikeWorld,
    CarWorldTest::CarWorld,
    ArmTest::Arm,
    CardsWorldTest::CardsWorld,
    ClassicalTest::Classical,
    PacWorldTest::PacWorld,
    PolygonWorldTest::PolygonWorld,
    PrisonerWorldTest::PrisonerWorld,
    SpaceWorldTest::SpaceWorld,
    SudokuWorldTest::SudokuWorld,
    TileWorldTest::TileWorld,
    TypingWorldTest::TypingWorld,
    iGeekGymTest::Gym,
    BoatWorldTest::BoatWorld,
    DroneWorld2DTest::DroneWorld2D,
    TerminalWorldTest::TerminalWorld,
    BodyWorldTest::BodyWorld
  >(argss));
  #endif
}
