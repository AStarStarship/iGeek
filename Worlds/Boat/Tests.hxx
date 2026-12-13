// Copyright AStarship <https://astarship.net>.
// BoatWorld headless test suite. Included once by the seam rollup.
#include "BoatWorld.hxx"
#include "BoatGym.hxx"
#include "BoatScenarios.hxx"
#include <stdio.h>
namespace BoatWorldTest {
using namespace _;
using namespace iGeek;
static ISC failures = 0;
#define _Check(condition) do { if (!(condition)) { \
  _DROut("FAIL " << __FILE__ << " " << __LINE__ << " " << #condition << '\n'); \
  ++failures; } } while (false)

/* Deterministic small LCG for soak/benchmark drivers. This is a test harness,
   not a policy: it makes no decision from the observation. */
struct TBoatTestRng
{
  IUW state = 0x243F6A8885A308D3ull;
  IUW Next() {
    state = state * 6364136223846793005ull + 1442695040888963407ull;
    return state >> 33;
  }
  ISC Action() { return ISC(Next() % BoatActionCount); }
};

static void OceanField() {
  TBoatOcean ocean;
  const FPD x = 37.5, y = -84.25;
  const TBoatWater a = TBoatOceanAt(ocean, x, y, 12.5, -30.0);
  const TBoatWater b = TBoatOceanAt(ocean, x, y, 12.5, -30.0);
  _Check(a.height == b.height && a.slope_x == b.slope_x);
  FPD sum = 0;
  for (ISC i = 0; i < 4; ++i) sum += ocean.amplitude[i];
  _Check(IsFinite(a.height) && Absolute(a.height) <= sum + 1e-12);
  const FPD eps = 1e-4;
  const TBoatWater dx = TBoatOceanAt(ocean, x + eps, y, 12.5, -30.0);
  const TBoatWater dy = TBoatOceanAt(ocean, x, y + eps, 12.5, -30.0);
  _Check(Absolute((dx.height - a.height) / eps - a.slope_x) < 1e-3);
  _Check(Absolute((dy.height - a.height) / eps - a.slope_y) < 1e-3);
  const TBoatWater shallow = TBoatOceanAt(ocean, x, y, 12.5, -1.0);
  _Check(shallow.shoal < 1.0 && Absolute(shallow.height) < sum);
  _Check(shallow.shoal >= 1.0 / 6.0);
}

static void IslandShape() {
  const FPD bay_depth = BoatSeaLevel - TBoatSeabed(BoatBayCenterX,
                                                   BoatBayCenterY);
  _Check(Absolute(bay_depth - 6.0) < 0.05);
  const FPD sill = BoatSeaLevel - TBoatSeabed(0.0, 0.5 * (BoatSillMinY +
                                                         BoatSillMaxY));
  _Check(Absolute(sill - 1.0) < 0.05);
  _Check(BoatSeaLevel - TBoatSeabed(0.0, -260.0) > 15.0);
  _Check(TBoatSeabed(0.0, -40.0) < -6.0);          //< channel is deep
  _Check(TBoatSeabed(0.0, 100.0) > 0.0);           //< north of the bay is land
  _Check(TBoatSeabed(110.0, -20.0) > 0.0);         //< island body is land
  _Check(TBoatInBay(BoatBayCenterX, BoatBayCenterY));
  _Check(!TBoatInBay(0.0, -200.0));
  _Check(!TBoatInWorld(400.0, 0.0));
}

static void DraftModel() {
  _Check(Absolute(TBoatDraft(0.0) - BoatDraftFlat) < 1e-12);
  _Check(Absolute(TBoatDraft(8.0) - BoatDraftMin) < 1e-12);
  _Check(TBoatDraft(4.0) < TBoatDraft(2.0));
  _Check(TBoatDraft(4.0) > TBoatDraft(6.0));
  const FPD planing = TBoatPlaningSpeed(1.0);
  _Check(planing > 4.0 && planing < 4.4);
}

static void ThrustAndDrag() {
  ABoatEnv env(TBoatScenarioAt(0), 7);
  _Check(env.Status() == BoatRunning);
  for (ISC i = 0; i < 1200 && !env.Done(); ++i) env.Step(BoatAhead * 3 + 1);
  _Check(env.Status() == BoatRunning);
  _Check(env.State().u > 7.0 && env.State().u < 9.5);
  const FPD top = env.State().u;
  for (ISC i = 0; i < 1800 && !env.Done(); ++i) env.Step(BoatIdle * 3 + 1);
  _Check(env.State().u < 0.6);
  _Check(env.State().u < top);
}

static void RudderResponse() {
  ABoatEnv port(TBoatScenarioAt(0), 3);
  for (ISC i = 0; i < 240; ++i) port.Step(BoatAhead * 3 + 0);  //< ahead, port
  _Check(port.State().r > 0.05);
  _Check(port.State().heading > 0.0);
  ABoatEnv starboard(TBoatScenarioAt(0), 3);
  for (ISC i = 0; i < 240; ++i) starboard.Step(BoatAhead * 3 + 2);
  _Check(starboard.State().r < -0.05);
  _Check(starboard.State().heading < 0.0);
}

static void SillBlocksAtRest() {
  TBoatScenario on_sill = {"sill", 0.0, -113.0, 1.5708, 0.0, 40.0, 12.0};
  ABoatEnv env(on_sill, 5);
  _Check(env.Status() == BoatRunning);
  for (ISC i = 0; i < 300 && !env.Done(); ++i) env.Step(BoatAhead * 3 + 1);
  _Check(env.State().u < 1.0);
  _Check(env.Metrics().min_depth < BoatDraftFlat);
  _Check(env.Done());
  _Check(env.Status() == BoatTrapped || env.Status() == BoatBeached);
}

static void SillCrossesOnPlane() {
  TBoatScenario approach = {"approach", 0.0, -160.0, 1.5708, 0.0, 40.0, 12.0};
  ABoatEnv env(approach, 5);
  for (ISC i = 0; i < 900 && !env.Done(); ++i) env.Step(BoatAhead * 3 + 1);
  _Check(env.State().y > BoatSillMaxY + 5.0);
  _Check(env.State().u > 4.0);
}

static void ShoreCrashIsTerminal() {
  // Drive east from open water straight into the island's west shore.
  TBoatScenario crash = {"crash", -220.0, 0.0, 0.0, 220.0, 0.0, 15.0};
  ABoatEnv env(crash, 5);
  for (ISC i = 0; i < 2400 && !env.Done(); ++i) env.Step(BoatAhead * 3 + 1);
  _Check(env.Done());
  _Check(env.Status() == BoatCollision || env.Status() == BoatBeached ||
         env.Status() == BoatTrapped);
  _Check(hypot(env.State().u, env.State().v) < 0.6);
  _Check(env.Metrics().groundings > 0);
}

static void BayTrapsBeachedBoat() {
  TBoatScenario into_bay = {"trap", 0.0, 40.0, 1.5708, 0.0, 140.0, 12.0};
  ABoatEnv env(into_bay, 5);
  for (ISC i = 0; i < 900 && !env.Done(); ++i) env.Step(BoatAhead * 3 + 1);
  _Check(env.Done());
  _Check(env.Status() == BoatTrapped || env.Status() == BoatBeached);
  _Check(TBoatInBay(env.State().x, env.State().y));
  _Check(env.Metrics().beached);
}

static void DeterminismAndReset() {
  ABoatEnv a(TBoatScenarioAt(2), 11), b(TBoatScenarioAt(2), 11);
  TBoatTestRng rng_a, rng_b;
  for (ISC i = 0; i < 900; ++i) {
    const ISC action_a = rng_a.Action();
    const ISC action_b = rng_b.Action();
    _Check(action_a == action_b);
    a.Step(action_a);
    b.Step(action_b);
    if (i % 150 == 0) {
      _Check(a.State().x == b.State().x);
      _Check(a.State().y == b.State().y);
      _Check(a.State().u == b.State().u);
    }
  }
  a.Reset();
  b.Reset();
  _Check(a.State().x == b.State().x && a.State().y == b.State().y);
  ABoatEnv c(TBoatScenarioAt(2), 12);
  _Check(c.State().x != a.State().x || c.State().y != a.State().y);
}

static void ObservationBounds() {
  ABoatEnv env(TBoatScenarioAt(3), 21);
  TBoatTestRng rng;
  FPD worst = 0;
  for (ISC i = 0; i < 1200; ++i) {
    env.Step(rng.Action());
    for (ISC j = 0; j < ABoatEnv::ObservationLength; ++j) {
      const FPD value = env.Observation()[j];
      if (!IsFinite(value)) { _Check(false && "non-finite observation"); return; }
      worst = BoatMax(worst, Absolute(value));
    }
  }
  _Check(worst < 35.0);
}

static void InvalidInputs() {
  ABoatEnv env(TBoatScenarioAt(0), 2);
  env.Step(99);
  _Check(env.Status() == BoatInvalid);
  // A scenario start on land is a broken scenario: the env must reject it.
  TBoatScenario on_land = {"land", 0.0, 100.0, 0.0, 0.0, 40.0, 12.0};
  ABoatEnv env2(on_land, 2);
  _Check(env2.Status() == BoatInvalid);
}

static void GymBatch() {
  ABoatGym gym(TBoatScenarioAt(3), 4, 9);
  _Check(gym.EnvironmentCount() == 4);
  for (ISC i = 0; i < 4; ++i) gym.Actions()[i] = BoatAhead * 3 + 1;
  for (ISC frame = 0; frame < 240; ++frame) gym.StepBatch();
  for (ISC i = 0; i < 4; ++i) {
    _Check(IsFinite(gym.Rewards()[i]));
    for (ISC j = 0; j < ABoatEnv::ObservationLength; ++j)
      _Check(IsFinite(gym.Observations()[i * ABoatEnv::ObservationLength + j]));
    _Check(gym.Boat(i).State().u > 5.0);
  }
  // Terminal rewards survive the auto-reset: force a grounding episode.
  TBoatScenario crash_scenario = {"crash", -220.0, 0.0, 0.0, 220.0, 0.0, 15.0};
  ABoatGym crash(crash_scenario, 1, 3);
  ISC saw_terminal = 0;
  FPD terminal_reward = 0;
  for (ISC frame = 0; frame < 3000; ++frame) {
    crash.Actions()[0] = BoatAhead * 3 + 1;
    crash.StepBatch();
    if (crash.Terminals()[0] == 1) {
      saw_terminal = 1;
      terminal_reward = crash.Rewards()[0];
      break;
    }
  }
  _Check(saw_terminal == 1);
  _Check(terminal_reward < 0);
  crash.Actions()[0] = BoatIdle * 3 + 1;
  crash.StepBatch();                   //< the auto-reset episode is live
  _Check(crash.Terminals()[0] == 0);
}

static void ScenarioTable() {
  _Check(TBoatScenarioCount() == 4);
  for (ISC i = 0; i < TBoatScenarioCount(); ++i) {
    const TBoatScenario& s = TBoatScenarioAt(i);
    _Check(s.name != _NilP);
    _Check(IsFinite(s.start_x) && IsFinite(s.start_y) &&
           IsFinite(s.start_heading));
    _Check(IsFinite(s.goal_x) && IsFinite(s.goal_y) &&
           s.goal_radius > 0);
    _Check(TBoatInWorld(s.start_x, s.start_y));
    _Check(BoatSeaLevel - TBoatSeabed(s.start_x, s.start_y) > BoatDraftFlat);
  }
}

static void ManifestContract() {
  ABoatEnv env(TBoatScenarioAt(0), 1);
  EnvironmentManifest& m = env.Manifest();
  _Check(EnvironmentManifestValidate(&m));
  _Check(m.observation_count == ABoatEnv::ObservationLength);
  _Check(m.action_count == ABoatEnv::ActionCount);
  _Check(m.max_episode_steps == ABoatEnv::MaxFrames);
  _Check(m.seam_number == _iGeekBoatWorldCore);
}

static ISC RunAllTests() {
  failures = 0;
  OceanField();
  IslandShape();
  DraftModel();
  ThrustAndDrag();
  RudderResponse();
  SillBlocksAtRest();
  SillCrossesOnPlane();
  ShoreCrashIsTerminal();
  BayTrapsBeachedBoat();
  DeterminismAndReset();
  ObservationBounds();
  InvalidInputs();
  GymBatch();
  ScenarioTable();
  ManifestContract();
  return failures;
}
}  //< namespace BoatWorldTest
