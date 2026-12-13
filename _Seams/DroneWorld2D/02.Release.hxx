// Copyright AStarship <https://astarship.net>.
// DroneWorld2D release seam = headless quadrotor episode: build the env, fly a
// scripted thrust profile, verify the plant lifts, stays finite and closes the
// episode on its frame budget. Display-free; the 2-D viewer is CrabsTK/Exo.
#if _Seam >= _iGeekDroneWorld2DRelease
#include "../../../ASCIICrabs/_Debug.h"
#else
#include "../../../ASCIICrabs/_Release.h"
#endif
#include "../../Worlds/Bando2D/DroneWorld2D.hxx"
namespace DroneWorld2DTest {
using namespace ::_;
using namespace ::iGeek;
using namespace ::CTK;

inline const CHA* Release(const CHA* args) {
#if _Seam >= _iGeekDroneWorld2DRelease
  _ATestBegin;
  _DROut(Headingf("DroneWorld2D release seam (quadrotor lift)..."));
  DroneWorld2D env;
  _DCheck(!env.Done(), "episode starts running");
  for (ISC i = 0; i < 400; ++i) env.Step(1);  /* thrust up: 15 N vs 14.7 N weight */
  env.Observe();
  FPD z = env.State().z;
  _DCheck(IsFinite(z), "altitude finite");
  _DCheck(z > 0.2, "thrust lifts the plant");
  _DCheck(env.Manifest().action_count == ISC(DroneWorld2D::DroneActionCount),
          "manifest action count");
  for (ISC i = 0; i < 2000 && !env.Done(); ++i) env.Step(0);
  _DCheck(env.Done(), "episode closes on the frame budget");
  printf("z=%.6f frames=%d status=%d\n", (double)z,
         (int)(env.State().time / env.Params().dt), (int)env.Status());
  _DROut("DroneWorld2D release clean");
#endif
  return _NilP;
}
}  //< namespace DroneWorld2DTest
