// Copyright AStarship <https://astarship.net>.
#include "../../Worlds/BodyWorld/BodyWorld.hxx"
#include "01.Core.hxx"
#include "02.Release.hxx"
namespace BodyWorldTest {
using namespace ::_;
using namespace iGeek;

inline const CHA* BodyWorld(const CHA* args) {
  #if _Seam == _iGeekBodyWorldRelease
    /* At or past the module's release seam the node's official output is the
     * release run; below it the core suite runs. */
    return Release(args);
  #else
    return TTestTree<Core>(args);
  #endif
}
}
