// Copyright AStarship <https://astarship.net>.
#include "pch.h"
#define _CrabsCore			1
#define _CrabsIToS			2
#define _CrabsFToS			3
#define _CrabsUniprinter			4
#define _CrabsClock			5
#define _CrabsArray			6
#define _CrabsStack			7
#define _CrabsString			8
#define _CrabsRegEx			9
#define _CrabsLoom			10
#define _CrabsList			11
#define _CrabsBook			12
#define _CrabsMap			13
#define _CrabsTable			14
#define _CrabsDictionary			15
#define _CrabsOp			16
#define _CrabsRoom			17
#define _CrabsMathCore			18
#define _CrabsRandom			19
#define _CrabsFile			20
#define _CrabsPromise			21
#define _CrabsScript			22
#define _CrabsPassword			23
#define _CrabsRelease			24
#define _iGeekCore			25
#define _iGeekMazeWorldCore			27
#define _iGeekMazeWorldRelease			28
#define _iGeekArm2DCore			29
#define _iGeekArm2DRelease			30
#define _iGeekBikeWorldCore			31
#define _iGeekBikeWorldRelease			32
#define _iGeekCarWorldCore			33
#define _iGeekCarWorldRelease			34
#define _iGeekArmCore			35
#define _iGeekArmRelease			36
#define _iGeekClassicalCore			37
#define _iGeekClassicalRelease			38
#define _iGeekClassicalSearch			39
#define _iGeekClassicalCSPH			40
#define _iGeekClassicalMdp			41
#define _iGeekClassicalSat			42
#define _iGeekClassicalGame			43
#define _iGeekPolygonWorldCore			46
#define _iGeekPolygonWorldRelease			47

#define _iGeekPacWorldCore			44
#define _iGeekPacWorldRelease			45
#define _iGeekPrisonerWorldCore			48
#define _iGeekPrisonerWorldRelease			49
#define _iGeekSpaceWorldCore			50
#define _iGeekSpaceWorldRelease			51
#define _iGeekSudokuWorldCore			52
#define _iGeekSudokuWorldRelease			53
#define _iGeekTileWorldCore			54
#define _iGeekTileWorldRelease			55
#define _iGeekTypingWorldCore			56
#define _iGeekTypingWorldRelease		57
#define _iGeekCardsWorldCore			58
#define _iGeekCardsWorldBlackjack			59
#define _iGeekCardsWorldRelease			60
#define _iGeekEnvironmentCore			61
#define _iGeekEnvironmentRolloutCompare			62
#define _iGeekEnvironmentJobQueue      63
/* Gym's official-output unit ships at the module's top seam; no number of its
   own, so it stays in lockstep with the last Environment unit. */
#define _iGeekEnvironmentRelease _iGeekEnvironmentJobQueue
#define _iGeekBoatWorldCore			64
#define _iGeekBoatWorldRelease			65
#define _iGeekDroneWorld2DCore			66
#define _iGeekDroneWorld2DRelease			67
#define _iGeekTerminalWorldCore			68
#define _iGeekTerminalWorldRelease			69
#define _iGeekBodyWorldCore			70
#define _iGeekBodyWorldRelease			71
#define _iGeekRelease			72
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
