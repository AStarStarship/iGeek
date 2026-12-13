// Copyright AStarship <https://astarship.net>.
#include "RandomPolicyAgent.h"
#pragma once
#ifndef _iGeekRandomPolicyAgentHXX
#define _iGeekRandomPolicyAgentHXX
namespace iGeek {
using namespace ::_;

/* 64-bit LCG (Numerical Recipes 64-bit constants). Self-contained and
   deterministic per seed; no <random>, matching iGeek's stdlib-free policy.
   Baseline-grade RNG: uniform enough for a random policy, not cryptographic. */
IUD RandomPolicyAgent::Next() {
  rng_state_ = rng_state_ * IUD(6364136223846793005ULL) +
               IUD(1442695040888963407ULL);
  return rng_state_;
}

RandomPolicyAgent::RandomPolicyAgent(Gym* gym, IUD seed)
    : gym_(gym),
      action_count_(gym ? gym->Manifest().action_count : ISC(0)),
      rng_state_(seed ? seed : IUD(42)) {}

/* Uniform sample over ONE env's legal actions, per the action mask.
   Mask semantics (Gym.h): 1.0 legal / 0.0 illegal, laid out flat as
   [env * action_count + a]. If no entry is legal (mask unpopulated or all
   zero), every action is treated as legal. */
ISC RandomPolicyAgent::SampleLegalAction(ISC env) {
  if (action_count_ <= ISC(0)) return ISC(0);
  const FPC* mask = gym_->ActionMask() + env * action_count_;
  ISC legal = ISC(0);
  for (ISC a = ISC(0); a < action_count_; ++a) {
    if (mask[a] > FPC(0.5f)) ++legal;
  }
  if (legal == ISC(0)) {
    /* No mask populated -> uniform over the whole action space. */
    return ISC(Next() % IUD(action_count_));
  }
  ISC k = ISC(Next() % IUD(legal));
  for (ISC a = ISC(0); a < action_count_; ++a) {
    if (mask[a] > FPC(0.5f)) {
      if (k == ISC(0)) return a;
      --k;
    }
  }
  return ISC(0);
}

void RandomPolicyAgent::Act() {
  if (!gym_ || action_count_ <= ISC(0)) return;
  ISC count = gym_->EnvironmentCount();
  for (ISC e = ISC(0); e < count; ++e) {
    gym_->Actions()[e] = SampleLegalAction(e);
  }
  gym_->StepBatch();
}

ISC RandomPolicyAgent::RunEpisode(ISC max_steps) {
  if (!gym_) return ISC(0);
  if (max_steps <= ISC(0)) max_steps = gym_->Manifest().max_episode_steps;
  if (max_steps <= ISC(0)) max_steps = ISC(1000);  // safety cap
  gym_->ResetBatch();
  ISC count = gym_->EnvironmentCount();
  ISC steps = ISC(0);
  for (; steps < max_steps; ++steps) {
    BOL running = false;
    for (ISC e = ISC(0); e < count; ++e) {
      if (gym_->Terminals()[e] < FPC(0.5f)) { running = true; break; }
    }
    if (!running) break;
    Act();
  }
  return steps;
}

}  //< namespace iGeek
#endif  //< _iGeekRandomPolicyAgentHXX
