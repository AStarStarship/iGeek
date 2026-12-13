// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekBoatWorldGymH
#define _iGeekBoatWorldGymH
#include "BoatWorld.h"
#include "../../Gym.h"
#if _Seam >= _iGeekBoatWorldCore
namespace iGeek {
/** Native iGeek Gym over 1..GymEnvMax independent boat episodes. Agents write
 *  the 9-way discrete actions; StepControl on the env exposes raw actuators.
 *  Terminal rewards/flags survive the immediate seeded auto-reset; the returned
 *  observation is the next episode's initial observation, as PPO expects. */
class ABoatGym : public Gym
{
 public:
  ABoatGym(const TBoatScenario& scenario, ISC count = 4, IUD seed = 1);
  ~ABoatGym() override;
  ABoatGym(ABoatGym&) = delete;
  ABoatGym& operator=(ABoatGym&) = delete;
  void ResetBatch() override;
  void StepBatch() override;
  /** @pre i in [0,EnvironmentCount()). */
  ABoatEnv& Boat(ISC i) { return *boats_[i]; }
  ISC LastStatus(ISC i) {
    return i >= 0 && i < env_count_ ? last_status_[i] : BoatInvalid;
  }
 private:
  ABoatEnv* boats_[GymEnvMax] = {};
  FPC observation_storage_[GymEnvMax * ABoatEnv::ObservationLength] = {};
  FPC reward_storage_[GymEnvMax] = {}, terminal_storage_[GymEnvMax] = {};
  FPC mask_storage_[GymEnvMax * ABoatEnv::ActionCount] = {};
  ISC action_storage_[GymEnvMax] = {}, last_status_[GymEnvMax] = {};
  IUD episodes_[GymEnvMax] = {}, seed_ = 1;
  void CopyObservation(ISC i);
};
}  //< namespace iGeek
#endif
#endif
