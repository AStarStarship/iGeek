// Copyright AStarship <https://astarship.net>.
#if _Seam >= _iGeekEnvironmentRelease
#include "../../EnvironmentManifest.hxx"
#include "../../RandomPolicyAgent.hxx"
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

  ::_::RefOut() << "ra_pass=" << ra_pass << " ra_fail=" << ra_fail << '\n';
  return ra_fail ? "_GymRandomPolicyFail: " : _NilP;
}

}  //< namespace iGeekGymTest
#endif
