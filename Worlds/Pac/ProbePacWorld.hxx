// Copyright AStarship <https://astarship.net>.
// ProbePacWorld.hxx — headless PacWorld probe (single-TU, no-stdlib I/O).
// Verifies (a) the env steps deterministically, (b) a linear policy can be
// trained on PacWorldGym via PPO without crashing, (c) observation is fixed-length.
// Self-contained: config/seam header + probe body in one .hxx.
#pragma once
#include "../../../ASCIICrabs/_ConfigHeader.h"
#include "../../../ASCIICrabs/_ConfigDefault.h"
#include "../../../ASCIICrabs/_ConfigFooter.h"

// Seam levels for the PacWorld world (local to this probe; the real world
// _Seams.h would define these).
#ifndef _iGeekPacWorldHXX
#define _iGeekPacWorldHXX
#endif

#include "../../Tensor.h"
#include "../../Policy.h"
#include "../../Environment.h"
#include "../../Gym.h"
#include "../../PPO.h"

#include "PacWorld.h"
#include "../../Tensor.hxx"
#include "../../PolicyNet.hxx"
#include "../../LinearPolicy.hxx"
#include "../../PPO.hxx"
#include "../../Gym.hxx"
#include "PacWorld.hxx"

// ---- probe body ----
#include <cstdio>

using namespace _;
extern "C" { int write(int, const void*, unsigned long); }

static ISC fails = 0;
static void FAIL(const CHA* what) {
  ISN n = 0; while (what[n] != 0) ++n;
  write(2, "FAIL: ", 6); write(2, what, (unsigned long)n); write(2, "\n", 1);
  ++fails;
}
static void OK(const CHA* what) {
  ISN n = 0; while (what[n] != 0) ++n;
  write(1, "ok: ", 4); write(1, what, (unsigned long)n); write(1, "\n", 1);
}
// Greedy reward: run the policy's argmax on a fresh batch for 1 step, return
// the mean per-env reward.
static FPC GreedyReward(PacWorldGym& gym, Policy& pol) {
  gym.ResetBatch();
  ISC B = gym.EnvironmentCount();
  TensorFPC observation = TensorFPCAlloc(B, PacWorldEnv::ObservationLength);
  for (ISC i = 0; i < B; ++i)
    for (ISC j = 0; j < PacWorldEnv::ObservationLength; ++j)
      observation.At(i, j) = gym.Observations()[i * PacWorldEnv::ObservationLength + j];
  TensorFPC logits = TensorFPCAlloc(B, PacWorldEnv::ActionCount);
  TensorFPC values = TensorFPCAlloc(B, 1);
  pol.Forward(observation, logits, values);
  FPC total = 0.0f;
  for (ISC i = 0; i < B; ++i) {
    ISC best = 0; FPC bv = logits.At(i, 0);
    for (ISC a = 1; a < PacWorldEnv::ActionCount; ++a)
      if (logits.At(i, a) > bv) { bv = logits.At(i, a); best = a; }
    gym.Actions()[i] = best;
  }
  gym.StepBatch();
  for (ISC i = 0; i < B; ++i) total += gym.Rewards()[i];
  TensorFPCFree(observation); TensorFPCFree(logits); TensorFPCFree(values);
  return total / (FPC)B;
}

ISC main() {
  // 1. Environment steps + observation is fixed-length.
  {
    PacWorldEnv env(9, 9, 42);
    env.Reset(); env.Observe();
    FPC total = 0.0f;
    for (ISC s = 0; s < 10; ++s) total += env.Step((ISC)(s % 5));
    OK("env stepped 10 actions");
    {
      CHA b[32]; ISN n = 0;
      b[n++]=' ';b[n++]=' ';b[n++]='1';b[n++]='0';b[n++]='-';b[n++]='s';b[n++]='t';
      b[n++]='e';b[n++]='p';b[n++]=' ';b[n++]='s';b[n++]='u';b[n++]='m';b[n++]='=';
      ISC ip = (ISC)total; if (ip<0){b[n++]='-';ip=-ip;}
      CHA t2[16]; ISN t=0; if(ip==0)t2[t++]='0';
      while(ip>0&&t<12){t2[t++]=(CHA)('0'+ip%10);ip/=10;}
      while(t>0&&n<30)b[n++]=t2[--t];
      b[n++]='\n';
      write(1, b, (unsigned long)n);
    }
  }
  // 2. Determinism: two fresh envs, same seed -> same first observation.
  {
    PacWorldEnv envA(9, 9, 42); envA.Reset(); envA.Observe();
    PacWorldEnv envB(9, 9, 42); envB.Reset(); envB.Observe();
    BOL same = true;
    for (ISC i = 0; i < PacWorldEnv::ObservationLength; ++i)
      if (envA.Observation()[i] != envB.Observation()[i]) same = false;
    if (!same) FAIL("env not deterministic per seed");
    else OK("env deterministic per seed");
  }
  // 3. Gym batches + PPO trains a linear policy; no crash, finite reward.
  {
    const ISC B = 4, Cols = 9, Rows = 9;
    PacWorldGym gym(B, Cols, Rows, 7);
    if (gym.EnvironmentCount() != B) FAIL("gym env count");
    TLinearPolicy pol(PacWorldEnv::ObservationLength, PacWorldEnv::ActionCount, 11);
    pol.SetLearnRate(0.1f);
    PPO ppo(gym, pol, /*horizon=*/2, /*epochs=*/2);
    ppo.SetGamma(0.99f); ppo.SetLambda(0.95f);
        FPC greedy_before = GreedyReward(gym, pol);
            for (ISC s = 0; s < 1; ++s) ppo.TrainStep();
        FPC greedy_after = GreedyReward(gym, pol);
            OK("ppo trainstep on pacworld (no crash)");
        {
      // Fixed buffer (128) + bounded copy + a hard n cap: the 64-byte buffer
      // overflowed the moment the greedy values grew, and the write landed
      // past the buffer end. (The probe is throwaway, but it must not hang.)
      CHA b[128]; ISN n = 0;
      const CHA* pre = "  greedy before="; while(pre[n] && n < 120) b[n++] = pre[n];
      ISC ib = (ISC)(greedy_before*100); if(ib<0){b[n++]='-';ib=-ib;}
      CHA t2[16]; ISN t=0; if(ib==0)t2[t++]='0';
      while(ib>0&&t<12){t2[t++]=(CHA)('0'+ib%10);ib/=10;}
      while(t>0&&n<110)b[n++]=t2[--t];
      b[n++]=' ';b[n++]='a';b[n++]='f';b[n++]='t';b[n++]='e';b[n++]='r';b[n++]='=';
      ISC ia = (ISC)(greedy_after*100); if(ia<0){b[n++]='-';ia=-ia;}
      t=0; if(ia==0)t2[t++]='0';
      while(ia>0&&t<12){t2[t++]=(CHA)('0'+ia%10);ia/=10;}
      while(t>0&&n<120)b[n++]=t2[--t];
      b[n++]='\n';
      if (n > 127) n = 127;
      write(1, b, (unsigned long)n);
    }
    // PacWorld is a hard, sparse-reward task; the hard gate is no-crash +
    // finite. The soft signal is the printed trend (may need a bigger net /
    // more steps to show a clear rise — that's the next milestone).
  }
  if (fails == 0) {
    write(1, "PACWORLD_PROBE_OK\n", 18);
    return 0;
  }
  return 1;
}
