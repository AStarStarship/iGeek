// Copyright AStarship <https://astarship.net>.
#if _Seam >= _iGeekBodyWorldCore
#include "../../../ASCIICrabs/_Debug.h"
#else
#include "../../../ASCIICrabs/_Release.h"
#endif
#include <cstdio>
#include <cstring>
namespace BodyWorldTest {
using namespace ::_;
using namespace iGeek;
static ISC failures = 0;
#define _Check(condition) do { if (!(condition)) { \
  _DROut("FAIL " << __FILE__ << ":" << __LINE__ << " " << #condition << "\n"); \
  ++failures; } } while (false)
static BodyState ZeroPose() {
  BodyState s;
  for (ISC i = 0; i < BodyDofs; ++i) { s.q[i] = 0; s.qd[i] = 0; }
  s.q[1] = 1.05;
  return s;
}
/* Straight-leg pose: ankle sits exactly thigh+shin below the pelvis. */
static void ForwardKinematics() {
  BodyState s = ZeroPose();
  BodyParams p;
  FPD points[9][2], a[BodyBodies];
  BodyFk(s, p, points, a);
  _Check(Absolute(points[0][1] - 1.05) < 1e-12);
  _Check(Absolute(points[3][1] - (1.05 - p.length[1] - p.length[2])) < 1e-12);
  _Check(Absolute(points[7][1] - points[3][1]) < 1e-12);
  _Check(Absolute(points[4][1] - points[3][1] - p.length[3]) < 1e-12);
  _Check(Absolute(points[1][1] - 1.05) < 1e-12);
  /* Hip roll of one leg moves only that ankle. */
  s.q[3] = 0.5;
  BodyFk(s, p, points, a);
  _Check(points[3][0] > points[1][0]);
  _DROut("fk ok\n");
}
/* Mass matrix is symmetric with positive diagonal, and the potential is the
   weighted COM height (an independent cross-check of BodyCom). */
static void DynamicsConsistency() {
  BodyState s = ZeroPose();
  s.q[3] = 0.2; s.q[4] = -0.3;
  BodyParams p;
  FPD M[BodyDofs][BodyDofs], com[2], total = 0;
  BodyMass(s, p, M);
  for (ISC i = 0; i < BodyDofs; ++i) {
    _Check(M[i][i] > 0);
    for (ISC j = 0; j < BodyDofs; ++j)
      _Check(Absolute(M[i][j] - M[j][i]) < 1e-9);
  }
  BodyCom(s, p, com);
  for (ISC b = 0; b < BodyBodies; ++b) total += p.mass[b];
  _Check(Absolute(BodyPotential(s, p) - total * p.gravity * com[1]) < 1e-9);
  _DROut("dynamics consistency ok\n");
}
/* Free fall under gravity alone matches v = -g t to first order in h. */
static void FreeFall() {
  BodyState s = ZeroPose();
  BodyParams p;
  s.q[1] = 50.0;
  FPD torque[BodyJoints] = {0, 0, 0, 0, 0, 0};
  const ISC frames = 250;
  for (ISC i = 0; i < frames; ++i) _Check(BodyStep(s, p, torque));
  const FPD t = frames * p.dt;
  _Check(Absolute(s.qd[1] + p.gravity * t) < 5e-3);
  _Check(Absolute(s.q[1] - (50.0 - 0.5 * p.gravity * t * t)) < 5e-3);
  _DROut("free fall ok\n");
}
/* Penalty contact holds the robot out of the floor and leaves it finite. */
static void GroundContact() {
  ABodyEnv env;
  env.ResetSeed(11);
  for (ISC i = 0; i < 1500; ++i) {
    FPD t[BodyJoints];
    env.HoldTorque(t);
    if (env.Status() != BodyRunning) break;
    env.StepControl(t);
  }
  _Check(BodyStateValid(env.State()));
  _Check(env.Metrics().min_z > 0.45);
  _Check(env.Metrics().contact_steps > 0);
  _Check(Absolute(env.Metrics().final_pitch) < 1.2);
  _DROut("ground contact ok: min_z=" << env.Metrics().min_z
         << " contact_steps=" << env.Metrics().contact_steps << "\n");
}
/* Identical seeds and the same torque sequence give bit-identical state. */
static void Determinism() {
  ABodyEnv a, b;
  a.ResetSeed(23); b.ResetSeed(23);
  FPD ta[BodyJoints], tb[BodyJoints];
  for (ISC i = 0; i < 400; ++i) {
    a.HoldTorque(ta); b.HoldTorque(tb);
    a.StepControl(ta); b.StepControl(tb);
  }
  _Check(memcmp(&a.State(), &b.State(), sizeof(BodyState)) == 0);
  _DROut("determinism ok\n");
}
/* Manifest and observation contract. */
static void ManifestAndObservation() {
  ABodyEnv env;
  env.Reset();
  _Check(env.Manifest().observation_count == BodyObservation);
  _Check(env.Manifest().action_count == BodyActions);
  _Check(env.Manifest().max_episode_steps == (IUD)BodyMaxFrames);
  const FPC* o = env.Observation();
  for (ISC i = 0; i < BodyObservation; ++i) _Check(IsFinite(o[i]));
  _Check(Absolute(o[1] - 1.05) < 1e-6);
  _Check(env.Status() == BodyRunning);
  _DROut("manifest ok\n");
}

static void DebugProbe() {
  BodyState s = ZeroPose();
  BodyParams p;
  BodyDerivs d;
  BodyDerive(s, p, d);
  for (ISC b = 0; b < BodyBodies; ++b)
    _DROut("b=" << b << " dq3=(" << (ISC)(d.com[b][3][0]*1000) << "," << (ISC)(d.com[b][3][1]*1000)
           << ") dq1=(" << (ISC)(d.com[b][1][0]*1000) << "," << (ISC)(d.com[b][1][1]*1000)
           << ") ang_q3=" << (ISC)(d.ang[b][3]*1000) << "\n");
  FPD M[BodyDofs][BodyDofs];
  BodyMass(s, p, M);
  _DROut("M diag:"); for (ISC i = 0; i < BodyDofs; ++i) _DROut(" " << (ISC)(M[i][i]*1000)); _DROut("\n");
  BodyState v = s;
  for (ISC i = 0; i < BodyDofs; ++i) v.qd[i] = 0.1 * (i + 1);
  FPD t_m = 0, t_k = 0;
  for (ISC i = 0; i < BodyDofs; ++i)
    for (ISC j = 0; j < BodyDofs; ++j) t_m += 0.5 * v.qd[i] * M[i][j] * v.qd[j];
  for (ISC b = 0; b < BodyBodies; ++b) {
    FPD vx = 0, vz = 0, w = 0;
    for (ISC i = 0; i < BodyDofs; ++i) {
      vx += d.com[b][i][0] * v.qd[i];
      vz += d.com[b][i][1] * v.qd[i];
      w += d.ang[b][i] * v.qd[i];
    }
    t_k += 0.5 * p.mass[b] * (vx * vx + vz * vz) + 0.5 * p.spin[b] * w * w;
  }
  _DROut("T_M=" << (ISC)(t_m*1000) << " T_bodies=" << (ISC)(t_k*1000) << "\n");
}
static ISC RunCoreTests() {
  DebugProbe();
  _DROut("BodyWorld core checks...\n");
  ForwardKinematics();
  DynamicsConsistency();
  FreeFall();
  GroundContact();
  Determinism();
  ManifestAndObservation();
  return failures;
}
ISC RunBodyCore() { return RunCoreTests(); }

inline const CHA* Core(const CHA* args) {
#if _Seam >= _iGeekBodyWorldCore
  ISC fails = RunCoreTests();
  if (fails != 0) {
    return "BODYWORLD_FAIL: core test suite reported failures";
  }
#endif
  return _NilP;
}
}  //< namespace BodyWorldTest

