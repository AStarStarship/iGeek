// Copyright AStarship <https://astarship.net>.
// PsiArmWorld release seam = headless 6-DOF settle: build a procedural scene,
// draw a solvable start/goal pair, execute the PD plant toward the goal and
// verify the plant advanced, stayed finite and reports collision telemetry.
// The windowed presentation is the Arm2D-style CrabsTK demo layer, added when
// a display is available; this unit is display-free.
#if _Seam >= _iGeekArmRelease
#include "../../../ASCIICrabs/_Debug.h"
#else
#include "../../../ASCIICrabs/_Release.h"
#endif
#include "../../Worlds/Arm/ArmWorld.hxx"
namespace ArmTest {
using namespace ::_;
using namespace ::iGeek;
using namespace ::CTK;

inline const CHA* Release(const CHA* args) {
#if _Seam >= _iGeekArmRelease
  _ATestBegin;
  _DROut(Headingf("PsiArmWorld release seam (6-DOF plant settle)..."));
  AArmWorldEnv env(ArmPillarForest, 7);
  _DCheck(env.TaskValid(), "solvable start/goal pair exists");
  for (ISC i = 0; i < 4000 && !env.Settled(0.02); ++i) env.StepTowardGoal();
  _DCheck(env.Metrics().frames > 10, "plant advanced");
  _DCheck(env.Metrics().tracking_rms < 0.2, "PD settles toward the goal");
  _DCheck(env.Metrics().collision_free_frames > 0, "collision telemetry present");
  _DCheck(env.Metrics().max_tip_speed > 0, "tip moved");
  _DROut("\nframes=" << env.Metrics().frames
        << " tracking_rms=" << env.Metrics().tracking_rms
        << " max_tip_speed=" << env.Metrics().max_tip_speed
        << " collision_free=" << env.Metrics().collision_free_frames
        << " collisions=" << env.Metrics().collisions
        << "\nPsiArmWorld release clean");
#endif
  return _NilP;
}
}  //< namespace ArmTest
