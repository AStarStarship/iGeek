// Copyright AStarship <https://astarship.net>.
#include "../../Worlds/Arm2D/ArmGym.hxx"
#include "../../PPO.h"
#include "../../LinearPolicy.hxx"
#include "01.Core.hxx"
#include "02.Release.hxx"
namespace Arm2DTest {
using namespace ::_;
using namespace iGeek;

inline const CHA* Arm2D(const CHA* args) {
  #if _Seam >= _iGeekArm2DRelease
    /* At or past the module's release seam, the node's official output is the
     * Release() unit (the Arm2D demo). Below it, the core suite runs. */
    return Release(args);
  #else
    return TTestTree<Core>(args);
  #endif
}
}
