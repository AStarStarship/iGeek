// Copyright AStarship <https://astarship.net>.
#include "../../Worlds/Arm/ArmWorld.hxx"
#include "01.Core.hxx"
#include "02.Release.hxx"
namespace ArmTest {
using namespace ::_;
using namespace iGeek;

inline const CHA* Arm(const CHA* args) {
  #if _Seam >= _iGeekArmRelease
    return Release(args);
  #else
    return TTestTree<Core>(args);
  #endif
}
}
