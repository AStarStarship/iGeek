// Copyright AStarship <https://astarship.net>.
// Included by the generated single-TU ArmChecks target.
#include <cstdio>
#include <cmath>
using namespace iGeek;
static ISC failures = 0;
static void Check(BOL ok, const CHA* name) {
  printf("%s %s\n", ok ? "PASS" : "FAIL", name);
  if (!ok) ++failures;
}
int main() {
  FPD q[ArmWorldJoints] = {};
  FPD pts[7][3];
  ArmFk6(q, pts);
  Check(std::abs(pts[6][0] + 0.81725) < 1e-4 &&
        std::abs(pts[6][1] + 0.1333) < 1e-4 &&
        std::abs(pts[6][2] - 0.0629) < 1e-4, "zero-pose FK tip");
  FPD q2[ArmWorldJoints] = {0.3, -0.4, 0.5, -0.6, 0.7, -0.8};
  FPD J[ArmWorldJoints][3];
  ArmJacobian6(q2, J);
  const FPD h = 1e-6;
  FPD worst = 0;
  for (ISC j = 0; j < ArmWorldJoints; ++j) {
    FPD qp[ArmWorldJoints], qm[ArmWorldJoints], tp[3], tm[3];
    for (ISC i = 0; i < ArmWorldJoints; ++i) { qp[i] = q2[i]; qm[i] = q2[i]; }
    qp[j] += h;
    qm[j] -= h;
    ArmTip6(qp, tp);
    ArmTip6(qm, tm);
    for (ISC k = 0; k < 3; ++k) {
      FPD fd = (tp[k] - tm[k]) / (2 * h);
      FPD err = std::abs(fd - J[j][k]);
      if (err > worst) worst = err;
    }
  }
  Check(worst < 1e-6, "analytic Jacobian matches finite differences");
  printf("  jacobian max error=%.3e\n", worst);
  FPD caps[ArmWorldCapsulePoints][3];
  ArmCapsulePoints6(pts, caps);
  FPD want[3];
  for (ISC k = 0; k < 3; ++k)
    want[k] = pts[0][k] + (pts[1][k] - pts[0][k]) * 0.125;
  Check(std::abs(caps[0][0] - want[0]) < 1e-12 &&
        std::abs(caps[0][1] - want[1]) < 1e-12 &&
        std::abs(caps[0][2] - want[2]) < 1e-12, "capsule sample placement");
  ArmScene scene, again;
  ArmSceneBuild(scene, ArmBeamTabletop, 3);
  ArmSceneBuild(again, ArmBeamTabletop, 3);
  Check(ArmSceneHash(scene) == ArmSceneHash(again), "scene build deterministic");
  FPD above[3] = {0, 0.6, 0};
  FPD grad[3];
  FPD s = ArmSdfSample(scene, above, grad);
  Check(s > 0.10 && s < 0.25, "SDF sign/magnitude above tabletop");
  printf("  sdf(0,0.6,0)=%.4f\n", s);
  FPD solid[3] = {0, 0.4, 0};
  Check(ArmSdfSample(scene, solid, nullptr) < 0, "SDF negative inside solid");
  FPD M[36];
  ArmParams6D p;
  ArmMassMatrix6(q2, p, M);
  FPD worst_sym = 0, min_diag = 1e300;
  for (ISC i = 0; i < 6; ++i) {
    for (ISC j = 0; j < 6; ++j) {
      FPD err = std::abs(M[i * 6 + j] - M[j * 6 + i]);
      if (err > worst_sym) worst_sym = err;
    }
    if (M[i * 6 + i] < min_diag) min_diag = M[i * 6 + i];
  }
  Check(worst_sym < 1e-9 && min_diag > 0, "mass matrix symmetric PD");
  FPD gravity[6];
  ArmGravity6(q2, p, gravity);
  BOL finite = true;
  for (ISC i = 0; i < 6; ++i) finite = finite && IsFinite(gravity[i]);
  Check(finite, "gravity torques finite");
  AArmWorldEnv env(ArmPillarForest, 7);
  Check(env.TaskValid(), "solvable start/goal pair exists");
  if (env.TaskValid()) {
    for (ISC i = 0; i < 4000 && !env.Settled(0.02); ++i) env.StepTowardGoal();
    Check(env.Metrics().tracking_rms < 0.2, "PD plant settles toward goal");
    Check(env.Metrics().frames > 10 && env.Metrics().max_tip_speed > 0,
          "plant advanced and tip moved");
    Check(env.Metrics().collision_free_frames > 0, "collision telemetry present");
    printf("  frames=%llu tracking_rms=%.4f max_tip_speed=%.3f "
           "collision_free=%llu collisions=%llu\n",
           (unsigned long long)env.Metrics().frames,
           (double)env.Metrics().tracking_rms,
           (double)env.Metrics().max_tip_speed,
           (unsigned long long)env.Metrics().collision_free_frames,
           (unsigned long long)env.Metrics().collisions);
  }
  printf("psiarmworld failures=%d\n", failures);
  return failures ? 1 : 0;
}
