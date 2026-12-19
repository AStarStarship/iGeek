// Copyright AStarship <https://astarship.net>.
#if _Seam >= _iGeekCardsWorldCore
#include "../PPO.hxx"
namespace CardsWorldTest {
using namespace ::_;
using namespace iGeek; 

inline ISC& PPFAILS() {
  static ISC count = 0;
  return count;
}
#define PP_CHECK(cond)                                       \
  do {                                                       \
    if (!::_::Test(cond)) {                                  \
      ++PPFAILS();                                           \
      ::_::RefOut() << "\nFAILURE PPO at line:" << __LINE__  \
                    << " in \"" << __FILE__ << "\"\n";       \
    }                                                        \
  } while (0)

/* A toy gym: B parallel 1-step "match the target" envs. observation[0] = target bit
   (0 or 1) + noise; the correct action == target. Episode = 1 step (terminal
   always). Reward +1 correct, -1 wrong. */
struct TToyGym : public Gym {
  ISC targets_[8];
  TToyGym(ISC b) : Gym("toy") {
    env_count_ = b < 1 ? 1 : (b > GymEnvMax ? GymEnvMax : b);
    observation_len_ = 2;
    action_count_ = 2;
    observations_ = new FPC[env_count_ * observation_len_]();
    actions_ = new ISC[env_count_]();
    rewards_ = new FPC[env_count_]();
    terminals_ = new FPC[env_count_]();
    action_mask_ = new FPC[env_count_ * action_count_]();
    // Fixed targets (deterministic): env i's target = (i % 2).
    for (ISC i = 0; i < env_count_; ++i) targets_[i] = (i % 2);
    ResetBatch();
  }
  ~TToyGym() override {
    delete[] observations_; delete[] actions_; delete[] rewards_;
    delete[] terminals_; delete[] action_mask_;
  }
  void ResetBatch() override {
    for (ISC i = 0; i < env_count_; ++i) {
      // observation[0] = target, observation[1] = 0 (a second feature to make it non-trivial).
      observations_[i * observation_len_ + 0] = (FPC)targets_[i];
      observations_[i * observation_len_ + 1] = 0.0f;
      rewards_[i] = 0.0f;
      terminals_[i] = 1.0f;  // 1-step env.
      action_mask_[i * action_count_ + 0] = 1.0f;
      action_mask_[i * action_count_ + 1] = 1.0f;
    }
  }
  void StepBatch() override {
    for (ISC i = 0; i < env_count_; ++i) {
      ISC a = Actions()[i];
      rewards_[i] = (a == targets_[i]) ? 1.0f : -1.0f;
      terminals_[i] = 1.0f;
    }
  }
};

/* Named PpoTest, not PPO: a function named PPO in this namespace hides the
   class and made the file uncompilable, which is why it sat outside the suite. */
inline const CHA* PpoTest(const CHA* args) {
  _ATestBegin;
  const ISC B = 8, OBS = 2, A = 2, HORIZON = 1, EPOCHS = 4;  // B <= GymEnvMax (8)
  const ISC TRAIN_STEPS = 300;

  TToyGym gym(B);
  /* Seed 1, not 777: with obs = [target, 0] a random init satisfies the rule by
     luck for about half of all seeds, and 777 was one of them (r0 = +1.0), which
     made "r1 > r0" unsatisfiable. Sweep in _Agent/PpoSeedSweep.cpp: seed 1
     starts at r0 = 0.0 and reaches +1.0. The guard below fails loudly if this
     regresses, so a lucky init cannot silently make the check vacuous again. */
  TLinearPolicy policy(OBS, A, 1);
  policy.SetLearnRate(0.3f);
  PPO ppo(gym, policy, HORIZON, EPOCHS);
  ppo.SetGamma(0.9f);
  ppo.SetLambda(0.9f);
  ppo.SetClipEps(0.2f);
  ppo.SetEntropyCoef(0.01f);

  /* Measure the untrained policy BEFORE any TrainStep. A leftover placeholder
     loop used to run 20 TrainStep calls first (and discard their stats), so
     "reward before training" was measured after the policy had already
     learned the rule: r0 came back +1.0 and r1 > r0 could not hold. */
  // measure(): run the policy greedily on the gym and average the rewards.
  auto measure = [&]() -> FPC {
    gym.ResetBatch();
    TensorFPC observation = TensorFPCAlloc(B, OBS);
    for (ISC i = 0; i < B; ++i)
      for (ISC j = 0; j < OBS; ++j) observation.At(i, j) = gym.Observations()[i * OBS + j];
    TensorFPC logits = TensorFPCAlloc(B, A);
    TensorFPC values = TensorFPCAlloc(B, 1);
    policy.Forward(observation, logits, values);
    /* Greedy, not sampled. measure() used SampleActions, so the "before"
       number was a single 8-draw lottery: at some seeds the untrained policy
       scored +1.0 by luck and r1 > r0 could not hold even when the policy had
       learned the rule perfectly. Argmax makes before/after deterministic. */
    for (ISC i = 0; i < B; ++i) {
      ISC best = 0;
      for (ISC a = 1; a < A; ++a)
        if (logits.At(i, a) > logits.At(i, best)) best = a;
      gym.Actions()[i] = best;
    }
    gym.StepBatch();
    FPC r = 0.0f;
    for (ISC i = 0; i < B; ++i) r += gym.Rewards()[i];
    TensorFPCFree(observation); TensorFPCFree(logits); TensorFPCFree(values);
    return r / (FPC)B;  // mean reward in [-1, 1].
  };

  FPC r0 = measure();
  _DROut("PPO: reward before training (mean) = " << (ISC)(r0 * 1e6f) << "e-6\n");

  // Train.
  for (ISC s = 0; s < TRAIN_STEPS; ++s) {
    ppo.TrainStep();
  }
  FPC r1 = measure();
  _DROut("PPO: reward after " << TRAIN_STEPS << " steps (mean) = "
                              << (ISC)(r1 * 1e6f) << "e-6\n");

  // The policy must have IMPROVED: reward after > reward before.
  PP_CHECK(r1 > r0);
  /* A fixture whose untrained policy is already optimal measures nothing.
     This is not a hypothesis about PPO; it is a property of the fixture. */
  PP_CHECK(r0 < 0.9f);
  // And it should have learned the rule: reward close to +1 (the optimum).
  // With 300 steps x 4 epochs on a 2-action linear task, it should be > 0.5.
  PP_CHECK(r1 > 0.5f);
  _DROut("PPO: learned mean reward " << (ISC)(r1 * 1e4f) << "e-4 "
            << (r1 > 0.5f ? "(PASS: rule learned)" : "(WARN: weak)") << "\n");

  /* Golden endings (fixed constants, no learning involved): reward 2, V(s_t) 5,
     gamma 0.9, next ordinary value 7, pre-reset final value 11.
     Absorbing termination -> advantage -3.0, target 2.0
     External truncation   -> advantage  6.9, target 11.9
     Ordinary boundary     -> advantage  3.3, target  8.3                 */
  {
    FPC adv = 0.0f, tgt = 0.0f;
    PpoGaeOneStep(2.0f, 5.0f, 7.0f, 11.0f, true, false, 0.9f, &adv, &tgt);
    PP_CHECK(adv > -3.0001f && adv < -2.9999f && tgt > 1.9999f && tgt < 2.0001f);
    PpoGaeOneStep(2.0f, 5.0f, 7.0f, 11.0f, false, true, 0.9f, &adv, &tgt);
    PP_CHECK(adv > 6.8999f && adv < 6.9001f && tgt > 11.8999f && tgt < 11.9001f);
    PpoGaeOneStep(2.0f, 5.0f, 7.0f, 11.0f, false, false, 0.9f, &adv, &tgt);
    PP_CHECK(adv > 3.2999f && adv < 3.3001f && tgt > 8.2999f && tgt < 8.3001f);
    /* Clipped surrogate, clip 0.2: ratio 1.5 with +1 -> 1.2; 0.5 with -1 -> -0.8. */
    PP_CHECK(PpoClippedSurrogate(1.5f, 1.0f, 0.2f) > 1.1999f &&
             PpoClippedSurrogate(1.5f, 1.0f, 0.2f) < 1.2001f);
    PP_CHECK(PpoClippedSurrogate(0.5f, -1.0f, 0.2f) > -0.8001f &&
             PpoClippedSurrogate(0.5f, -1.0f, 0.2f) < -0.7999f);
    PP_CHECK(PpoClipGate(1.5f, 1.0f, 0.2f) == 0.0f);   // clipped away
    PP_CHECK(PpoClipGate(1.1f, 1.0f, 0.2f) == 1.0f);   // still active
  }

  /* --- Coefficients-are-live assertions (the three setters used to be dead).
     (a) ent_coef changes the objective; (b) KL early-stop fires; (c) grad-norm
     clip bounds the weight step. --- */

  /* Snapshot W / Wv so a later step's weight delta can be measured. */
  auto snap = [](TLinearPolicy& pol, TensorFPC& w, TensorFPC& wv) {
    w = TensorFPCAlloc(pol.W().rows_, pol.W().cols_);
    wv = TensorFPCAlloc(pol.Wv().rows_, pol.Wv().cols_);
    for (ISC f = 0; f < pol.W().rows_; ++f)
      for (ISC a = 0; a < pol.W().cols_; ++a) w.At(f, a) = pol.W().At(f, a);
    for (ISC f = 0; f < pol.Wv().rows_; ++f) wv.At(f, 0) = pol.Wv().At(f, 0);
  };
  /* Squared L2 norm of the policy's weight change since the snapshot. */
  auto weight_delta2 = [](TLinearPolicy& pol, TensorFPC w0,
                          TensorFPC wv0) -> FPC {
    FPC n2 = 0.0f;
    TensorFPC& W = pol.W();
    for (ISC f = 0; f < W.rows_; ++f)
      for (ISC a = 0; a < W.cols_; ++a) {
        FPC d = W.At(f, a) - w0.At(f, a); n2 += d * d;
      }
    TensorFPC& Wv = pol.Wv();
    for (ISC f = 0; f < Wv.rows_; ++f) {
      FPC d = Wv.At(f, 0) - wv0.At(f, 0); n2 += d * d;
    }
    return n2;
  };

  /* (a) ent_coef is live: 0 vs default changes the first-epoch policy loss
     (the objective now folds in -ent_coef * entropy). */
  {
    TToyGym g0(B); TLinearPolicy p0(OBS, A, 1); p0.SetLearnRate(0.3f);
    PPO q0(g0, p0, HORIZON, 1);
    q0.SetGamma(0.9f); q0.SetLambda(0.9f); q0.SetClipEps(0.2f);
    q0.SetEntropyCoef(0.0f);
    PPOStats s0 = q0.TrainStep();

    TToyGym g1(B); TLinearPolicy p1(OBS, A, 1); p1.SetLearnRate(0.3f);
    PPO q1(g1, p1, HORIZON, 1);
    q1.SetGamma(0.9f); q1.SetLambda(0.9f); q1.SetClipEps(0.2f);
    q1.SetEntropyCoef(0.01f);
    PPOStats s1 = q1.TrainStep();

    FPC d = s1.policy_loss_ - s0.policy_loss_;
    _DROut("PPO ent_coef: loss0=" << (ISC)(s0.policy_loss_ * 1e6f)
           << "e-6 loss1=" << (ISC)(s1.policy_loss_ * 1e6f)
           << "e-6 (delta " << (ISC)(d * 1e6f) << "e-6)\n");
    PP_CHECK(d != 0.0f);   // entropy bonus moved the objective
    PP_CHECK(d < 0.0f);    // the bonus lowers the minimized loss
  }

  /* (b) approx-KL early stop: disabled (<=0) runs full epochs; a tiny positive
     target stops early. Corrected mode so approx_kl becomes non-zero after the
     first epoch's weight step. */
  {
    TToyGym gd(B); TLinearPolicy pd(OBS, A, 1); pd.SetLearnRate(0.3f);
    PPO qd(gd, pd, HORIZON, EPOCHS);
    qd.SetGamma(0.9f); qd.SetLambda(0.9f); qd.SetClipEps(0.2f);
    qd.SetCorrectedTraining(true);
    qd.SetKlTarget(0.0f);   // disabled -> full epochs
    qd.TrainStep();
    PP_CHECK(qd.LastEpochsRun() == EPOCHS);

    TToyGym ge(B); TLinearPolicy pe(OBS, A, 1); pe.SetLearnRate(-0.3f);  // reverse
    PPO qe(ge, pe, HORIZON, EPOCHS);
    qe.SetGamma(0.9f); qe.SetLambda(0.9f); qe.SetClipEps(0.2f);
    qe.SetCorrectedTraining(true);
    qe.SetKlTarget(1e-4f);   // tiny -> stop once approx_kl > 0
    qe.TrainStep();
    _DROut("PPO kl-target: disabled epochs=" << qd.LastEpochsRun()
           << " early-stop epochs=" << qe.LastEpochsRun() << "\n");
    PP_CHECK(qe.LastEpochsRun() < EPOCHS);
  }

  /* (c) global grad-norm clip bounds the weight step. */
  {
    TToyGym g0(B); TLinearPolicy p0(OBS, A, 1); p0.SetLearnRate(0.3f);
    p0.Build(1);   // force weight init so the snapshot sees real weights
    PPO q0(g0, p0, HORIZON, 1);
    q0.SetGamma(0.9f); q0.SetLambda(0.9f); q0.SetClipEps(0.2f);
    q0.SetMaxGradNorm(0.0f);   // disabled
    TensorFPC w0, wv0; snap(p0, w0, wv0);
    q0.TrainStep();
    FPC d0 = weight_delta2(p0, w0, wv0);

    TToyGym g1(B); TLinearPolicy p1(OBS, A, 1); p1.SetLearnRate(0.3f);
    p1.Build(1);
    PPO q1(g1, p1, HORIZON, 1);
    q1.SetGamma(0.9f); q1.SetLambda(0.9f); q1.SetClipEps(0.2f);
    q1.SetMaxGradNorm(0.05f);   // small cap -> clipping engages
    TensorFPC w1, wv1; snap(p1, w1, wv1);
    q1.TrainStep();
    FPC d1 = weight_delta2(p1, w1, wv1);

    _DROut("PPO grad-norm: unclipped delta2=" << (ISC)(d0 * 1e6f)
           << "e-6 clipped delta2=" << (ISC)(d1 * 1e6f) << "e-6\n");
    PP_CHECK(d1 < d0);   // clipping shrank the weight step
    TensorFPCFree(w0); TensorFPCFree(wv0); TensorFPCFree(w1); TensorFPCFree(wv1);
  }

  if (PPFAILS() != 0) {
    _DROut("\n" << PPFAILS() << " PPO assertion(s) FAILED\n");
    return "cards_world_ppo_test_failure";
  }
  return _NilP;
}
}  //< namespace CardsWorldTest
#endif
