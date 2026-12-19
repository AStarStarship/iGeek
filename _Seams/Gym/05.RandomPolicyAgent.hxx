// Copyright AStarship <https://astarship.net>.
#if _Seam >= _iGeekEnvironmentRelease
#include "../../EnvironmentManifest.hxx"
#include "../../RandomPolicyAgent.hxx"
#include "../../GymSlab.h"
#include "../../GymBatch.h"
namespace iGeekGymTest {
using namespace ::_;
using namespace iGeek;

/* A minimal self-contained Gym for the agent example: two parallel counting
   envs with a partial action mask (only the odd actions 1 and 3 are legal) and
   a fixed episode length. This is the smallest concrete Gym that exercises the
   full batch API a RandomPolicyAgent drives. */
class CountingGym : public iGeek::Gym {
 public:
  enum { EnvCount = 2, ActionCount = 4, MaxSteps = 8 };
  CountingGym() {
    env_count_ = EnvCount;
    action_count_ = ActionCount;
    observation_len_ = 1;
    steps_ = 0;
    EnvironmentManifestInit(&manifest_);
    manifest_.observation_count = observation_len_;
    manifest_.action_count = action_count_;
    manifest_.max_episode_steps = MaxSteps;
    for (ISC e = 0; e < EnvCount; ++e) {
      for (ISC a = 0; a < ActionCount; ++a) {
        mask_[e * ActionCount + a] = (a % 2 == 1) ? FPC(1.0f) : FPC(0.0f);
      }
    }
    observations_ = obs_;
    actions_ = act_;
    rewards_ = rew_;
    terminals_ = term_;
    action_mask_ = mask_;
  }
  void StepBatch() override {
    ++steps_;
    for (ISC e = 0; e < EnvCount; ++e) {
      obs_[e] = FPC(steps_);
      rew_[e] = FPC(1.0f);
      term_[e] = (steps_ >= MaxSteps) ? FPC(1.0f) : FPC(0.0f);
    }
  }
  void ResetBatch() override {
    steps_ = 0;
    for (ISC e = 0; e < EnvCount; ++e) {
      obs_[e] = FPC(0.0f);
      rew_[e] = FPC(0.0f);
      term_[e] = FPC(0.0f);
    }
  }

 private:
  ISC steps_;
  FPC obs_[EnvCount];
  ISC act_[EnvCount];
  FPC rew_[EnvCount];
  FPC term_[EnvCount];
  FPC mask_[EnvCount * ActionCount];
};

ISC ra_pass = 0;
ISC ra_fail = 0;

inline void RACheck(BOL ok, const CHA* what) {
  if (::_::Test(ok)) {
    ++ra_pass;
    ::_::RefOut() << "PASS " << what << '\n';
  } else {
    ++ra_fail;
    ::_::RefOut() << "FAIL " << what << '\n';
  }
}

/* Noise world: every step consumes the per-env PRNG, so a batch-invariance
   failure cannot hide behind a deterministic step function. obs[0] is a random
   draw, reward is another draw, and every 7th step truncates. */
void NoiseSlabReset(void* ctx, ISC env, PRNGState* rng, FPC* obs) {
  (void)ctx; (void)env;
  obs[0] = FPC(PRNGNext(rng) & IUD(255)) / FPC(256);
}
void NoiseSlabStep(void* ctx, ISC env, PRNGState* rng, const void* action_row,
                   FPC* obs, FPC* reward, BOL* terminal, BOL* truncated) {
  (void)ctx; (void)env; (void)action_row;
  const IUW draw = PRNGNext(rng);
  obs[0] = FPC(draw & IUD(255)) / FPC(256);
  *reward = FPC((draw >> 8) & IUD(1023)) / FPC(1024);
  *terminal = false;
  *truncated = ((draw >> 18) % IUD(7)) == IUD(0);
}

/* Toy slab world for GymBatch: obs[0] is a step counter; action 0 advances,
   action 1 is an absorbing terminal; MaxSteps is the truncation limit. */
struct ToySlabWorld {
  enum { ObsLen = 1, ActionCount = 2, MaxSteps = 5, EnvCount = 1024 };
};
void ToySlabReset(void* ctx, ISC env, PRNGState* rng, FPC* obs) {
  (void)ctx; (void)env;
  obs[0] = FPC(PRNGNext(rng) & IUD(1));
}
void ToySlabStep(void* ctx, ISC env, PRNGState* rng, const void* action_row,
                 FPC* obs, FPC* reward, BOL* terminal, BOL* truncated) {
  (void)ctx; (void)env; (void)rng;
  const ISC a = ISC(*_::TRef<const ISC>(action_row));
  const ISC next = ISC(obs[0]) + 1;
  *reward = FPC(1);
  *terminal = (a == 1);
  *truncated = false;
  obs[0] = FPC(next);
  if (!*terminal && next >= ISC(ToySlabWorld::MaxSteps)) *truncated = true;
}

inline const CHA* RandomPolicy(const CHA* args) {
  _ATestBegin;
  ::_::RefOut() << Headingf("Testing RandomPolicyAgent (the agent API example)...");

  /* Drive a full episode manually, recording the action trace, so we can check
     the mask contract and determinism. */
  CountingGym gym;
  RandomPolicyAgent agent(&gym, IUD(7));
  ISC trace_a[CountingGym::MaxSteps * CountingGym::EnvCount];
  ISC trace_b[CountingGym::MaxSteps * CountingGym::EnvCount];
  ISC steps = 0;
  BOL done = false;

  gym.ResetBatch();
  while (!done && steps < CountingGym::MaxSteps) {
    agent.Act();
    for (ISC e = 0; e < CountingGym::EnvCount; ++e) {
      trace_a[steps * CountingGym::EnvCount + e] = gym.Actions()[e];
    }
    ++steps;
    done = true;
    for (ISC e = 0; e < CountingGym::EnvCount; ++e) {
      if (gym.Terminals()[e] < FPC(0.5f)) done = false;
    }
  }
  RACheck(steps == CountingGym::MaxSteps, "episode runs exactly MaxSteps");

  /* Every chosen action must be legal (odd: 1 or 3). */
  BOL all_legal = true;
  for (ISC i = 0; i < steps * CountingGym::EnvCount; ++i) {
    if (trace_a[i] != 1 && trace_a[i] != 3) all_legal = false;
  }
  RACheck(all_legal, "agent only picks legal (masked-in) actions");

  /* Both legal actions are reachable (the policy is not degenerate). */
  BOL saw_1 = false, saw_3 = false;
  for (ISC i = 0; i < steps * CountingGym::EnvCount; ++i) {
    if (trace_a[i] == 1) saw_1 = true;
    if (trace_a[i] == 3) saw_3 = true;
  }
  RACheck(saw_1 && saw_3, "random policy explores both legal actions");

  /* Determinism: a second agent with the same seed replays the same trace. */
  CountingGym gym2;
  RandomPolicyAgent agent2(&gym2, IUD(7));
  ISC steps2 = 0;
  gym2.ResetBatch();
  done = false;
  while (!done && steps2 < CountingGym::MaxSteps) {
    agent2.Act();
    for (ISC e = 0; e < CountingGym::EnvCount; ++e) {
      trace_b[steps2 * CountingGym::EnvCount + e] = gym2.Actions()[e];
    }
    ++steps2;
    done = true;
    for (ISC e = 0; e < CountingGym::EnvCount; ++e) {
      if (gym2.Terminals()[e] < FPC(0.5f)) done = false;
    }
  }
  BOL same = (steps2 == steps);
  for (ISC i = 0; same && i < steps * CountingGym::EnvCount; ++i) {
    if (trace_a[i] != trace_b[i]) same = false;
  }
  RACheck(same, "same seed replays the identical action trace");

  /* RunEpisode wraps the reset+loop; it returns the step count. */
  CountingGym gym3;
  RandomPolicyAgent agent3(&gym3, IUD(7));
  ISC n = agent3.RunEpisode();
  RACheck(n == CountingGym::MaxSteps, "RunEpisode drives a full episode");
  RACheck(gym3.Terminals()[0] >= FPC(0.5f) && gym3.Terminals()[1] >= FPC(0.5f),
          "RunEpisode ends with all envs terminal");

  /* --- Caller-owned, manifest-driven slab (Draft 7 §1.2/§3). ---------
     A 1024-env ContinuousBox batch is carved out of one caller buffer with
     zero allocation; every region is 64-byte aligned and lies inside it. */
  {
    EnvironmentManifest sm;
    EnvironmentManifestInit(&sm);
    sm.observation_count = ISC(4);
    sm.action_count = ISC(1);
    sm.max_episode_steps = ISC(200);
    sm.environment_count_max = ISC(1024);
    sm.manifest_version = ISC(2);
    sm.action_space_kind = ManifestActionContinuousBox;
    sm.action_dim = ISC(1);
    sm.agents_per_env = ISC(2);
    sm.world_state_bytes = ISC(64);
    const ISC N = ISC(1024);
    const ISX bytes = GymSlabBytes(sm, N);
    alignas(64) static IUW buf[(128 * 1024) / sizeof(IUW) + 1];
    RACheck(bytes > ISX(0) && bytes <= ISX(sizeof(buf)),
            "slab: 1024-env ContinuousBox bytes fit the caller buffer");

    GymSlab slab;
    RACheck(GymSlabBind(sm, N, buf, ISX(sizeof(buf)), &slab),
            "slab: bind 1024 envs to the caller buffer");
    RACheck(slab.layout.env_count == N && slab.layout.total_agents == ISC(2048),
            "slab: 1024 envs x 2 agents = 2048");

    const IUW base = IUW(buf);
    RACheck(IUW(slab.Observations()) >= base &&
                IUW(slab.WorldState()) < base + IUW(bytes),
            "slab: all views lie inside the slab");
    RACheck((IUW(slab.Observations()) & IUW(63)) == IUW(0) &&
                (IUW(slab.Actions()) & IUW(63)) == IUW(0) &&
                (IUW(slab.WorldState()) & IUW(63)) == IUW(0),
            "slab: view pointers 64-byte aligned");
    RACheck(slab.Observations() != slab.FinalObservations() &&
                slab.Terminated() != slab.Truncated(),
            "slab: terminated/final_obs are distinct regions");

    /* Misaligned and undersized buffers are rejected. */
    GymSlab bad;
    RACheck(!GymSlabBind(sm, N, _::TRef<void>(ISW(base + IUW(1))),
                         ISX(sizeof(buf)), &bad),
            "slab: misaligned buffer rejected");
    RACheck(!GymSlabBind(sm, N, buf, bytes - ISX(1), &bad),
            "slab: undersized buffer rejected");
  }

  /* --- Slab-driven batch engine: auto-reset, terminal vs truncation. --- */
  {
    EnvironmentManifest em;
    EnvironmentManifestInit(&em);
    em.observation_count = ISC(1);
    em.action_count = ISC(2);
    em.max_episode_steps = ISC(ToySlabWorld::MaxSteps);
    em.environment_count_max = ISC(ToySlabWorld::EnvCount);
    em.manifest_version = ISC(2);
    em.action_space_kind = ManifestActionDiscrete;
    const ISC N = ISC(ToySlabWorld::EnvCount);
    const ISX bytes = GymSlabBytes(em, N);
    alignas(64) static IUW ebuf[(160 * 1024) / sizeof(IUW) + 1];
    RACheck(bytes <= ISX(sizeof(ebuf)), "engine: 1024-env slab fits buffer");

    GymBatch batch;
    GymBatchOps ops;
    ops.reset = ToySlabReset;
    ops.step = ToySlabStep;
    RACheck(batch.Init(em, N, IUD(1234), ebuf, ISX(sizeof(ebuf)), ops, _NilP),
            "engine: Init binds 1024 envs");
    RACheck(batch.Bound() && batch.EnvCount() == N, "engine: bound, count 1024");
    RACheck(GymEnvSeed(IUD(1234), 0) != GymEnvSeed(IUD(1234), 1),
            "engine: per-env seeds differ");

    ISC* acts = batch.Slab().Actions();
    for (ISC e = 0; e < N; ++e) acts[e] = ISC(0);
    BOL saw_trunc = false, saw_final = false, saw_reset = false;
    for (ISC s = 0; s < 8; ++s) {
      batch.StepAll();
      if (batch.Slab().Truncated()[0]) saw_trunc = true;
      if (batch.Slab().Truncated()[0] &&
          batch.Slab().FinalObservations()[0] >= FPC(5)) saw_final = true;
      if (batch.Slab().Truncated()[0] &&
          batch.Slab().Observations()[0] <= FPC(1)) saw_reset = true;
    }
    RACheck(saw_trunc, "engine: time limit sets Truncated");
    RACheck(saw_final, "engine: FinalObservations keeps terminal obs");
    RACheck(saw_reset, "engine: env auto-reset to a fresh episode");

    batch.ResetAll();
    for (ISC e = 0; e < N; ++e) acts[e] = ISC(1);
    batch.StepAll();
    RACheck(batch.Slab().Terminated()[0] && !batch.Slab().Truncated()[0],
            "engine: absorbing terminal sets Terminated only");
    RACheck(batch.Slab().FinalObservations()[0] >= FPC(1),
            "engine: terminal obs captured");

    /* Batch-invariance: env 0 alone (seed GymEnvSeed(base,0)) == slot 0. */
    EnvironmentManifest em1 = em;
    em1.environment_count_max = ISC(1);
    const ISX bytes1 = GymSlabBytes(em1, ISC(1));
    alignas(64) static IUW b1[4096];
    GymBatch solo, wide;
    RACheck(bytes1 <= ISX(sizeof(b1)) &&
                solo.Init(em1, ISC(1), GymEnvSeed(IUD(1234), 0), b1,
                          ISX(sizeof(b1)), ops, _NilP),
            "engine: solo Init binds env 0");
    RACheck(wide.Init(em, N, IUD(1234), ebuf, ISX(sizeof(ebuf)), ops, _NilP),
            "engine: wide Init rebinds");
    FPC solo_trace[8], wide_trace[8];
    for (ISC s = 0; s < 8; ++s) {
      solo.Slab().Actions()[0] = ISC(0);
      solo.StepAll();
      solo_trace[s] = solo.Slab().Observations()[0];
      for (ISC e = 0; e < N; ++e) wide.Slab().Actions()[e] = ISC(0);
      wide.StepAll();
      wide_trace[s] = wide.Slab().Observations()[0];
    }
    BOL same = true;
    for (ISC s = 0; s < 8; ++s)
      if (solo_trace[s] != wide_trace[s]) same = false;
    RACheck(same, "engine: env 0 alone == env 0 in a 1024 batch");

    /* --- Batch-invariance gate ------------------------------------------
       Word-for-word comparison of an environment's whole observable state
       (observation, reward, both flags, PRNG word) over 200 steps, for slot 0,
       both sides of the 64-env chunk boundary, and the last slot. A PRNG-
       consuming world is used so the comparison actually exercises the
       per-environment stream. Two falsification probes follow: a single
       flipped bit and a single re-seeded world must both make it fail. */
    {
      const IUD kSeed = IUD(4242);
      const ISC kSteps = 200;
      const ISC kSolos = 3;
      const ISC kSlots[kSolos] = {ISC(0), ISC(64), ISC(N - 1)};
      GymBatchOps nops;
      nops.reset = NoiseSlabReset;
      nops.step = NoiseSlabStep;
      EnvironmentManifest nm = em;
      nm.observation_count = ISC(1);
      const ISX nbytes = GymSlabBytes(nm, N);
      alignas(64) static IUW nb[(160 * 1024) / sizeof(IUW) + 1];
      RACheck(nbytes <= ISX(sizeof(nb)), "invariance: noise slab fits buffer");

      GymBatch nbatch;
      RACheck(nbatch.Init(nm, N, kSeed, nb, ISX(sizeof(nb)), nops, _NilP),
              "invariance: wide noise batch binds 1024 envs");

      static GymEnvTrace solo_tr[kSolos][kSteps];
      static GymEnvTrace wide_tr[kSolos][kSteps];
      static GymEnvTrace corrupt[kSolos][kSteps];
      BOL captured = true;

      for (ISC s = 0; s < kSteps; ++s) {
        nbatch.StepAll();
        for (ISC k = 0; k < kSolos; ++k)
          if (!GymCaptureEnv(nbatch, kSlots[k], ISC(1), &wide_tr[k][s]))
            captured = false;
      }
      for (ISC k = 0; k < kSolos; ++k) {
        EnvironmentManifest one = nm;
        one.environment_count_max = ISC(1);
        alignas(64) static IUW obuf[8192];
        GymBatch solo_b;
        if (!solo_b.Init(one, ISC(1), GymEnvSeed(kSeed, kSlots[k]), obuf,
                         ISX(sizeof(obuf)), nops, _NilP)) {
          captured = false;
          continue;
        }
        for (ISC s = 0; s < kSteps; ++s) {
          solo_b.StepAll();
          if (!GymCaptureEnv(solo_b, ISC(0), ISC(1), &solo_tr[k][s]))
            captured = false;
        }
      }
      RACheck(captured, "invariance: trajectories captured");

      BOL all_same = true;
      for (ISC k = 0; k < kSolos; ++k)
        for (ISC s = 0; s < kSteps; ++s) {
          ISC diff = ISC(-1);
          if (!GymTraceCompare(solo_tr[k][s], wide_tr[k][s], &diff)) {
            if (all_same && rc_fail == 0)
              ::_::RefOut() << "  invariance diag: slot=" << kSlots[k]
                            << " step=" << s << " word=" << diff
                            << " solo=" << solo_tr[k][s].words[diff]
                            << " wide=" << wide_tr[k][s].words[diff] << '\n';
            all_same = false;
          }
        }
      RACheck(all_same,
              "invariance: solo == batch (obs, reward, flags, rng) at 0/64/1023");

      /* Falsification probe 1: one flipped bit must be caught. */
      for (ISC k = 0; k < kSolos; ++k)
        for (ISC s = 0; s < kSteps; ++s) corrupt[k][s] = wide_tr[k][s];
      corrupt[1][kSteps / 2].words[0] ^= IUW(1);
      ISC diff_at = ISC(-1);
      RACheck(!GymTraceCompare(solo_tr[1][kSteps / 2],
                               corrupt[1][kSteps / 2], &diff_at) &&
                  diff_at == ISC(0),
              "invariance: one flipped bit fails the gate");

      /* Falsification probe 2: dropping one world's seed must be caught. */
      GymBatch dropped;
      alignas(64) static IUW dbuf[(160 * 1024) / sizeof(IUW) + 1];
      RACheck(dropped.Init(nm, N, kSeed, dbuf, ISX(sizeof(dbuf)), nops, _NilP),
              "invariance: dropped-seed batch binds");
      /* Re-seed slot 64 only: the world that "did not join" the batch. */
      PRNGState rs;
      PRNGSeed(&rs, kSeed ^ IUD(1), IUD(kSlots[1]));
      dropped.Slab().Rng()[kSlots[1]] = rs.state;
      BOL dropped_caught = false;
      for (ISC s = 0; s < kSteps && !dropped_caught; ++s) {
        dropped.StepAll();
        GymEnvTrace dtr;
        if (!GymCaptureEnv(dropped, kSlots[1], ISC(1), &dtr)) continue;
        if (!GymTraceCompare(solo_tr[1][s], dtr, _NilP)) dropped_caught = true;
      }
      RACheck(dropped_caught,
              "invariance: one re-seeded world fails the gate");

      /* The PRNG identity invariant the whole gate rests on. */
      PRNGState id;
      PRNGSeed(&id, IUD(99), IUD(0));
      RACheck(id.state == IUD(99), "invariance: PRNGSeed(s, base, 0) == base");
    }
  }

  ::_::RefOut() << "ra_pass=" << ra_pass << " ra_fail=" << ra_fail << '\n';
  return ra_fail ? "_GymRandomPolicyFail: " : _NilP;
}

}  //< namespace iGeekGymTest
#endif
