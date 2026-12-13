// Copyright AStarship <https://astarship.net>.
// BoatWorld headless harness: exercises every benchmark start with a fixed
// open-loop command (full ahead) and reports the resulting state, then measures
// batch throughput with a seeded random action stream over 8 independent envs.
// This is a harness for physics and interface verification, NOT an autopilot:
// no action is chosen from the observation.
#include "BoatWorld.hxx"
#include <stdio.h>
#include <chrono>

using namespace ::_;
using namespace iGeek;

int main(int argc, char** argv) {
  (void)argc; (void)argv;
  printf("BoatWorld headless harness (open-loop commands, no autopilot)\n");
  for (ISC s = 0; s < TBoatScenarioCount(); ++s) {
    ABoatEnv env(TBoatScenarioAt(s), 7);
    for (ISC i = 0; i < ABoatEnv::MaxFrames && !env.Done(); ++i)
      env.Step(BoatAhead * 3 + 1);
    const TBoatState& b = env.State();
    printf("  %-8s %-10s frames=%4d t=%5.1fs pos=(%7.1f,%7.1f) "
           "speed=%5.2f minDepth=%5.2f groundings=%d goalDist=%6.1f\n",
           TBoatScenarioAt(s).name, TBoatStatusName(env.Status()),
           int(env.Metrics().frames), b.time, b.x, b.y, hypot(b.u, b.v),
           env.Metrics().min_depth, int(env.Metrics().groundings),
           env.GoalDistance());
  }
  ABoatEnv* envs[GymEnvMax];
  for (ISC i = 0; i < GymEnvMax; ++i) envs[i] = new ABoatEnv(TBoatScenarioAt(3), 3 + IUD(i));
  IUW rng = 0x243F6A8885A308D3ull;
  const ISC frames = 2000;
  const auto start = std::chrono::steady_clock::now();
  for (ISC f = 0; f < frames; ++f) {
    for (ISC i = 0; i < GymEnvMax; ++i) {
      rng = rng * 6364136223846793005ull + 1442695040888963407ull;
      envs[i]->Step(ISC((rng >> 33) % BoatActionCount));
    }
  }
  const auto end = std::chrono::steady_clock::now();
  const double elapsed = double(std::chrono::duration_cast<
      std::chrono::microseconds>(end - start).count()) / 1e6;
  for (ISC i = 0; i < GymEnvMax; ++i) delete envs[i];
  const double control_frames = double(frames) * double(GymEnvMax);
  printf("  throughput: %.0f control frames in %.3f s = %.0f frames/s, "
         "%.2f M physics substeps/s\n", control_frames, double(elapsed),
         control_frames / double(elapsed),
         control_frames * BoatSubsteps / double(elapsed) / 1e6);
  return 0;
}
