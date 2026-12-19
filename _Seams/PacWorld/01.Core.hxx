// Copyright AStarship <https://astarship.net>.
#if _Seam >= _iGeekPacWorldCore
#include "../../../ASCIICrabs/_Debug.h"
#else
#include "../../../ASCIICrabs/_Release.h"
#endif
namespace PacWorldTest {
using namespace ::_;
using namespace iGeek;

static void Say(const CHA* s) {
  RefOut() << s;
}

// Floats go through the same stream as Say(): mixing raw write(1, ...) with
// ROut lets the two interleave inside a single line, which is what split
// "PASS Kb: Tell stores the clause" into "PA0.5 / 65.5 / 2.3 / 2.3 / SS ..."
// and cost two anchored PASS lines.
static void SayFPC(FPC v) {
  RefOut() << v << '\n';
}

template <class POL>
static FPC GreedyReward(PacWorldGym& gym, POL& pol) {
  gym.ResetBatch();
  ISC B = gym.EnvironmentCount();
  TensorFPC observation = TensorFPCAlloc(B, PacWorldEnv::ObservationLength);
  for (ISC i = 0; i < B; ++i)
    for (ISC j = 0; j < PacWorldEnv::ObservationLength; ++j)
      observation.At(i, j) = gym.Observations()[i * PacWorldEnv::ObservationLength + j];
  TensorFPC logits = TensorFPCAlloc(B, PacWorldEnv::ActionCount);
  TensorFPC values = TensorFPCAlloc(B, 1);
  pol.Forward(observation, logits, values);
  FPC total = 0.0f;
  for (ISC i = 0; i < B; ++i) {
    ISC best = 0; FPC bv = logits.At(i, 0);
    for (ISC a = 1; a < PacWorldEnv::ActionCount; ++a)
      if (logits.At(i, a) > bv) { bv = logits.At(i, a); best = a; }
    gym.Actions()[i] = best;
  }
  gym.StepBatch();
  for (ISC i = 0; i < B; ++i) total += gym.Rewards()[i];
  TensorFPCFree(observation); TensorFPCFree(logits); TensorFPCFree(values);
  return total / (FPC)B;
}
inline const CHA* Core(const CHA* args) {
#if _Seam >= _iGeekPacWorldCore
  _ATestBegin;
  _DROut(Headingf("Testing PacWorld (maze + ghosts + pellets)..."));

  int fails = 0;

  // --- Check 1: TLinearPolicy learns at envs=8 ---
  {
    PacWorldGym gym(8, 11, 11, 7);
    /* Manifest contract: the in-Room contract for a joining agent. */
    _DCheck(EnvironmentManifestValidate(&gym.Environment(0).Manifest()),
            "PacWorld manifest validates");
    _DCheck(TSEquals(gym.Environment(0).Manifest().name, "pacworld") != _NilP,
            "PacWorld manifest name == pacworld");
    /* Seed 1, not 11: with TLinearPolicy's lazy build fixed (it used to build
       every policy from the literal 12345, so all "seeds" were one run), seed 11
       starts at greedy +64.9 - already at the maze ceiling - and "after >
       before" could never hold. Sweep in _Agent/PacSeedSweep.cpp: seed 1 starts
       at -0.1 and reaches +65.5 in 1500 steps. The guard below rejects an
       already-strong start so the check cannot go vacuous again. */
    TLinearPolicy pol(PacWorldEnv::ObservationLength, PacWorldEnv::ActionCount, 1);
    pol.SetLearnRate(0.1f);
    PPO ppo(gym, pol, 4, 4);
    ppo.SetGamma(0.99f); ppo.SetLambda(0.95f);
    FPC before = GreedyReward(gym, pol);
    for (ISC s = 0; s < 1500; ++s) ppo.TrainStep();
    FPC after = GreedyReward(gym, pol);
    /* One source of truth: the printed verdict and the failure counter used to
       be computed from different expressions, so a printed FAIL could still
       leave fails == 0. `before < 5.0` rejects a start that is already at the
       ceiling, which would make "after > before" measure nothing. */
    const BOL learned = (after > before) && (before < 5.0f);
    Say(learned ? "PASS linear-learns (envs=8) before=" : "FAIL linear-learns (envs=8) before=");
    SayFPC(before);
    Say("  after=");
    SayFPC(after);
    if (!learned) ++fails;
  }

  // --- Check 2: TransformerPolicy runs clean on PacWorldGym (block biases) ---
  {
    PacWorldGym gym(8, 11, 11, 7);
    TransformerPolicy pol(PacWorldEnv::ObservationLength, PacWorldEnv::ActionCount,
                     /*dim=*/16, /*layers=*/2);
    pol.SetLearnRate(0.05f);
    PPO ppo(gym, pol, 4, 2);
    ppo.SetGamma(0.99f); ppo.SetLambda(0.95f);
    FPC before = GreedyReward(gym, pol);
    for (ISC s = 0; s < 300; ++s) ppo.TrainStep();
    FPC after = GreedyReward(gym, pol);
    Say(after >= before - 1.0f
           ? "PASS transformer-runs (envs=8) before="
           : "WARN transformer (no crash, reward flat/down) before=");
    SayFPC(before);
    Say("  after=");
    SayFPC(after);
  }

  Say(fails == 0 ? "VERIFY_TRAIN_PASS\n" : "VERIFY_TRAIN_FAILED\n");

#endif
  /* A failed check must fail the suite: `fails` used to be dropped here, so a
     printed FAIL still produced exit 0. */
  return fails == 0 ? _NilP : "pacworld_training_failed";
}

}  //< namespace PacWorldTest
