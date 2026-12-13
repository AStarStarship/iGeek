// Copyright AStarship <https://astarship.net>.
#if _Seam >= _iGeekArmCore
#include "../../../ASCIICrabs/_Debug.h"
#else
#include "../../../ASCIICrabs/_Release.h"
#endif
#include <cstdio>
namespace ArmTest {
using namespace ::_;
using namespace iGeek;

static ISC failures = 0;
#define _Check(condition) do { if (!(condition)) { \
  _DROut("FAIL " << __FILE__ << ":" << __LINE__ << " " << #condition << "\n"); \
  ++failures; } } while (false)

/* Zero-pose tip of the UR5e chain, matching the Python core (FP64). */
static void ForwardKinematics() {
  FPD q[ArmWorldJoints] = {};
  FPD pts[7][3];
  ArmFk6(q, pts);
  _Check(Absolute(pts[6][0] + 0.81725) < 1e-4);
  _Check(Absolute(pts[6][1] + 0.1333) < 1e-4);
  _Check(Absolute(pts[6][2] - 0.0629) < 1e-4);
  _Check(Absolute(pts[1][2] - 0.1625) < 1e-12);
  _DROut("FK zero pose tip ok\n");
}

/* Analytic Jacobian vs central differences of FK (bar: 1e-6). */
static void JacobianParity() {
  FPD q[ArmWorldJoints] = {0.3, -0.4, 0.5, -0.6, 0.7, -0.8};
  FPD J[ArmWorldJoints][3];
  ArmJacobian6(q, J);
  const FPD h = 1e-6;
  FPD worst = 0;
  for (ISC j = 0; j < ArmWorldJoints; ++j) {
    FPD qp[ArmWorldJoints], qm[ArmWorldJoints], tp[3], tm[3];
    for (ISC i = 0; i < ArmWorldJoints; ++i) {
      qp[i] = q[i];
      qm[i] = q[i];
    }
    qp[j] += h;
    qm[j] -= h;
    ArmTip6(qp, tp);
    ArmTip6(qm, tm);
    for (ISC k = 0; k < 3; ++k) {
      FPD fd = (tp[k] - tm[k]) / (2 * h);
      FPD err = Absolute(fd - J[j][k]);
      if (err > worst) worst = err;
    }
  }
  _Check(worst < 1e-6);
  printf("Jacobian parity max error=%.3e\n", (double)worst);
}

/* Capsule sub-samples sit on the link segments at t = (s + 0.5)/4. */
static void CapsuleSamples() {
  FPD q[ArmWorldJoints] = {0, 0, 0, 0, 0, 0};
  FPD pts[7][3], caps[ArmWorldCapsulePoints][3];
  ArmFk6(q, pts);
  ArmCapsulePoints6(pts, caps);
  FPD want[3];
  for (ISC k = 0; k < 3; ++k)
    want[k] = pts[0][k] + (pts[1][k] - pts[0][k]) * 0.125;
  _Check(Absolute(caps[0][0] - want[0]) < 1e-12);
  _Check(Absolute(caps[0][1] - want[1]) < 1e-12);
  _Check(Absolute(caps[0][2] - want[2]) < 1e-12);
  _DROut("capsule sampling ok (24 points)\n");
}

/* SDF sign and magnitude, trilinear sample, deterministic hash. */
static void SceneSdf() {
  ArmScene scene, again;
  ArmSceneBuild(scene, ArmBeamTabletop, 3);
  ArmSceneBuild(again, ArmBeamTabletop, 3);
  _Check(ArmSceneHash(scene) == ArmSceneHash(again));
  FPD above[3] = {0, 0.6, 0};
  FPD grad[3];
  FPD s = ArmSdfSample(scene, above, grad);
  _Check(s > 0.10 && s < 0.25); /* table top at y = 0.43 */
  FPD solid[3] = {0, 0.4, 0};
  _Check(ArmSdfSample(scene, solid, nullptr) < 0);
  FPD gnorm = SquareRoot(grad[0] * grad[0] + grad[1] * grad[1] +
                         grad[2] * grad[2]);
  _Check(gnorm > 0.3 && gnorm < 1.5);
  printf("SDF sample above table=%.4f |grad|=%.4f\n", (double)s, (double)gnorm);
}

/* Mass matrix symmetry and PD, gravity finiteness. */
static void PlantAlgebra() {
  FPD q[ArmWorldJoints] = {0.3, -0.4, 0.5, -0.6, 0.7, -0.8};
  ArmParams6D p;
  FPD M[36];
  ArmMassMatrix6(q, p, M);
  FPD worst = 0, min_diag = 1e300;
  for (ISC i = 0; i < 6; ++i) {
    for (ISC j = 0; j < 6; ++j) {
      FPD err = Absolute(M[i * 6 + j] - M[j * 6 + i]);
      if (err > worst) worst = err;
    }
    if (M[i * 6 + i] < min_diag) min_diag = M[i * 6 + i];
  }
  _Check(worst < 1e-9);
  _Check(min_diag > 0);
  FPD g[6];
  ArmGravity6(q, p, g);
  BOL finite = true;
  for (ISC i = 0; i < 6; ++i) finite = finite && IsFinite(g[i]);
  _Check(finite);
  printf("mass symmetry=%.3e min diag=%.3f\n", (double)worst, (double)min_diag);
}

/* PD plant settles toward a joint target without NaN. */
static void PlantPdSettle() {
  AArmWorldEnv env(ArmPillarForest, 7);
  _Check(env.TaskValid());
  if (!env.TaskValid()) return;
  for (ISC i = 0; i < 4000 && !env.Settled(0.02); ++i)
    env.StepTowardGoal();
  _Check(env.Metrics().tracking_rms < 0.2);
  _Check(env.Metrics().frames > 0);
  BOL finite = true;
  for (ISC i = 0; i < 6; ++i)
    finite = finite && IsFinite(env.State().q[i]) && IsFinite(env.State().qd[i]);
  _Check(finite);
  printf("PD settle frames=%llu tracking_rms=%.4f\n",
        (unsigned long long)env.Metrics().frames, (double)env.Metrics().tracking_rms);
}

/* Returns 0 on success, 1 on failure. */
ISC RunAllTests() {
  ForwardKinematics();
  JacobianParity();
  CapsuleSamples();
  SceneSdf();
  PlantAlgebra();
  PlantPdSettle();
  return failures ? 1 : 0;
}

inline const CHA* Core(const CHA* args) {
#if _Seam >= _iGeekArmCore
  _ATestBegin;
  _DROut(Headingf("Testing PsiArmWorld (6-DOF UR5e-class)..."));
  ISC result = RunAllTests();
  if (result) {
    _DROut("\n\nARMWORLD6_TESTS FAILED: " << failures);
    return "ARMWORLD6_FAIL: RunAllTests reported failures";
  }
  _DROut("\nPsiArmWorld core suite clean");
#endif
  return _NilP;
}
}  //< namespace ArmTest
