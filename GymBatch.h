// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekGymBatchH
#define _iGeekGymBatchH
#include <_Config.h>
#if _Seam >= _iGeekEnvironmentRolloutCompare
#include "GymSlab.h"
#include "../ASCIICrabs/Prng.h"
namespace iGeek {
using namespace ::_;

/* The deterministic PRNG lives in ASCIICrabs (seam 19): one SplitMix64
   implementation for the base layer and the gym. PRNGState is exactly one
   ISX, matching the per-env rng slot GymSlabLayout reserves. */

/* Derives an env's initial PRNG state from (base_seed, env_index). Env k run
   alone with seed GymEnvSeed(base, k) gets exactly the stream it has as slot
   k of a batch with seed `base` — the batch-invariance guarantee. */
inline IUD GymEnvSeed(IUD base_seed, ISC env_index) {
  PRNGState s;
  PRNGSeed(&s, base_seed, IUD(env_index));
  return s.state;
}

/* World callbacks for a slab batch (C-style: no virtual dispatch, no
   allocation). A world implements these over its own context and reads `rng`
   for randomness, so determinism and batch-invariance hold by construction.
   `action_row` points at env `env`'s action slice (one ISC for a discrete
   world, action_dim FPC for a ContinuousBox world). */
struct GymBatchOps {
  void (*reset)(void* ctx, ISC env, PRNGState* rng, FPC* obs);
  void (*step)(void* ctx, ISC env, PRNGState* rng, const void* action_row,
               FPC* obs, FPC* reward, BOL* terminal, BOL* truncated);
};

/* Slab-backed vectorized batch: one caller-owned buffer, zero allocation
   after Init. A finished env is auto-reset in place; the terminal
   observation is captured in FinalObservations(), and Terminated() /
   Truncated() flag the step that ended. The caller reads the flags after
   StepAll() and the fresh observation from Observations().

   Usage:
     EnvironmentManifest m; ...;
     alignas(64) IUW buf[GYM_SLAB_BYTES];
     GymBatch batch;
     batch.Init(m, N, seed, buf, sizeof(buf), {Reset, Step}, &world);
     batch.ResetAll();
     while (...) { batch.StepAll(); read batch.Slab().Rewards()/Terminated(); } */
class GymBatch {
 public:
  GymBatch()
      : slab_(), ops_(), ctx_(_NilP), seed_(IUD(0)), env_count_(0),
        obs_len_(0), act_dim_(0), act_is_fpc_(false), auto_reset_(true),
        bound_(false) {}

  /* Binds a caller buffer and resets every env. Returns false if the ops are
     missing or the buffer fails GymSlabBind (null / misaligned / too small). */
  BOL Init(const EnvironmentManifest& m, ISC env_count, IUD seed,
           void* backing, ISX backing_bytes, GymBatchOps ops, void* ctx) {
    if (!ops.reset || !ops.step) return false;
    if (!GymSlabBind(m, env_count, backing, backing_bytes, &slab_)) return false;
    ops_ = ops;
    ctx_ = ctx;
    seed_ = seed;
    env_count_ = env_count;
    obs_len_ = m.observation_count > 0 ? m.observation_count : 0;
    act_is_fpc_ = (m.action_space_kind == ManifestActionContinuousBox);
    act_dim_ = act_is_fpc_ ? (m.action_dim > 0 ? m.action_dim : 0) : ISC(1);
    /* Zero the dense slab so flags, masks and world state start clean. */
    IUC* words = _::TRef<IUC>(slab_.backing);
    const ISX n = slab_.layout.total_bytes / ISX(sizeof(IUC));
    for (ISX i = 0; i < n; ++i) words[i] = IUC(0);
    bound_ = true;
    ResetAll();
    return true;
  }

  /* Resets every env to a fresh episode. Seeds each env's PRNG from
     (seed_, env_index), so a reset is reproducible and batch-invariant. */
  void ResetAll() {
    if (!bound_) return;
    FPC* obs = slab_.Observations();
    BOL* term = slab_.Terminated();
    BOL* trunc = slab_.Truncated();
    FPC* final_obs = slab_.FinalObservations();
    PRNGState* rng = _::TRef<PRNGState>(slab_.Rng());
    for (ISC e = 0; e < env_count_; ++e) {
      PRNGSeed(&rng[e], seed_, IUD(e));
      term[e] = false;
      trunc[e] = false;
      for (ISC j = 0; j < obs_len_; ++j) final_obs[e * obs_len_ + j] = FPC(0);
      ops_.reset(ctx_, e, &rng[e], &obs[e * obs_len_]);
    }
  }

  /* Steps every env once. An env that reaches a terminal or truncation is
     captured into FinalObservations() and reset in place, so the next
     StepAll() begins a fresh episode. No allocation. */
  void StepAll() {
    if (!bound_) return;
    FPC* obs = slab_.Observations();
    BOL* term = slab_.Terminated();
    BOL* trunc = slab_.Truncated();
    FPC* rew = slab_.Rewards();
    FPC* final_obs = slab_.FinalObservations();
    PRNGState* rng = _::TRef<PRNGState>(slab_.Rng());
    for (ISC e = 0; e < env_count_; ++e) {
      BOL t = false, tr = false;
      FPC r = FPC(0);
      ops_.step(ctx_, e, &rng[e], ActionRow(e), &obs[e * obs_len_], &r,
                &t, &tr);
      rew[e] = r;
      term[e] = t;
      trunc[e] = tr;
      if (auto_reset_ && (t || tr)) {
        for (ISC j = 0; j < obs_len_; ++j)
          final_obs[e * obs_len_ + j] = obs[e * obs_len_ + j];
        ops_.reset(ctx_, e, &rng[e], &obs[e * obs_len_]);
      }
    }
  }

  ISC EnvCount() const { return env_count_; }
  const GymSlab& Slab() const { return slab_; }
  GymSlab& Slab() { return slab_; }
  void* Context() const { return ctx_; }
  IUD Seed() const { return seed_; }
  void SetAutoReset(BOL on) { auto_reset_ = on; }
  BOL Bound() const { return bound_; }

 private:
  /* env's action slice: one ISC (discrete) or action_dim FPC (continuous). */
  const void* ActionRow(ISC env) {
    if (act_is_fpc_) {
      FPC* cont = _::TRef<FPC>(&slab_.Actions()[0]);
      return _::TRef<void>(&cont[env * act_dim_]);
    }
    return _::TRef<void>(&slab_.Actions()[env]);
  }

  GymSlab slab_;
  GymBatchOps ops_;
  void* ctx_;
  IUD seed_;
  ISC env_count_;
  ISC obs_len_;
  ISC act_dim_;
  BOL act_is_fpc_;
  BOL auto_reset_;
  BOL bound_;
};

/* A bitwise snapshot of one environment after one step: its observation slice,
   reward, the two flags and the PRNG state word. Two runs are batch-invariant
   only if these sequences match word for word, so the gate compares this, not a
   rounded summary. */
struct GymEnvTrace {
  enum { ObsMax = 12, WordsMax = ObsMax + 4 };
  IUW words[WordsMax];
  ISC count;
};

/* Copies env `e`'s state into `out`. Returns false if the observation row is
   longer than GymEnvTrace::ObsMax (a manifest that wide needs a bigger
   recorder, not a silent truncation). */
inline BOL GymCaptureEnv(GymBatch& batch, ISC e, ISC obs_len,
                         GymEnvTrace* out) {
  if (!out || !batch.Bound() || e < 0 || e >= batch.EnvCount()) return false;
  GymSlab& slab = batch.Slab();
  if (obs_len < 0 || obs_len > ISC(GymEnvTrace::ObsMax)) return false;
  ISC n = 0;
  const FPC* obs = slab.Observations() + ISX(e) * ISX(obs_len);
  /* Float bits via a byte union. `IUA` is the one-byte unsigned type; `IUC` is
     four bytes, and indexing a float through it reads and shifts whole words,
     which is what made an -O0/ASan build disagree with -O2. Accessing bytes is
     always defined, so the snapshot is layout- and optimizer-independent. */
  union GymFPCBits { FPC value; IUA bytes[sizeof(FPC)]; };
  for (ISC j = 0; j < obs_len; ++j) {
    GymFPCBits v;
    v.value = obs[j];
    IUW w = IUW(0);
    for (ISC b = ISC(sizeof(FPC)) - 1; b >= 0; --b)
      w = (w << 8) | IUW(v.bytes[b]);
    out->words[n++] = w;
  }
  {
    GymFPCBits v;
    v.value = slab.Rewards()[e];
    IUW w = IUW(0);
    for (ISC b = ISC(sizeof(FPC)) - 1; b >= 0; --b)
      w = (w << 8) | IUW(v.bytes[b]);
    out->words[n++] = w;
  }
  out->words[n++] = IUW(slab.Terminated()[e] ? 1 : 0);
  out->words[n++] = IUW(slab.Truncated()[e] ? 1 : 0);
  out->words[n++] = IUW(slab.Rng()[e]);
  out->count = n;
  return true;
}

/* Word-for-word comparison. On a mismatch, `first_diff` receives the index of
   the first differing word (or -1 when identical). */
inline BOL GymTraceCompare(const GymEnvTrace& a, const GymEnvTrace& b,
                           ISC* first_diff) {
  if (first_diff) *first_diff = ISC(-1);
  if (a.count != b.count) {
    if (first_diff) *first_diff = ISC(0);
    return false;
  }
  for (ISC i = 0; i < a.count; ++i) {
    if (a.words[i] != b.words[i]) {
      if (first_diff) *first_diff = i;
      return false;
    }
  }
  return true;
}

}  //< namespace iGeek
#endif  //< _Seam >= _iGeekEnvironmentRolloutCompare
#endif  //< _iGeekGymBatchH
