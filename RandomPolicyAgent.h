// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekRandomPolicyAgentH
#define _iGeekRandomPolicyAgentH
#include "Gym.h"
namespace iGeek {

/* RandomPolicyAgent — the minimal working example of the iGeek agent API.

   It drives a vectorized Gym by sampling one action uniformly at random from
   the LEGAL actions (the Gym's ActionMask) at every batch step. This is the
   canonical "hello world" for writing an agent against iGeek: it spells out
   the exact loop every policy must satisfy

     gym.ResetBatch();
     while (!done) {
       read  gym.Observations()  / gym.ActionMask()
       write gym.Actions()[env]  = chosen action (one per env)
       gym.StepBatch();
       read  gym.Rewards()  / gym.Terminals()
     }

   Deterministic per seed via a self-contained 64-bit LCG (no <random> — iGeek
   agents are stdlib-free). The Gym is borrowed, not owned: it must outlive the
   agent.

   This is a BASELINE (inference-only) agent, NOT a trainable Policy. To plug a
   trainable net into the PPO loop, implement the Policy interface instead
   (Policy.h) — TLinearPolicy (LinearPolicy.hxx) is the working reference. */
class RandomPolicyAgent {
 public:
  /* @param gym   The Gym (batch of envs) to drive. Not owned.
     @param seed  LCG seed; two agents with the same seed replay the same
                  action sequence. 0 means the default seed (42). */
  explicit RandomPolicyAgent(Gym* gym, IUD seed = IUD(42));

  /* One batch step: sample a random legal action per env, write it into
     Actions(), then StepBatch(). */
  void Act();

  /* Reset the batch, then Act() until every env is terminal or max_steps is
     reached. max_steps <= 0 means the Gym's manifest max_episode_steps (with a
     hard safety cap if that is unset).
     @return  The number of steps taken. */
  ISC RunEpisode(ISC max_steps = ISC(0));

  /* The Gym this agent drives. */
  Gym* GymPtr() { return gym_; }

 private:
  Gym* gym_;
  ISC action_count_;
  IUD rng_state_;
  IUD Next();
  ISC SampleLegalAction(ISC env);
};

}  //< namespace iGeek
#endif  //< _iGeekRandomPolicyAgentH
