// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekGymSlabLayoutH
#define _iGeekGymSlabLayoutH
#include <_Config.h>
#if _Seam >= _iGeekEnvironmentRolloutCompare
#include "EnvironmentManifest.h"
namespace iGeek {
using namespace ::_;

/* Byte layout of one caller-owned, 64-byte-aligned Gym slab (Draft 7 §1.1).
   Every region base offset is a multiple of 64. The dense structure-of-arrays
   buffers stay stride-1: per-environment 64-byte alignment is impossible for
   4-byte reward and 1-byte terminated regions without destroying the dense
   layout DLPack needs. Instead, a multi-thread StepBatch partitions
   environments into contiguous chunks whose boundaries are multiples of 64
   environments (64 * 1B = 64B, 64 * 4B = 256B), so every region boundary
   between threads lands on a 64-byte cache line: zero MESI false sharing, and
   every tensor stays 100% dense and stride-1. */
struct GymSlabLayout {
  ISX observation_offset;    // env_count * observation_count * sizeof(FPC)
  ISX action_offset;         // env_count * action_count * sizeof(ISC)
  ISX reward_offset;         // env_count * sizeof(FPC)
  ISX terminated_offset;     // env_count * sizeof(IUA)  (1 byte per env)
  ISX truncated_offset;      // env_count * sizeof(IUA)  (1 byte per env)
  ISX action_mask_offset;    // env_count * action_count * sizeof(FPC)
  ISX final_obs_offset;      // env_count * observation_count * sizeof(FPC)
  ISX rng_offset;            // env_count * sizeof(ISX)   (per-env PRNG state)
  ISX agent_env_id_offset;   // total_agents * sizeof(ISC)
  ISX world_state_offset;    // env_count * world_state_bytes
  ISC env_count;             // number of parallel environments
  ISC total_agents;          // env_count * agents_per_env
  ISX total_bytes;           // 64-byte aligned total
};

/* The terminated/truncated regions are one byte per environment: 64 envs make
   exactly one cache line, which is what makes the 64-env StepBatch chunking
   false-share free. These asserts fail the build if a typedef drifts. */
static_assert(sizeof(IUA) == 1, "slab flags are IUA: one byte per env");
static_assert(sizeof(BOL) == 1,
              "BOL must stay one byte, or the terminated/truncated regions "
              "stop matching the IUA-sized layout");

/* Rounds a byte count up to the next 64-byte (cache-line) multiple. */
constexpr inline ISX GymSlabAlign64(ISX bytes) {
  return (bytes + ISX(63)) & ~ISX(63);
}

/* Compile-time proof that the alignment helper is correct. */
static_assert(GymSlabAlign64(0) == 0, "GymSlabAlign64(0)");
static_assert(GymSlabAlign64(1) == 64, "GymSlabAlign64(1)");
static_assert(GymSlabAlign64(63) == 64, "GymSlabAlign64(63)");
static_assert(GymSlabAlign64(64) == 64, "GymSlabAlign64(64)");
static_assert(GymSlabAlign64(65) == 128, "GymSlabAlign64(65)");

/* Computes the slab layout from a manifest. Pure: no allocation, no side
   effects. A v1 manifest has agents_per_env == 1 and world_state_bytes == 0;
   a v2 manifest drives those from the manifest fields (added at the M1
   milestone; see Draft 7 §3). */
inline GymSlabLayout GymSlabLayoutCompute(const EnvironmentManifest& m,
                                          ISC env_count) {
  GymSlabLayout L;
  /* Manifest-driven (Draft 7 §1.1/§3): a v1 manifest has agents_per_env == 1
     and world_state_bytes == 0, so the layout is identical to before; a v2
     manifest drives both regions from its own fields. */
  const ISC agents = m.agents_per_env > 0 ? m.agents_per_env : 1;
  const ISX world_state_bytes = m.world_state_bytes > 0
                                    ? ISX(m.world_state_bytes)
                                    : ISX(0);
  const ISC obs = m.observation_count > 0 ? m.observation_count : 0;
  const ISC act = m.action_count > 0 ? m.action_count : 0;
  if (env_count < 0) env_count = 0;

  L.env_count = env_count;
  L.total_agents = env_count * agents;

  L.observation_offset = 0;
  L.action_offset = GymSlabAlign64(L.observation_offset +
      ISX(env_count) * ISX(obs) * ISX(sizeof(FPC)));
  L.reward_offset = GymSlabAlign64(L.action_offset +
      ISX(env_count) * ISX(act) * ISX(sizeof(ISC)));
  L.terminated_offset = GymSlabAlign64(L.reward_offset +
      ISX(env_count) * ISX(sizeof(FPC)));
  L.truncated_offset = GymSlabAlign64(L.terminated_offset +
      ISX(env_count) * ISX(sizeof(IUA)));
  L.action_mask_offset = GymSlabAlign64(L.truncated_offset +
      ISX(env_count) * ISX(sizeof(IUA)));
  L.final_obs_offset = GymSlabAlign64(L.action_mask_offset +
      ISX(env_count) * ISX(act) * ISX(sizeof(FPC)));
  L.rng_offset = GymSlabAlign64(L.final_obs_offset +
      ISX(env_count) * ISX(obs) * ISX(sizeof(FPC)));
  L.agent_env_id_offset = GymSlabAlign64(L.rng_offset +
      ISX(env_count) * ISX(sizeof(ISX)));
  L.world_state_offset = GymSlabAlign64(L.agent_env_id_offset +
      ISX(L.total_agents) * ISX(sizeof(ISC)));
  L.total_bytes = GymSlabAlign64(L.world_state_offset +
      ISX(env_count) * ISX(world_state_bytes));
  return L;
}

}  //< namespace iGeek
#endif
#endif  //< _iGeekGymSlabLayoutH
