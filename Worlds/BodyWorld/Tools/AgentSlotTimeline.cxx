// Copyright AStarship <https://astarship.net>.
// AgentSlotTimeline — drive iGeek's real agent admission (AgentSlot, RoomJoin,
// RoomLeave, RoomHeartbeat, RoomEvictStale) over a frame timeline and emit the
// slot table as JSON. The BodyWorld 3D viewer draws an agent because this table
// says the slot is live, not because a trace file happens to contain it.
//
//   AgentSlotTimeline 1378 Viewer/agents_slots.json
#include "../../../../ASCIICrabs/_Config.h"
#include "../../../../ASCIICrabs/Math.hxx"
#ifndef _Seam
#define _Seam _iGeekRelease
#endif
#include "../../../../ASCIICrabs/_Package.hxx"
#include "../../../../ASCIICrabs/Test.hpp"
#include "Gym.h"
#include "AgentSlot.hxx"
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace iGeek;

namespace {
struct Event { IUD frame; int kind; IUC id; const char* name; };   // 0 join, 1 leave
}

int main(int argc, char** argv) {
  const int frames = argc > 1 ? std::atoi(argv[1]) : 1378;
  const char* out = argc > 2 ? argv[2] : "agents_slots.json";

  AgentSlot slots[AgentSlotMax];
  AgentSlotArrayInit(slots, AgentSlotMax);
  for (int i = 0; i < AgentSlotMax; ++i) slots[i].heartbeat_timeout = 120;

  // A household-scale cast. Four admissions, three ways to end: one stays, one is
  // removed by RoomLeave, one is evicted by RoomEvictStale after it stops sending
  // heartbeats. Frames are the trace's, 50 Hz.
  struct Ev { int frame, kind; IUC id; const char* name; };   // 0 join, 1 leave
  const Ev events[] = {
    {   0, 0, 1, "alpha" }, { 138, 0, 3, "gamma" },
    { 413, 0, 2, "beta"  }, { 600, 0, 4, "delta"  },
    { 965, 1, 2, "beta"  },
  };
  const int n_events = (int)(sizeof(events) / sizeof(events[0]));

  // per-slot bookkeeping: identity is cached at join, because RoomLeave clears it
  IUC id_at[AgentSlotMax]; CHA name_at[AgentSlotMax][32];
  int cur[AgentSlotMax], run_start[AgentSlotMax];
  for (int i = 0; i < AgentSlotMax; ++i) { cur[i] = -1; run_start[i] = 0; id_at[i] = 0; name_at[i][0] = 0; }

  struct Run { IUC id; CHA name[32]; int from_frame, from_state, to_frame, to_state; } runs[128];
  int n_runs = 0;

  int next = 0, joins = 0, evicted_total = 0;
  for (int fr = 0; fr < frames; ++fr) {
    while (next < n_events && events[next].frame == fr) {
      const Ev& e = events[next++];
      if (e.kind == 0) {
        if (RoomJoin(slots, AgentSlotMax, e.id, e.name, (IUD)fr)) {
          ++joins;
          const int idx = AgentSlotFindFree(slots, AgentSlotMax);
          (void)idx;
          for (int i = 0; i < AgentSlotMax; ++i) if (slots[i].agent_id == e.id) {
            std::strncpy(name_at[i], e.name, 31); id_at[i] = e.id;
            slots[i].state = AgentStateActive;      // manifest written: now Active
          }
        } else {
          std::printf("join refused at %d for %s (slots full)\n", fr, e.name);
        }
      } else {
        RoomLeave(slots, AgentSlotMax, e.id);
      }
    }
    // every intended-live agent heartbeats; delta (id 4) deliberately does not,
    // so the eviction path is exercised rather than assumed
    for (int i = 0; i < AgentSlotMax; ++i)
      if (slots[i].state == AgentStateActive && slots[i].agent_id != IUC(4))
        RoomHeartbeat(slots, AgentSlotMax, slots[i].agent_id, (IUD)fr);
    if (fr % 7 == 0) evicted_total += (int)RoomEvictStale(slots, AgentSlotMax, (IUD)fr);

    for (int i = 0; i < AgentSlotMax; ++i) {
      const int st = (int)slots[i].state;
      if (st != cur[i]) {
        if (cur[i] >= 0 && cur[i] != AgentStateGone && n_runs < 128) {
          runs[n_runs].id = id_at[i]; std::strncpy(runs[n_runs].name, name_at[i], 31); runs[n_runs].name[31] = 0;
          runs[n_runs].from_frame = run_start[i]; runs[n_runs].from_state = cur[i];
          runs[n_runs].to_frame = fr; runs[n_runs].to_state = st; ++n_runs;
        }
        run_start[i] = fr; cur[i] = st;
      }
    }
  }
  for (int i = 0; i < AgentSlotMax; ++i) {
    if (cur[i] > AgentStateGone && n_runs < 128) {
      runs[n_runs].id = id_at[i]; std::strncpy(runs[n_runs].name, name_at[i], 31); runs[n_runs].name[31] = 0;
      runs[n_runs].from_frame = run_start[i]; runs[n_runs].from_state = cur[i];
      runs[n_runs].to_frame = frames; runs[n_runs].to_state = cur[i]; ++n_runs;
    }
  }

  FILE* f = std::fopen(out, "w");
  if (!f) { std::printf("cannot open %s\n", out); return 1; }
  std::fprintf(f, "{\"gym_env_max\":%d,\"frames_total\":%d,\"admissions\":%d,\"evicted\":%d,\"runs\":[",
               (int)AgentSlotMax, frames, joins, evicted_total);
  for (int r = 0; r < n_runs; ++r)
    std::fprintf(f, "%s{\"agent_id\":%d,\"name\":\"%s\",\"from\":%d,\"state\":%d,\"to\":%d,\"state_to\":%d}",
                 r ? "," : "", (int)runs[r].id, runs[r].name, runs[r].from_frame,
                 runs[r].from_state, runs[r].to_frame, runs[r].to_state);
  std::fprintf(f, "]}\n");
  std::fclose(f);
  std::printf("timeline: %d frames, %d admissions, evicted=%d, %d runs -> %s\n",
              frames, joins, evicted_total, n_runs, out);
  return 0;
}
