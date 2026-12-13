// Copyright AStarship <https://astarship.net>.
#if _Seam >= _iGeekDroneWorld2DCore
#include "../../../ASCIICrabs/_Debug.h"
#else
#include "../../../ASCIICrabs/_Release.h"
#endif
#include <cstdio>
namespace DroneWorld2DTest {
using namespace ::_;
using namespace iGeek;

static ISC failures = 0;
#define _Check(condition) do { if (!(condition)) { \
  _DROut("FAIL " << __FILE__ << ":" << __LINE__ << " " << #condition << "\n"); \
  ++failures; } } while (false)

/* Default params are valid; a negative mass is rejected. */
static void ParamsValid() {
  DroneParams p;
  _Check(DroneParamsValid(p));
  p.mass = -1.0;
  _Check(!DroneParamsValid(p));
  _DROut("params validation ok\n");
}

/* Zero attitude puts body z on world z. */
static void ThrustDirection() {
  FPD dir[3];
  DroneThrustDirection(0, 0, 0, dir);
  _Check(Absolute(dir[0]) < 1e-12 && Absolute(dir[1]) < 1e-12);
  _Check(Absolute(dir[2] - 1.0) < 1e-12);
  DroneThrustDirection(0, 1.5707963267948966, 0, dir);
  _Check(dir[2] < 1e-9);  /* nose-down 90 deg => no vertical thrust */
  _DROut("thrust direction ok\n");
}

/* tau_phi = 1 N m on Ixx = 0.015 kg m^2 gives 66.67 rad/s^2. */
static void AngularAccel() {
  FPD dp[3];
  DroneAngularAccel(0.015, 0.015, 0.030, 0, 0, 0, 1.0, 0.0, 0.0, dp);
  _Check(Absolute(dp[0] - 66.66666666666667) < 1e-9);
  _Check(Absolute(dp[1]) < 1e-12 && Absolute(dp[2]) < 1e-12);
  _DROut("angular acceleration ok\n");
}

/* One second of free fall matches the analytic drop to 1e-6 m. */
static void FreeFall() {
  DroneParams p;
  DroneState s;
  DroneControl c;
  s.z = 100.0;
  for (ISC i = 0; i < 100; ++i) _Check(DroneStep(s, p, c));
  const FPD t = 1.0;
  _Check(Absolute(s.vz + 9.81 * t) < 1e-6);
  _Check(Absolute(s.z - (100.0 - 0.5 * 9.81 * t * t)) < 1e-6);
  _DROut("free fall ok\n");
}

/* Hover thrust cancels weight: 1.5 kg * 9.81 = 14.715 N. */
static void HoverTrim() {
  DroneParams p;
  DroneState s, ref;
  DroneControl c;
  s.z = 5.0;
  c.thrust = p.mass * 9.81;
  for (ISC i = 0; i < 100; ++i) _Check(DroneStep(s, p, c));
  _Check(Absolute(s.vz) < 1e-9);
  _Check(Absolute(s.z - 5.0) < 1e-9);
  ref = s;
  _DROut("hover trim ok\n");
}

/* The same command sequence twice gives bit-identical state. */
static void Determinism() {
  DroneState a, b;
  DroneParams p;
  for (ISC run = 0; run < 2; ++run) {
    DroneState& s = (run == 0) ? a : b;
    for (ISC i = 0; i < 200; ++i) {
      DroneControl c;
      c.thrust = 13.0 + FPD(i % 7) * 0.35;
      c.tau_phi = (i % 3 == 0) ? 0.25 : -0.1;
      c.tau_theta = (i % 5 == 0) ? 0.2 : 0.0;
      DroneStep(s, p, c);
    }
  }
  _Check(a.x == b.x && a.z == b.z && a.roll == b.roll && a.vz == b.vz);
  _Check(DroneParamsValid(p) && DroneStateValid(a));
  _DROut("determinism ok\n");
}

/* Categorical actions map onto control and out-of-range marks the episode. */
static void EnvironmentActions() {
  DroneWorld2D env;
  _Check(!env.Done());
  for (ISC a = 0; a < DroneWorld2D::DroneActionCount; ++a) env.Step(a);
  env.Observe();
  for (ISC i = 0; i < DroneWorld2D::ObservationLength; ++i)
    _Check(IsFinite(env.Observation()[i]));
  env.Step(DroneWorld2D::DroneActionCount);
  _Check(env.Status() == DroneInvalid && env.Done());
  _DROut("environment actions ok\n");
}

static const CHA* Core(const CHA* args) {
  ParamsValid();
  ThrustDirection();
  AngularAccel();
  FreeFall();
  HoverTrim();
  Determinism();
  EnvironmentActions();
  if (failures) { _DROut("DroneWorld2D core failures=" << failures << "\n"); }
  return _NilP;
}
}  //< namespace DroneWorld2DTest
