// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekGymSlabH
#define _iGeekGymSlabH
#include <_Config.h>
#if _Seam >= _iGeekEnvironmentRolloutCompare
#include "GymSlabLayout.h"
namespace iGeek {
using namespace ::_;

/* A caller-owned, 64-byte-aligned slab carved into typed regions by
   GymSlabLayoutCompute (Draft 7 §1.2/§3). The slab owns no memory: it is a
   set of non-owning views into `backing`, which the caller keeps alive for
   the slab's lifetime. Every region is dense and stride-1, so it can be
   handed to DLPack without a copy. Multi-thread StepBatch partitions
   environments into 64-env chunks (see GymSlabLayout) so the region
   boundaries land on cache lines and never false-share.

   The layout is fully manifest-driven: a v1 manifest gives one agent per env
   and zero world state; a v2 manifest drives agents_per_env and
   world_state_bytes from its own fields. */
struct GymSlab {
  GymSlabLayout layout;
  void* backing;        //< Caller-owned, 64-byte aligned, >= layout.total_bytes.
  ISX backing_bytes;

  FPC* Observations() {
    return _::TRef<FPC>(backing, ISX(layout.observation_offset));
  }
  ISC* Actions() {
    return _::TRef<ISC>(backing, ISX(layout.action_offset));
  }
  FPC* Rewards() {
    return _::TRef<FPC>(backing, ISX(layout.reward_offset));
  }
  BOL* Terminated() {
    return _::TRef<BOL>(backing, ISX(layout.terminated_offset));
  }
  BOL* Truncated() {
    return _::TRef<BOL>(backing, ISX(layout.truncated_offset));
  }
  FPC* ActionMask() {
    return _::TRef<FPC>(backing, ISX(layout.action_mask_offset));
  }
  FPC* FinalObservations() {
    return _::TRef<FPC>(backing, ISX(layout.final_obs_offset));
  }
  IUD* Rng() {
    return _::TRef<IUD>(backing, ISX(layout.rng_offset));
  }
  ISC* AgentEnvId() {
    return _::TRef<ISC>(backing, ISX(layout.agent_env_id_offset));
  }
  void* WorldState() {
    return _::TRef<void>(backing, ISX(layout.world_state_offset));
  }
};

/* Binds a caller-owned buffer to a manifest. No allocation. Returns false
   (and leaves *out unspecified) unless the buffer is non-null, 64-byte
   aligned, and at least GymSlabBytes(m, env_count) long.
   @param m             The manifest describing the batch.
   @param env_count     Number of parallel environments.
   @param backing       Caller-owned buffer, 64-byte aligned.
   @param backing_bytes Length of `backing` in bytes.
   @param out           Receives the bound slab.
   @return              True on success. */
inline BOL GymSlabBind(const EnvironmentManifest& m, ISC env_count,
                       void* backing, ISX backing_bytes, GymSlab* out) {
  if (!out || !backing || env_count < 0) return false;
  if ((IUW(backing) & IUW(63)) != IUW(0)) return false;
  const GymSlabLayout L = GymSlabLayoutCompute(m, env_count);
  if (backing_bytes < L.total_bytes) return false;
  out->layout = L;
  out->backing = backing;
  out->backing_bytes = backing_bytes;
  return true;
}

/* The number of bytes a bindable slab needs for this manifest/env count. */
inline ISX GymSlabBytes(const EnvironmentManifest& m, ISC env_count) {
  return GymSlabLayoutCompute(m, env_count).total_bytes;
}

}  //< namespace iGeek
#endif  //< _Seam >= _iGeekEnvironmentRolloutCompare
#endif  //< _iGeekGymSlabH
