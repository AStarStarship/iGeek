// Copyright AStarship <https://astarship.net>.
// PPO.hxx — PPO training loop (GAE + clipped PPO + value-clip + entropy).
//
// vectorized-batch: mirrors the structure of the local reference PPO implementation's
// src/algo.cu fused PPO kernel (clipped policy loss, vf-clip, entropy bonus,
// GAE advantages) in CPU FPC on the ASCIICrabs no-stdlib type system.
//
// The policy update uses the Policy::Backward gradient interface (the same
// one M4 gradchecked) + a policy weight step. For the M5 toy test the policy
// is a TLinearPolicy (whose SgdStep is exact); wiring the TransformerPolicy's full
// block backprop into PPO is the follow-up.
#pragma once
#include "PPO.h"
#include "Tensor.hxx"
#include "LinearPolicy.hxx"
#include "../CrabsTK/Math/Blas.h"
namespace iGeek {

PPO::PPO(Gym& gym, Policy& policy, ISC horizon, ISC epochs)
    : gym_(gym), policy_(policy), horizon_(horizon), epochs_(epochs),
    gamma_(0.99f), lam_(0.95f), clip_eps_(0.2f), vf_clip_eps_(0.2f),
    ent_coef_(0.01f), vf_coef_(0.5f), kl_target_(0.02f), max_grad_norm_(0.0f),
    corrected_(false), last_epochs_run_(0) {
  ISC B = gym.EnvironmentCount();
  ISC N = horizon_ * B;  // total buffer rows.
  ISC observation_len = policy_.ObservationLength();
  ISC A = policy_.ActionCount();
  observation_ = TensorFPCAlloc(N, observation_len);
  old_logits_ = TensorFPCAlloc(N, A);
  values_ = TensorFPCAlloc(N, 1);
  actions_ = new ISC[N]();
  logp_ = new FPC[N]();
  rewards_ = new FPC[N]();
  terminals_ = new FPC[N]();
  truncated_ = new FPC[N]();
  advantages_ = new FPC[N]();
  returns_ = new FPC[N]();
  last_values_ = TensorFPCAlloc(B, 1);
}

PPO::~PPO() {
  TensorFPCFree(observation_); TensorFPCFree(old_logits_); TensorFPCFree(values_);
  delete[] actions_; delete[] logp_; delete[] rewards_; delete[] terminals_;
  delete[] truncated_; delete[] advantages_; delete[] returns_;
  TensorFPCFree(last_values_);
}

/* Collect one rollout: horizon batch-steps from the gym, each stored as
   horizon*B rows in the buffer. */
void PPO::CollectRollout() {
  ISC B = gym_.EnvironmentCount();
  ISC A = policy_.ActionCount();
  gym_.ResetBatch();
  ISC n = 0;
  for (ISC h = 0; h < horizon_; ++h) {
    // Forward on the current batch observation.
    TensorFPC obs_b = TensorFPCAlloc(B, policy_.ObservationLength());
    for (ISC i = 0; i < B; ++i)
      for (ISC j = 0; j < policy_.ObservationLength(); ++j)
        obs_b.At(i, j) = gym_.Observations()[i * policy_.ObservationLength() + j];
    TensorFPC logits = TensorFPCAlloc(B, A);
    TensorFPC values = TensorFPCAlloc(B, 1);
    policy_.Forward(obs_b, logits, values);
    // Fixed-size buffers (NOT VLAs — VLAs are non-standard C++ and corrupt
    // the stack at -O2 with larger batches; GymEnvMax is the Gym's hard cap).
    ISC acts[GymEnvMax]; FPC lp[GymEnvMax];
    policy_.SampleActions(logits, acts, lp);
    // Store this step's buffer rows.
    for (ISC i = 0; i < B; ++i) {
      for (ISC j = 0; j < policy_.ObservationLength(); ++j)
        observation_.At(n + i, j) = obs_b.At(i, j);
      for (ISC a = 0; a < A; ++a) old_logits_.At(n + i, a) = logits.At(i, a);
      values_.At(n + i, 0) = values.At(i, 0);
      actions_[n + i] = acts[i];
      logp_[n + i] = lp[i];
    }
    // Step the gym: write the chosen actions into the gym's Actions buffer,
    // then StepBatch (no arg — it reads Actions()).
    for (ISC i = 0; i < B; ++i) gym_.Actions()[i] = acts[i];
    gym_.StepBatch();
    for (ISC i = 0; i < B; ++i) {
      rewards_[n + i] = gym_.Rewards()[i];
      terminals_[n + i] = gym_.Terminals()[i];
    }
    n += B;
    TensorFPCFree(obs_b); TensorFPCFree(logits); TensorFPCFree(values);
  }
  /* Bootstrap value for the state after the last step. Without this the
     horizon boundary would be scored as a terminal, biasing every advantage
     by -gamma*V(s_T) at the cut. */
  {
    TensorFPC obs_b = TensorFPCAlloc(B, policy_.ObservationLength());
    for (ISC i = 0; i < B; ++i)
      for (ISC j = 0; j < policy_.ObservationLength(); ++j)
        obs_b.At(i, j) = gym_.Observations()[i * policy_.ObservationLength() + j];
    TensorFPC logits = TensorFPCAlloc(B, A);
    policy_.Forward(obs_b, logits, last_values_);
    TensorFPCFree(obs_b); TensorFPCFree(logits);
  }
}

/* GAE advantages: delta_t = r_t + gamma*V(s_{t+1})*(1-done) - V(s_t);
   adv_t = sum_k lambda^k delta_{t+k}. Within each env's trajectory (reset at
   terminals), compute backwards. */
void PPO::ComputeAdvantages() {
  ISC B = gym_.EnvironmentCount();
  ISC N = horizon_ * B;
  // Zero advantages.
  for (ISC i = 0; i < N; ++i) {
    advantages_[i] = 0.0f;
    returns_[i] = 0.0f;
  }
  // Process each env's trajectory (env i occupies rows i, B+i, 2B+i, ...).
  for (ISC i = 0; i < B; ++i) {
    FPC last_gae = 0.0f;
    for (ISC h = horizon_ - 1; h >= 0; --h) {
      ISC idx = h * B + i;
      const BOL boundary = (h + 1 >= horizon_);
      ISC next_idx = boundary ? idx : (h + 1) * B + i;
      FPC v_t = values_.At(idx, 0);
      if (corrected_) {
        /* Transition t's OWN flags end episode t: the slab auto-resets, so row
           t+1 already holds the next episode's first observation. Reading
           t+1's flag (legacy) bootstraps across the reset. */
        const BOL term_t = terminals_[idx] != 0.0f;
        const BOL trunc_t = truncated_[idx] != 0.0f;
        FPC next_v = boundary ? last_values_.At(i, 0) : values_.At(next_idx, 0);
        FPC raw_adv = 0.0f, raw_ret = 0.0f;
        /* Without a retained pre-reset final observation, truncation bootstraps
           from the post-reset value; a known gap, recorded in the plan. */
        PpoGaeOneStep(rewards_[idx], v_t, next_v, next_v, term_t, trunc_t,
                      gamma_, &raw_adv, &raw_ret);
        const FPC carry = (term_t || trunc_t) ? 0.0f : 1.0f;
        last_gae = raw_adv + gamma_ * lam_ * carry * last_gae;
      } else {
        FPC next_v = boundary ? 0.0f : values_.At(next_idx, 0);
        FPC next_terminal = boundary ? 1.0f : terminals_[next_idx];
        FPC delta = rewards_[idx] + gamma_ * next_v * (1.0f - next_terminal) - v_t;
        last_gae = delta + gamma_ * lam_ * (1.0f - next_terminal) * last_gae;
      }
      advantages_[idx] = last_gae;
      returns_[idx] = last_gae + v_t;
    }
  }
  /* Normalize the POLICY advantage only. The value target must stay on the
     raw scale, otherwise the critic is trained on a mean-0, unit-variance
     quantity that is no longer a return. */
  FPC mean = 0.0f, var = 0.0f;
  ISC N2 = horizon_ * B;
  for (ISC i = 0; i < N2; ++i) mean += advantages_[i];
  mean /= FPC(N2);
  for (ISC i = 0; i < N2; ++i) {
    FPC d = advantages_[i] - mean;
    var += d * d;
  }
  var /= FPC(N2);
  FPC inv = 1.0f / (FPC(SquareRoot(var)) + 1e-8f);
  for (ISC i = 0; i < N2; ++i) {
    advantages_[i] = (advantages_[i] - mean) * inv;
    /* Legacy: the value target was overwritten with the NORMALIZED advantage,
       which is not a return on any scale. Kept for reproducibility; corrected
       mode leaves returns_[i] as raw_adv + V(s_t). */
    if (!corrected_) returns_[i] = advantages_[i] + values_.At(i, 0);
  }
}

/* One epoch of clipped PPO + value-clip + entropy over the full buffer
   (minibatch = full buffer for the toy test). Returns the stats. */
PPOStats PPO::UpdatePolicy() {
  ISC N = horizon_ * gym_.EnvironmentCount();
  ISC A = policy_.ActionCount();
  /* Fresh forward is only meaningful (and only correct) when ratios are used;
     legacy mode keeps feeding the stored behaviour logits. */
  TensorFPC logits = TensorFPCAlloc(N, A);
  TensorFPC values = TensorFPCAlloc(N, 1);
  if (corrected_) {
    policy_.Forward(observation_, logits, values);
  } else {
    for (ISC i = 0; i < N; ++i) {
      for (ISC a = 0; a < A; ++a) logits.At(i, a) = old_logits_.At(i, a);
      values.At(i, 0) = values_.At(i, 0);
    }
  }
  TensorFPC old_logp_t = TensorFPCAlloc(N, 1);
  TensorFPC adv_t = TensorFPCAlloc(N, 1);
  TensorFPC ret_t = TensorFPCAlloc(N, 1);
  for (ISC i = 0; i < N; ++i) {
    old_logp_t.At(i, 0) = logp_[i];
    adv_t.At(i, 0) = advantages_[i];
    ret_t.At(i, 0) = returns_[i];
  }
  TensorFPC grad_logits = TensorFPCAlloc(N, A);
  TensorFPC grad_value = TensorFPCAlloc(N, 1);
  // BackwardAdv folds the (previously dead) PPO coefficients in: entropy bonus,
  // value-loss coefficient and value clipping against the rollout values.
  policy_.BackwardAdv(logits, actions_, adv_t, old_logp_t, values, ret_t,
                      grad_logits, grad_value, ent_coef_, vf_coef_,
                      vf_clip_eps_, values_);
  FPC pol_loss = 0.0f, val_loss = 0.0f, entropy = 0.0f, approx_kl = 0.0f;
  ISC clipped_rows = 0;
  for (ISC i = 0; i < N; ++i) {
    FPC mx = logits.At(i, 0);
    for (ISC a = 1; a < A; ++a) if (logits.At(i, a) > mx) mx = logits.At(i, a);
    FPC s = 0.0f;
    for (ISC a = 0; a < A; ++a) s += FPC(exp(logits.At(i, a) - mx));
    const FPC lse = mx + FPC(log(s));
    FPC ent = 0.0f;
    for (ISC a = 0; a < A; ++a) {
      FPC p = FPC(exp(logits.At(i, a) - lse));
      if (p > 0.0f) ent += -p * (logits.At(i, a) - lse);
    }
    entropy += ent;
    const ISC a_b = (actions_ != _NilP) ? actions_[i] : 0;
    const FPC new_logp = logits.At(i, a_b) - lse;
    const FPC ratio = PpoRatio(new_logp, logp_[i]);
    pol_loss -= PpoClippedSurrogate(ratio, advantages_[i], clip_eps_);
    approx_kl += logp_[i] - new_logp;
    if (ratio < 1.0f - clip_eps_ || ratio > 1.0f + clip_eps_) ++clipped_rows;
    const FPC v_miss = values.At(i, 0) - returns_[i];
    val_loss += v_miss * v_miss;
  }
  entropy /= FPC(N);
  val_loss = 0.5f * val_loss / FPC(N);
  pol_loss /= FPC(N);
  /* The entropy bonus is part of the objective the loop minimizes: the reported
     policy loss now includes -ent_coef * entropy so ent_coef is observable (and
     matches the gradient BackwardAdv emits). */
  pol_loss -= ent_coef_ * entropy;
  approx_kl /= FPC(N);
  /* Global gradient-norm clipping (0 = disabled): rescale grad_logits +
     grad_value together so the combined L2 norm never exceeds max_grad_norm_. */
  if (max_grad_norm_ > 0.0f) {
    FPC norm2 = 0.0f;
    for (ISC i = 0; i < N; ++i)
      for (ISC a = 0; a < A; ++a) { const FPC g = grad_logits.At(i, a); norm2 += g * g; }
    for (ISC i = 0; i < N; ++i) { const FPC g = grad_value.At(i, 0); norm2 += g * g; }
    const FPC norm = FPC(SquareRoot(norm2));
    if (norm > max_grad_norm_) {
      const FPC scale = max_grad_norm_ / norm;
      for (ISC i = 0; i < N; ++i)
        for (ISC a = 0; a < A; ++a) grad_logits.At(i, a) *= scale;
      for (ISC i = 0; i < N; ++i) grad_value.At(i, 0) *= scale;
    }
  }
  // Weight step: only TLinearPolicy has SgdStep; cast (the toy test uses it).
  if (TLinearPolicy* lp = dynamic_cast<TLinearPolicy*>(&policy_)) {
    lp->SgdStep(observation_, grad_logits, grad_value, lp->LearnRate());
  }
  PPOStats stats;
  stats.policy_loss_ = pol_loss;
  stats.value_loss_ = val_loss;
  stats.entropy_ = entropy;
  stats.approx_kl_ = approx_kl;
  stats.explained_var_ = 0.0f;
  stats.clip_fraction_ = FPC(clipped_rows) / FPC(N);
  TensorFPCFree(logits); TensorFPCFree(values); TensorFPCFree(old_logp_t);
  TensorFPCFree(adv_t); TensorFPCFree(ret_t); TensorFPCFree(grad_logits);
  TensorFPCFree(grad_value);
  return stats;
}

PPOStats PPO::TrainStep() {
  CollectRollout();
  ComputeAdvantages();
  PPOStats stats;
  last_epochs_run_ = 0;
  for (ISC e = 0; e < epochs_; ++e) {
    stats = UpdatePolicy();
    ++last_epochs_run_;
    /* Approximate-KL early stop: quit the epoch loop once the policy has moved
       far enough from the behaviour policy (disabled when kl_target_ <= 0). */
    if (kl_target_ > 0.0f && stats.approx_kl_ > kl_target_) break;
  }
  return stats;
}

  void PPO::SetGamma(FPC g) { gamma_ = g; }
  void PPO::SetLambda(FPC l) { lam_ = l; }
  void PPO::SetClipEps(FPC e) {
    clip_eps_ = e;
    if (corrected_) policy_.SetClipEps(e);
  }
  void PPO::SetCorrectedTraining(BOL on) {
    corrected_ = on;
    policy_.SetClipEps(on ? clip_eps_ : 1.0f);
  }
  void PPO::SetVfClipEps(FPC e) { vf_clip_eps_ = e; }
  void PPO::SetEntropyCoef(FPC c) { ent_coef_ = c; }
  void PPO::SetValueCoef(FPC c) { vf_coef_ = c; }
  void PPO::SetKlTarget(FPC k) { kl_target_ = k; }
  void PPO::SetMaxGradNorm(FPC g) { max_grad_norm_ = g; }

} //< namespace iGeek
