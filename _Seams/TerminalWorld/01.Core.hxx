// Copyright AStarship <https://astarship.net>.
// Temporary notes:
// The Room + the manifest dic live HERE (the seam test), not in the Gym
// and not in the autogen _Seams.cpp (Hatch regenerates that from
// _Seams.yaml). The Chinese Room is created programmatically; wall 0 is
// the standardized manifest/config wall. The manifest dic is placed in
// wall 0's dynamic memory (the Wall is the dynamic-memory mechanism — a
// gym env's size is not known at compile time).
#if _Seam >= _iGeekTerminalWorldCore
#include "../../../ASCIICrabs/_Debug.h"
#else
#include "../../../ASCIICrabs/_Release.h"
#endif
#include "../../Worlds/Terminal/Terminal.hxx"
#include "../../../ASCIICrabs/Room.hpp"
#include "../../../ASCIICrabs/Dic.hpp"
namespace TerminalWorldTest {
using namespace ::_;
using namespace iGeek;
using namespace TerminalWorld;

/* The manifest dic's initial stack-buffer size (the ADic's BytesInit_
template param). Sized for the 17-field manifest schema; the ADic
grows via Autoject copy-up if the schema overflows this. */
enum { ManifestDicBytesInit = 4096 };

/* String equality uses the built-in TSEquals (Stringf.hpp): returns a
pointer to the stop of the match or _NilP upon mismatch. */

inline const CHA* Core(const CHA* args) {
#if _Seam >= _iGeekTerminalWorldCore
  _ATestBegin;
  _DROut(Headingf("Testing TerminalWorld (world env + JSON manifest)..."));

  TerminalEnvironment world;

  // --- 1. The POD manifest (the in-Room contract). --------------------
  EnvironmentManifest& m = world.Manifest();
  _DCheck(EnvironmentManifestValidate(&m), "POD manifest validates");
  _DCheck(TSEquals(m.name, "terminal_world") != _NilP, "name == terminal_world");
  _DCheck(TSEquals(m.version, "0.1.0") != _NilP, "version == 0.1.0");
  _DCheck(TSEquals(m.modality, "terminal_text") != _NilP, "modality == terminal_text");
  _DCheck(TSEquals(m.world_name, "TerminalWorld") != _NilP, "world_name == TerminalWorld");
  _DCheck(m.kind == ManifestKindEnv, "kind == Environment");
  _DCheck(m.domain == ManifestDomainGame, "domain == Game");
  _DCheck(m.determinism == ManifestDeterminismSeeded, "determinism == Seeded");
  _DCheck(m.reward_low < m.reward_high, "reward_low < reward_high");
  _DCheck(m.reward_higher_is_better, "reward higher is better");
  _DCheck(m.observation_count == TermWorldObservationCount, "observation_count == 16");
  _DCheck(m.action_count == TermWorldActionCount, "action_count == 6");
  _DCheck(m.max_episode_steps == TermWorldMaxSteps, "max_episode_steps == 100");
  _DCheck(m.environment_count_max == GymEnvMax, "environment_count_max == GymEnvMax");
#ifdef _iGeekTerminalWorldCore
  _DCheck(m.seam_number == _iGeekTerminalWorldCore,
         "seam_number == _iGeekTerminalWorldCore");
#endif
  // --- Manifest v2 typed spaces on the real world manifest (Draft 7 §3) --
  _DCheck(m.manifest_version == ISC(2), "manifest_version == 2");
  _DCheck(m.action_space_kind == ManifestActionDiscrete,
         "action_space_kind == Discrete");
  _DCheck(m.observation_dtype == ManifestObsFPC,
         "observation_dtype == FPC");
  _DCheck(m.agents_per_env == ISC(1), "agents_per_env == 1");
  _DCheck(m.world_state_bytes == ISC(sizeof(TTerminalState)),
         "world_state_bytes == sizeof(TTerminalState)");

  // --- 2. The Room + the JSON manifest on wall 0 (the standardized
  //     manifest/config wall). The Room IS the Environment (AStarCale) —
  //     it is owned by the Gym (embedded by value, see
  //     TerminalEnvironment::room_), NOT created here. The manifest dic is
  //     placed on wall 0 (the dynamic-memory wall) using the Wall's
  //     dynamic memory, because a gym env's size is not known at compile
  //     time. The manifest is a fixed 17-field schema (a well-defined,
  //     SQL-like row of named columns) — the POD EnvironmentManifest is the packed
  //     contiguous representation, and the dic is the named view over it.
  //     The dic's memory is managed by the ADic (stack-backed by default;
  //     grows via Autoject copy-up to a bigger block when the schema
  //     overflows the initial buffer) — no raw new here. ----
  TRoom<ROM_D>* room = world.Room();
  _DCheck(room != _NilP, "Gym owns a Room (the Environment)");
  _DCheck(TSEquals(room->GetRoomName(), "terminal_room") != _NilP,
         "Room name == terminal_room");

  // The batch arrays are carved out of the Room's Floor (the inline
  // TDic's values List). Verify the Floor budget: the five TArray blocks
  // (136 bytes total for 1 env slot) must fit in the Floor's 2048 bytes
  // alongside the keys Table (512 bytes) and the manifest dic's own
  // tuples if it is ever placed on the Floor (it is not — it goes on a
  // wall).
  {
    auto* floor_list = &room->Floor()->values;
    _DCheck(floor_list->map.count >= 5,
           "Floor has the 5 batch-array blocks (plus keys)");
  }

  // The manifest dic: an ADic with the DIC_D type params (same list as
  // ManifestDic) and a 1024-byte initial stack buffer (sized for the
  // 17-field manifest). Stack-backed (no new); grows via Autoject copy-up
  // if the schema overflows. This() returns the ManifestDic* the triples
  // land in.
  ::ADic<DIC_D, ManifestDicBytesInit> manifest_adic;
  ManifestDic* manifest_dic = manifest_adic.This();
  _DCheck(!IsError(manifest_dic), "manifest dic (ADic) allocated");

  // Bridge the POD manifest into the dic (the 17 canonical
  // type-key-value triples via TDicInsert). String values point into the
  // POD — the dic must not outlive `world`.
  _DCheck(EnvironmentManifestToDic(&world.Manifest(), manifest_dic),
         "POD -> manifest dic bridge ok");

  ManifestDic* d = manifest_dic;
  _DCheck(d != _NilP, "manifest dic non-null");
  {
    CHA buf[ManifestDescriptionLen];
    ISC n = ISC(-1);
    FPC f = FPC(-1.0);
    _DCheck(ManifestGetString(d, "name", buf, ManifestNameLen) &&
             TSEquals(buf, "terminal_world") != _NilP,
           "JSON name == terminal_world");
    _DCheck(ManifestGetInt(d, "observation_count", &n) && n == TermWorldObservationCount,
           "JSON observation_count == 16");
    _DCheck(ManifestGetInt(d, "action_count", &n) && n == TermWorldActionCount,
           "JSON action_count == 6");
    _DCheck(ManifestGetFloat(d, "reward_low", &f) && f == FPC(-1.0),
           "JSON reward_low == -1.0");
    _DCheck(ManifestGetInt(d, "manifest_version", &n) && n == ISC(2),
           "JSON manifest_version == 2");
    _DCheck(ManifestGetInt(d, "action_space_kind", &n) &&
             n == ManifestActionDiscrete,
           "JSON action_space_kind == Discrete");
    _DCheck(ManifestGetInt(d, "observation_dtype", &n) &&
             n == ManifestObsFPC,
           "JSON observation_dtype == FPC");
    _DCheck(ManifestGetInt(d, "agents_per_env", &n) && n == ISC(1),
           "JSON agents_per_env == 1");
    _DCheck(ManifestGetInt(d, "world_state_bytes", &n) &&
             n == ISC(sizeof(TTerminalState)),
           "JSON world_state_bytes == sizeof(TTerminalState)");
  }

  // --- 3. Round-trip: JSON Dic back to a fresh POD. --------------------
  {
    EnvironmentManifest rt;
    _DCheck(ManifestDicToEnvironmentManifest(d, &rt), "Dic -> POD round-trip ok");
    _DCheck(EnvironmentManifestValidate(&rt), "round-tripped POD validates");
    _DCheck(TSEquals(rt.name, m.name) != _NilP, "rt.name matches");
    _DCheck(TSEquals(rt.version, m.version) != _NilP, "rt.version matches");
    _DCheck(TSEquals(rt.description, m.description) != _NilP, "rt.description matches");
    _DCheck(TSEquals(rt.modality, m.modality) != _NilP, "rt.modality matches");
    _DCheck(TSEquals(rt.world_name, m.world_name) != _NilP, "rt.world_name matches");
    _DCheck(rt.kind == m.kind && rt.domain == m.domain &&
             rt.determinism == m.determinism && rt.observation_count == m.observation_count &&
             rt.action_count == m.action_count &&
             rt.max_episode_steps == m.max_episode_steps &&
             rt.environment_count_max == m.environment_count_max &&
             rt.seam_number == m.seam_number &&
             rt.manifest_version == m.manifest_version,
           "rt int fields match");
    _DCheck(rt.reward_low == m.reward_low &&
             rt.reward_high == m.reward_high &&
             rt.reward_higher_is_better == m.reward_higher_is_better,
           "rt float/bool fields match");
    _DCheck(rt.action_space_kind == m.action_space_kind &&
             rt.action_dim == m.action_dim &&
             rt.observation_dtype == m.observation_dtype &&
             rt.agents_per_env == m.agents_per_env &&
             rt.world_state_bytes == m.world_state_bytes,
           "rt v2 typed-space fields match");
  }

  // --- 4. The JSON dump (human-inspectable). ---------------------------
  {
    ::_::RefOut() << "\n  JSON manifest: ";
    _DCheck(EnvironmentManifestPrintJson(d, ::_::RefOut()), "EnvironmentManifestPrintJson ok");
    ::_::RefOut() << '\n';
  }

  // --- 5. Deliberate failures (the negative contract). -----------------
  {
    EnvironmentManifest bad;
    EnvironmentManifestInit(&bad);
    _DCheck(!EnvironmentManifestValidate(&bad), "zeroed POD fails validation");
    ISC n = ISC(0);
    FPC f = FPC(0.0);
    CHA buf[ManifestNameLen];
    _DCheck(!ManifestGetInt(d, "no_such_key", &n),
           "missing key fails ManifestGetInt");
    _DCheck(!ManifestGetString(d, "observation_count", buf, ManifestNameLen),
           "type mismatch (INT field) fails ManifestGetString");
    _DCheck(!ManifestGetFloat(d, "name", &f),
           "type mismatch (STR field) fails ManifestGetFloat");
  }

  // --- 6. The Gym batch interface (the PPO contract). ------------------
  {
    _DCheck(TSEquals(world.Name(), "terminal_world") != _NilP, "Gym name");
    _DCheck(world.EnvironmentCount() == TermWorldEnvironmentCount, "EnvironmentCount == 1");
    _DCheck(world.Observations() != _NilP && world.Actions() != _NilP &&
             world.Rewards() != _NilP && world.Terminals() != _NilP &&
             world.ActionMask() != _NilP,
           "all five batch buffers allocated");
    world.Actions()[0] = TermWorldActionCount - 1;  // quit
    world.StepBatch();
    _DCheck(world.Terminals()[0] == FPC(1.0), "quit action terminates");
    _DCheck(world.Rewards()[0] == FPC(-1.0), "quit action gets worst reward");
    world.Actions()[0] = ISC(0);                  // type
    world.StepBatch();
    _DCheck(world.Terminals()[0] == FPC(0.0), "non-quit action does not terminate");
    _DCheck(world.Rewards()[0] == FPC(0.1), "progress reward on non-quit");
    world.ResetBatch();
    _DCheck(world.Terminals()[0] == FPC(0.0) && world.Rewards()[0] == FPC(0.0),
           "reset clears terminals/rewards");
  }

  // The manifest ADic is stack-backed and test-local; it is destroyed
  // automatically when the seam unit ends (no manual free).

  // --- the kernel is wired: an action really executes a shell command ---
  {
    TerminalWorld::TerminalEnvironment env;
    env.ResetBatch();
    env.Actions()[0] = ISC(0);          //< CmdCharPwd
    env.StepBatch();
    _DCheck(env.Rewards()[0] > FPC(0.0f), "pwd produced output");
    _DCheck(env.Observations()[0] != FPC(0.0f), "observation reflects the screen");
    _DCheck(env.Terminals()[0] == FPC(0.0f), "pwd does not end the episode");
    env.Actions()[0] = ISC(5);          //< CmdCharExit
    env.StepBatch();
    _DCheck(env.Terminals()[0] == FPC(1.0f), "exit ends the episode");
  }


  // --- 7. Manifest v2 typed action spaces (Draft 7 §3). ---------------
  {
    EnvironmentManifest v2;
    EnvironmentManifestInit(&v2);
    _DCheck(v2.manifest_version == ISC(1), "v2 init defaults to version 1");
    _DCheck(v2.action_space_kind == ManifestActionDiscrete,
           "v2 default action space == Discrete");
    _DCheck(v2.observation_dtype == ManifestObsFPC,
           "v2 default observation dtype == FPC");
    _DCheck(v2.agents_per_env == ISC(1) && v2.world_state_bytes == ISC(0),
           "v2 default agents_per_env=1 world_state_bytes=0");

    // A valid ContinuousBox v2 manifest (the BodyWorld/Bando2D shape).
    TSPrint(v2.name, ISW(ManifestNameLen), "cartpole");
    TSPrint(v2.version, ISW(ManifestVersionLen), "2.0");
    TSPrint(v2.modality, ISW(ManifestModalityLen), "vector");
    TSPrint(v2.world_name, ISW(ManifestWorldLen), "CartWorld");
    v2.domain = ManifestDomainRobotics;
    v2.determinism = ManifestDeterminismSeeded;
    v2.observation_count = ISC(4);
    v2.action_count = ISC(1);
    v2.max_episode_steps = ISC(200);
    v2.environment_count_max = ISC(64);
    _DCheck(EnvironmentManifestValidate(&v2),
           "populated v1 manifest still validates after v2 fields added");
    v2.manifest_version = ISC(2);
    v2.action_space_kind = ManifestActionContinuousBox;
    v2.action_dim = ISC(1);
    v2.action_low[0] = FPC(-1.0);
    v2.action_high[0] = FPC(1.0);
    v2.agents_per_env = ISC(2);
    v2.world_state_bytes = ISC(64);
    _DCheck(EnvironmentManifestValidate(&v2),
           "valid v2 ContinuousBox manifest validates");

    // Bad v2: lower bound above upper bound.
    EnvironmentManifest bad2 = v2;
    bad2.action_low[0] = FPC(2.0);
    bad2.action_high[0] = FPC(1.0);
    _DCheck(!EnvironmentManifestValidate(&bad2),
           "v2 ContinuousBox low > high fails validation");

    // Bad v2: MultiDiscrete with zero sub-actions.
    EnvironmentManifest bad3 = v2;
    bad3.action_space_kind = ManifestActionMultiDiscrete;
    bad3.action_dim = ISC(0);
    _DCheck(!EnvironmentManifestValidate(&bad3),
           "v2 MultiDiscrete action_dim=0 fails validation");

    // The v2 scalars cross the JSON bridge (Draft 7 §3).
    ::ADic<DIC_D, ManifestDicBytesInit> v2_adic;
    ManifestDic* v2_dic = v2_adic.This();
    _DCheck(!IsError(v2_dic), "v2 manifest dic (ADic) allocated");
    _DCheck(EnvironmentManifestToDic(&v2, v2_dic), "v2 POD -> dic bridge ok");
    ISC n2 = ISC(-1);
    _DCheck(ManifestGetInt(v2_dic, "action_space_kind", &n2) &&
             n2 == ManifestActionContinuousBox,
           "JSON action_space_kind == ContinuousBox");
    _DCheck(ManifestGetInt(v2_dic, "action_dim", &n2) && n2 == ISC(1),
           "JSON action_dim == 1");
    _DCheck(ManifestGetInt(v2_dic, "agents_per_env", &n2) && n2 == ISC(2),
           "JSON agents_per_env == 2");
    _DCheck(ManifestGetInt(v2_dic, "world_state_bytes", &n2) && n2 == ISC(64),
           "JSON world_state_bytes == 64");

    // Manifest-driven slab layout (Draft 7 §1.1 + §3).
    GymSlabLayout L2 = GymSlabLayoutCompute(v2, ISC(1024));
    _DCheck(L2.env_count == ISC(1024) && L2.total_agents == ISC(2048),
           "slab: 1024 envs x 2 agents = 2048 agents");
    _DCheck((L2.observation_offset % ISX(64)) == ISX(0) &&
             (L2.action_offset % ISX(64)) == ISX(0) &&
             (L2.world_state_offset % ISX(64)) == ISX(0) &&
             (L2.total_bytes % ISX(64)) == ISX(0),
           "slab: all region offsets 64-byte aligned");
    _DCheck(L2.world_state_offset < L2.total_bytes &&
             (L2.total_bytes - L2.world_state_offset) >= ISX(1024 * 64),
           "slab: world_state region holds 1024 x 64 bytes");
  }

  return _NilP;
#else
  return _NilP;
#endif
}

}  //< namespace TerminalWorldTest
