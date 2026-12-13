// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekBoatWorldGymHXX
#define _iGeekBoatWorldGymHXX
#include <_Config.h>
#include "BoatGym.h"
#include "BoatWorld.hxx"
#include "../../Gym.hxx"
using namespace ::_;
#if _Seam >= _iGeekBoatWorldCore
namespace iGeek {
ABoatGym::ABoatGym(const TBoatScenario& scenario, ISC count, IUD seed)
    : Gym("boatworld"), seed_(seed) {
  env_count_ = count < 1 ? 1 : count > GymEnvMax ? GymEnvMax : count;
  observation_len_ = ABoatEnv::ObservationLength;
  action_count_ = ABoatEnv::ActionCount;
  observations_ = observation_storage_; actions_ = action_storage_;
  rewards_ = reward_storage_; terminals_ = terminal_storage_;
  action_mask_ = mask_storage_;
  for (ISC i = 0; i < env_count_; ++i) {
    boats_[i] = new ABoatEnv(scenario, seed_ + IUD(i) * 0x9E37u);
    envs_[i] = boats_[i];   //< the boats ARE the Environments.
  }
  ResetBatch();
}
ABoatGym::~ABoatGym() {
  for (ISC i = 0; i < env_count_; ++i) delete boats_[i];
}
void ABoatGym::CopyObservation(ISC i) {
  for (ISC j = 0; j < observation_len_; ++j)
    observations_[i * observation_len_ + j] = boats_[i]->Observation()[j];
  for (ISC a = 0; a < action_count_; ++a)
    action_mask_[i * action_count_ + a] = !boats_[i]->Done() ||
        a == BoatIdle * 3 + 1 ? 1 : 0;
}
void ABoatGym::ResetBatch() {
  for (ISC i = 0; i < env_count_; ++i) {
    episodes_[i] = 0;
    last_status_[i] = BoatRunning;
    boats_[i]->ResetSeed(seed_ + IUD(i) * 0x9E37u);
    actions_[i] = BoatIdle * 3 + 1;
    rewards_[i] = 0;
    terminals_[i] = boats_[i]->Done() ? 1 : 0;
    CopyObservation(i);
  }
}
void ABoatGym::StepBatch() {
  for (ISC i = 0; i < env_count_; ++i) {
    rewards_[i] = boats_[i]->Step(actions_[i]);
    terminals_[i] = boats_[i]->Done() ? 1 : 0;
    last_status_[i] = boats_[i]->Status();
    if (boats_[i]->Done()) {
      ++episodes_[i];
      boats_[i]->ResetSeed(seed_ + IUD(i) * 0x9E37u +
                           episodes_[i] * 0x10001u);
    }
    CopyObservation(i);
  }
}
}  //< namespace iGeek
#endif
#endif
