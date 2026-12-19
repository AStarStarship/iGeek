// Copyright AStarship <https://astarship.net>.
// One .cpp per artifact: the TerminalWorld seam binary lives with its world.
// The shared seam table keeps the numbers identical to the iGeek rollup;
// _SeamN selects this world's core seam so main() runs this world's test tree.
#include "../../_Seams/pch.h"
#include "../../_Seams/SeamTable.h"
#define _SeamN _iGeekTerminalWorldCore
#include "../../_Seams/_Config.h"
#include "../../../ASCIICrabs/Math.hxx"
#define _Seam _SeamN
#include "../../../ASCIICrabs/_Package.hxx"
#include "../../../ASCIICrabs/Test.hpp"
#include "../../_Package.hxx"
using namespace ::_;
#include "../../_Seams/TerminalWorld/_Seams.hxx"

ISN main(ISN arg_count, CHA** args) {
  const CHA* argss = ArgsToString(arg_count, args);
  return SeamResult(TerminalWorldTest::TerminalWorld(argss));
}
