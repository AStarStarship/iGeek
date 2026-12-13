// Copyright AStarship <https://astarship.net>.
#if _Seam >= _iGeekBodyWorldRelease
#include "../../../ASCIICrabs/_Debug.h"
#else
#include "../../../ASCIICrabs/_Release.h"
#endif
#include <cstdio>
namespace BodyWorldTest {
using namespace ::_;
using namespace iGeek;
/* Five simulated seconds of PD standing: the release acceptance run. */
static ISC RunReleaseReport() {
  ISC fail = 0;
  ABodyEnv env;
  env.ResetSeed(5);
  for (ISC i = 0; i < BodyMaxFrames; ++i) {
    FPD t[BodyJoints];
    env.HoldTorque(t);
    if (env.Status() != BodyRunning) break;
    env.StepControl(t);
  }
  BodyMetrics& m = env.Metrics();
  if (!BodyStateValid(env.State())) { ++fail; _DROut("RELEASE invalid state\n"); }
  _DROut("body frames=" << m.frames << " physics_steps=" << m.physics_steps
         << " contact_steps=" << m.contact_steps
         << " min_pelvis_z=" << m.min_z
         << " final_pelvis_z=" << m.final_pelvis_z
         << " max_abs_pitch=" << m.max_abs_pitch
         << " status=" << env.Status() << "\n");
  return fail;
}
ISC RunBodyRelease() { return RunReleaseReport(); }

inline const CHA* Release(const CHA* args) {
#if _Seam >= _iGeekBodyWorldRelease
  ISC fails = RunReleaseReport();
  if (fails != 0) {
    return "BODYWORLD_FAIL: release run reported failures";
  }
#endif
  return _NilP;
}
}  //< namespace BodyWorldTest

