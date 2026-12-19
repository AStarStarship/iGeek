// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekPPOH
#define _iGeekPPOH
#include "Gym.h"
#include "Policy.h"
#include "Tensor.h"
namespace iGeek {
using namespace ::_;

/* PPO training loop over a vectorized Gym + a Policy.
vectorized-batch: mirrors the structure of the local reference Proximal Poicy 
Optimzation implementation's src/algo.cu fused PPO kernel — clipped policy loss,
value-clip (vf-clip), entropy bonus, GAE advantages — but in CPU FPC (no CUDA) 
on the ASCIICrabs no-stdlib type system.

The rollout buffer holds one full batch-step of experience:
actions, rewards, terminals, old logits, old logp, values, observation,
action_mask.  Preallocated at init, freed at close (preallocate-at-init 
pattern). */
struct PPOStats {
  FPC policy_loss_;
  FPC value_loss_;
  FPC entropy_;
  FPC approx_kl_;
  FPC explained_var_;
  FPC clip_fraction_;  //< Fraction of rows whose ratio left [1-eps, 1+eps].
};

/* One-step return target and raw advantage for a single transition.
Ending semantics: a terminated transition never bootstraps; a truncated
transition bootstraps from the value of the final observation; an ordinary
rollout boundary bootstraps from the next state's value. Keeping the three
cases separate is what stops a time limit from being scored as a death. */
inline void PpoGaeOneStep(FPC reward, FPC value_t, FPC value_next,
                          FPC value_final, BOL terminated, BOL truncated,
                          FPC gamma, FPC* advantage, FPC* target) {
  FPC bootstrap = 0.0f;
  if (!terminated) bootstrap = truncated ? value_final : value_next;
  const FPC adv = reward + gamma * bootstrap - value_t;
  if (advantage) *advantage = adv;
  if (target) *target = adv + value_t;
}

/* Probability ratio of the taken action, new policy over behaviour policy. */
inline FPC PpoRatio(FPC new_logp, FPC old_logp) {
  return FPC(exp(new_logp - old_logp));
}

/* Clipped surrogate for one row: min(ratio*A, clip(ratio,1-eps,1+eps)*A). */
inline FPC PpoClippedSurrogate(FPC ratio, FPC advantage, FPC clip_eps) {
  const FPC lo = 1.0f - clip_eps, hi = 1.0f + clip_eps;
  const FPC clipped = ratio < lo ? lo : (ratio > hi ? hi : ratio);
  const FPC raw = ratio * advantage, lim = clipped * advantage;
  return raw < lim ? raw : lim;
}

/* Gradient gate for the clipped surrogate: 1 while the unclipped branch wins,
0 once the clip removed the incentive. */
inline FPC PpoClipGate(FPC ratio, FPC advantage, FPC clip_eps) {
  const FPC lo = 1.0f - clip_eps, hi = 1.0f + clip_eps;
  if (advantage >= 0.0f) return ratio <= hi ? 1.0f : 0.0f;
  return ratio >= lo ? 1.0f : 0.0f;
}

class PPO {
 public:

  /* 
  @param gym     The vectorized environment (batch width = EnvironmentCount).
  @param policy  The trainable policy to update.
  @param horizon Steps per rollout (trajectory length).
  @param epochs  PPO update epochs per rollout. */
  PPO(Gym& gym, Policy& policy, ISC horizon, ISC epochs);

  ~PPO();

  /* Run one rollout (collect horizon batch-steps) then update the policy
  for `epochs` epochs. Returns the stats of the last epoch. */
  PPOStats TrainStep();

  /* GAE hyperparameters (standard defaults). */
  void SetGamma(FPC g);
  void SetLambda(FPC l);
  void SetClipEps(FPC e);
  void SetVfClipEps(FPC e);
  void SetEntropyCoef(FPC c);
  void SetValueCoef(FPC c);

  /* Approximate-KL early stop: after each UpdatePolicy epoch, stop the epoch
     loop once approx_kl exceeds kl_target. kl_target <= 0 disables early stop. */
  void SetKlTarget(FPC k);

  /* Global gradient-norm clipping: before the weight step, rescale the combined
     L2 norm of grad_logits/grad_value down to max_grad_norm when it exceeds it.
     0 (default) disables clipping. */
  void SetMaxGradNorm(FPC g);

  /* Number of UpdatePolicy epochs the last TrainStep actually ran (after any
     early stop). Exposed so seams can assert the early-stop fired. */
  ISC LastEpochsRun() const { return last_epochs_run_; }

  /* Corrected training path: transition-local ending flags, horizon bootstrap
     from V(s_T), value targets kept on the raw return scale, fresh forwards and
     the clipped ratio. Off by default so the legacy numerics stay reproducible
     for already-recorded runs; the golden fixtures in PpoGaeOneStep and
     PpoClippedSurrogate pin the corrected behaviour. */
  void SetCorrectedTraining(BOL on);
  BOL CorrectedTraining() { return corrected_; }

 private:

  /* Collect one rollout into the buffer. */
  void CollectRollout();
  
  /* Compute GAE advantages + returns from the buffer. */
  void ComputeAdvantages();

  /* One epoch of clipped PPO+value+entropy over minibatches. */
  PPOStats UpdatePolicy();

  Gym& gym_;
  Policy& policy_;
  ISC horizon_;
  ISC epochs_;

  // Rollout buffer (batched: [horizon * env_count] rows).
  TensorFPC observation_; //< [H*B, observation_len]
  TensorFPC old_logits_;  //< [H*B, A]
  TensorFPC values_;      //< [H*B]
  ISC* actions_;          //< [H*B]
  FPC* logp_;             //< [H*B]
  FPC* rewards_;          //< [H*B]
  FPC* terminals_;        //< [H*B]
  FPC* advantages_;       //< [H*B] normalized advantage (policy gradient only)
  FPC* returns_;          //< [H*B] target return from RAW advantage + V(s_t)
  FPC* truncated_;        //< [H*B] time-limit flag (bootstraps, does not cut value)
  TensorFPC last_values_; //< [B] V(s_T) for the state after the last step

  // Hyperparameters.
  FPC gamma_;
  FPC lam_;
  FPC clip_eps_;
  FPC vf_clip_eps_;
  FPC ent_coef_;
  FPC vf_coef_;
  FPC kl_target_;       //< approx-KL early-stop threshold (<= 0 disables).
  FPC max_grad_norm_;   //< global grad-norm clip (0 disables).
  BOL corrected_;  //< corrected GAE/ratio path (off = legacy numerics)
  ISC last_epochs_run_;  //< UpdatePolicy epochs the last TrainStep ran.
};

}        //< namespace iGeek
#endif   //< _iGeekPPOH
