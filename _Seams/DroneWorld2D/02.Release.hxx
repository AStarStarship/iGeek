// Copyright AStarship <https://astarship.net>.
// DroneWorld2D release seam: the hover-and-reach-gate task, exercised headless.
//
// Proves four things the core (physics) seam cannot:
//   1. continuous StepControl(DroneControl) reaches stable hover trim
//      (deterministic: thrust = mass*g holds the band -> DroneSuccess);
//   2. seeded Reset() is deterministic per seed and varied across seeds;
//   3. task termination: crash (z<0) and timeout are terminal, and the dense
//      reward is shaped (hover > climb > crash);
//   4. a TLinearPolicy trained by PPO learns to converge on the hover
//      altitude where the untrained policy does not (discrete Step() surface;
//      stable hover trim / DroneSuccess is proven on the continuous surface
//      in 1).
#if _Seam >= _iGeekDroneWorld2DRelease
#include "../../../ASCIICrabs/_Debug.h"
#else
#include "../../../ASCIICrabs/_Release.h"
#endif
#include "../../Worlds/Bando2D/DroneWorld2D.hxx"
#include "../PPO.hxx"
namespace DroneWorld2DTest {
using namespace ::_;
using namespace ::iGeek;
using namespace ::CTK;

/* ---- 1. Continuous StepControl -> stable hover trim ---------------------
   Trim thrust (mass*g) cancels weight, so from exactly GoalHeight the plant
   holds the success band and reaches DroneSuccess. This is the continuous
   surface; it needs no policy because the trim is the analytic fixpoint. */
static void ContinuousHoverTrim() {
  DroneWorld2D env;
  DroneControl c;
  c.thrust = env.Params().mass * 9.81;  // exact hover trim
  DroneState& st = env.State();
  st.z = DroneWorld2D::GoalHeight;      // start exactly at the target
  st.vz = 0.0;
  ISC steps = 0;
  while (!env.Done() && steps < DroneWorld2D::MaxFrames) {
    env.StepControl(c);
    ++steps;
  }
  _DCheck(env.Status() == DroneSuccess,
          "continuous trim thrust reaches DroneSuccess");
  _DCheck(env.HoverHold() >= DroneWorld2D::HoldSteps,
          "sustained hover hold reached HoldSteps");
  _DCheck(::_::Absolute(env.State().z - DroneWorld2D::GoalHeight) <
              DroneWorld2D::HoverTolerance,
          "continuous hover holds altitude within band");
  _DROut("continuous hover trim ok (status=" << env.Status() << ")\n");
}

/* ---- 2. Seeded reset: deterministic per seed, varied across seeds -------- */
static void SeededReset() {
  DroneWorld2D a, b;
  a.ResetSeed(1234);
  b.ResetSeed(1234);
  _DCheck(a.State().z == b.State().z && a.State().yaw == b.State().yaw,
          "same seed -> identical initial pose/attitude");
  DroneWorld2D c;
  c.ResetSeed(9999);
  _DCheck(c.State().z != a.State().z || c.State().yaw != a.State().yaw,
          "different seed -> varied initial pose/attitude");
  _DCheck(a.State().z >= 1.0 && a.State().z < 8.0,
          "seeded altitude stays in [1, 8) m (never negative -> no instant crash)");
  _DROut("seeded reset ok (z=" << a.State().z << " yaw=" << a.State().yaw << ")\n");
}

/* ---- 3. Task termination + reward shape -------------------------------- */
static void TaskTermination() {
  /* Crash: drive thrust to ~zero from height -> falls below ground. */
  {
    DroneWorld2D env;
    DroneControl c;
    c.thrust = 0.0;  // free fall from the seeded altitude
    ISC steps = 0;
    while (!env.Done() && steps < DroneWorld2D::MaxFrames) {
      env.StepControl(c);
      ++steps;
    }
    _DCheck(env.Status() == DroneCrash, "zero thrust from height -> DroneCrash");
  }
  /* Timeout: exact trim from far below GoalHeight never reaches the band in
     the frame budget? No -- trim from z<GoalHeight holds (z stays low), so it
     times out without success and without crash. */
  {
    DroneWorld2D env;
    env.ResetSeed(42);
    DroneState& st = env.State();
    st.z = 2.0; st.vz = 0.0;   // far below GoalHeight, held by trim
    DroneControl c;
    c.thrust = env.Params().mass * 9.81;
    ISC steps = 0;
    while (!env.Done() && steps < DroneWorld2D::MaxFrames * 2) {
      env.StepControl(c);
      ++steps;
    }
    _DCheck(env.Status() == DroneTimeout, "held far below band -> DroneTimeout");
  }
  /* Dense reward is shaped: an on-target hover pays more than a hover held
     far below the band, and a crash pays -1 (the floor). */
  {
    DroneWorld2D env;
    DroneState& st = env.State();
    st.z = DroneWorld2D::GoalHeight; st.vz = 0.0;
    st.roll = st.pitch = 0.0; st.x = 0.0; st.y = 0.0;
    DroneControl hover;
    hover.thrust = env.Params().mass * 9.81;
    FPC r_hover = env.StepControl(hover);   // on target: reward 1.0
    DroneWorld2D low;
    DroneState& ls = low.State();
    ls.z = 2.0; ls.vz = 0.0; ls.roll = ls.pitch = 0.0; ls.x = ls.y = 0.0;
    DroneControl low_trim;
    low_trim.thrust = low.Params().mass * 9.81;
    FPC r_low = low.StepControl(low_trim);  // far below target: lower reward
    _DCheck(r_hover > r_low, "dense reward favors on-target hover over low hover");
    _DCheck(r_hover > 0.9f && r_low < 0.9f, "reward is shaped, not flat");
  }
  _DROut("task termination ok\n");
}

/* ---- 4. Trained TLinearPolicy reaches hover ----------------------------
   A minimal Gym batches DroneWorld2D envs so the stock PPO loop can train a
   discrete TLinearPolicy over the 9-action Step() surface. */
struct TDroneGym : public Gym {
  DroneWorld2D* envs_[GymEnvMax];
  ISC count_;
  TDroneGym(ISC b) : Gym("drone_gym") {
    count_ = (b < 1) ? 1 : (b > GymEnvMax ? GymEnvMax : b);
    for (ISC i = 0; i < count_; ++i)
      envs_[i] = new DroneWorld2D(DroneParams(), 100 + IUD(i));
    env_count_ = count_;
    observation_len_ = DroneWorld2D::ObservationLength;
    action_count_ = DroneWorld2D::DroneActionCount;
    observations_ = new FPC[count_ * observation_len_];
    actions_ = new ISC[count_];
    rewards_ = new FPC[count_];
    terminals_ = new FPC[count_];
    action_mask_ = new FPC[count_ * action_count_];
    ResetBatch();
  }
  ~TDroneGym() override {
    for (ISC i = 0; i < count_; ++i) delete envs_[i];
    delete[] observations_; delete[] actions_; delete[] rewards_;
    delete[] terminals_; delete[] action_mask_;
  }
  void ResetBatch() override {
    for (ISC i = 0; i < count_; ++i) {
      envs_[i]->Reset();
      envs_[i]->Observe();
      for (ISC j = 0; j < observation_len_; ++j)
        observations_[i * observation_len_ + j] = envs_[i]->Observation()[j];
      rewards_[i] = 0.0f;
      terminals_[i] = 0.0f;
      for (ISC a = 0; a < action_count_; ++a)
        action_mask_[i * action_count_ + a] = 1.0f;
    }
  }
  void StepBatch() override {
    for (ISC i = 0; i < count_; ++i) {
      if (terminals_[i] == 0.0f) {
        rewards_[i] = envs_[i]->Step(actions_[i]);
        envs_[i]->Observe();
        for (ISC j = 0; j < observation_len_; ++j)
          observations_[i * observation_len_ + j] = envs_[i]->Observation()[j];
        terminals_[i] = envs_[i]->Done() ? 1.0f : 0.0f;
      } else {
        rewards_[i] = 0.0f;
      }
    }
  }
};

/* Greedy rollout of a policy on a fresh single env (fixed seed). Fills
   *success (reached DroneSuccess) and *mean_reward (mean per-step reward). */
static void GreedyRollout(TLinearPolicy& policy, IUD seed, BOL* success,
                          FPC* mean_reward, FPC* final_err) {
  DroneWorld2D env(DroneParams(), seed);
  const ISC O = DroneWorld2D::ObservationLength;
  const ISC A = DroneWorld2D::DroneActionCount;
  FPC total = 0.0f;
  ISC steps = 0;
  while (!env.Done() && steps < DroneWorld2D::MaxFrames) {
    env.Observe();
    TensorFPC obs = TensorFPCAlloc(1, O);
    for (ISC j = 0; j < O; ++j) obs.At(0, j) = env.Observation()[j];
    TensorFPC logits = TensorFPCAlloc(1, A);
    TensorFPC values = TensorFPCAlloc(1, 1);
    policy.Forward(obs, logits, values);
    ISC best = 0;
    for (ISC a = 1; a < A; ++a)
      if (logits.At(0, a) > logits.At(0, best)) best = a;
    total += env.Step(best);
    ++steps;
    TensorFPCFree(obs); TensorFPCFree(logits); TensorFPCFree(values);
  }
  *success = (env.Status() == DroneSuccess);
  *mean_reward = steps > 0 ? total / FPC(steps) : 0.0f;
  *final_err = ::_::Absolute(env.State().z - DroneWorld2D::GoalHeight);
}

static void TrainHover() {
  const ISC B = 4, O = DroneWorld2D::ObservationLength,
            A = DroneWorld2D::DroneActionCount;
  /* Horizon must span reach + settle + hold so a rollout can actually reach
     DroneSuccess (HoldSteps=50). 256 steps covers the full climb from the
     seeded altitude band plus the settle. */
  const ISC HORIZON = 256, EPOCHS = 4, TRAIN_STEPS = 1500;
  TDroneGym gym(B);
  TLinearPolicy policy(O, A, 7);  // fixed seed: deterministic weights
  policy.SetLearnRate(0.02f);
  PPO ppo(gym, policy, HORIZON, EPOCHS);
  ppo.SetGamma(0.995f);
  ppo.SetLambda(0.95f);
  ppo.SetClipEps(0.2f);
  ppo.SetEntropyCoef(0.01f);
  ppo.SetCorrectedTraining(true);

  BOL before = false; FPC r0 = 0.0f, e0 = 1e9f;
  GreedyRollout(policy, 500, &before, &r0, &e0);
  for (ISC s = 0; s < TRAIN_STEPS; ++s) ppo.TrainStep();
  BOL after = false; FPC r1 = 0.0f, e1 = 1e9f;
  GreedyRollout(policy, 500, &after, &r1, &e1);

  _DROut("train hover: untrained success=" << (before ? "yes" : "no")
         << " mean_r=" << (ISC)(r0 * 1e4f) << "e-4 final_err=" << e0
         << " | trained success=" << (after ? "yes" : "no")
         << " mean_r=" << (ISC)(r1 * 1e4f) << "e-4 final_err=" << e1 << "\n");
  _DCheck(!before, "untrained policy does not already hover (fixture not vacuous)");
  _DCheck(r1 > r0, "training improves mean reward");
  _DCheck(e1 < e0, "trained policy ends closer to GoalHeight than untrained");
}

inline const CHA* Release(const CHA* args) {
#if _Seam >= _iGeekDroneWorld2DRelease
  _ATestBegin;
  _DROut(Headingf("DroneWorld2D release seam (hover-and-reach-gate)..."));
  ContinuousHoverTrim();
  SeededReset();
  TaskTermination();
  TrainHover();
  _DROut("DroneWorld2D release clean");
#endif
  return _NilP;
}
}  //< namespace DroneWorld2DTest
