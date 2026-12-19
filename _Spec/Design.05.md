# iGeek — Design Document

Version: .05 — Draft 5
Date: 2026-12-12
Repository: https://github.com/AStarStarship/iGeek
Status: internal — gitignored, never published

---

## Changelog (Draft 4 → Draft 5)

1. §4.3 — `EnvironmentManifest` extended with typed action/observation spaces
   (`ActionSpaceKind`, `action_dim`, `action_low`/`action_high`,
   `observation_dtype`); `manifest_version` bumped 1 → 2. **To be added.**
2. §4.4 — `Gym`: typed action views (`DiscreteActions()` / `ContinuousActions()`)
   over one slab with no virtual per-step dispatch; `terminals_` split into
   `terminated_` / `truncated_`; vectorized auto-reset contract specified.
3. §4.6 — PPO GAE bootstrapping made exact (terminated → 0, truncated →
   `V(s_final)`).
4. §5.2 — caller-owned 64-byte-aligned slab via `GymSlabLayout`; multi-agent
   flattening (`agent_env_id_`). §5.3 — zero-copy C ABI + DLPack bridge.
5. §16.1 — determinism gate hardened: padding-safe compare, per-env inline PRNG,
   batch-invariance check.
6. §16.8 — new throughput & hardware-efficiency protocol (SPS, `bytes_per_env`,
   fingerprint); prior lower-leverage items moved to §16.9.
7. §16.4 / §16.5 — receipts and `RolloutCompare`: `policy_seeds` vs
   `eval_episodes`, paired bootstrap 95% CI, low-power warning; `sps_sim` /
   `bytes_per_env` / fingerprint in the receipt.
8. §13 / §14 — pinned `_Seams.hxx` dispatch (`==`), `SyncSeams` contract, and
   WebSocket/SSE as decisions; §14 reduced to genuine product/world questions.

---

## 1. Vision

iGeek is a headless, contiguous, data-driven reinforcement-learning gym and
educational kit. It is not a wrapper over an existing RL library: it is a
from-scratch environment-and-agent stack written in header-only C++23 with
**no C++ Standard Library**, built on two in-house layers (ASCIICrabs and
CrabsTK), and organized around one metaphor taken literally — the **Chinese
Room**.

The goal is a gym where:

- every world is a self-describing, deterministic, seam-tested environment;
- the agent loop is one small, uniform contract regardless of world;
- the environment state lives in a single contiguous region of memory;
- the whole thing runs headless for training and serves a browser viewer for
  watching.

iGeek is also the **public, source-available surface** of a larger research
program. It is the clean gym people can clone and use to compare agents, while
the private research program continues out of view. The two never mix: nothing
private ever enters this repository (see §2.8).

---

## 2. Design principles

These are the "why" behind every structural choice. They are non-negotiable
and precede any particular world or algorithm.

1. **No standard library.** The core compiles against ASCIICrabs and CrabsTK
   only. Fixed-size arrays replace `std::vector`; the toolkit supplies strings,
   rooms, dictionaries, and math. Every allocation stays visible, every buffer
   contiguous.

2. **Contiguous, data-driven state.** The environment's state is not an object
   graph scattered across the heap; it is a contiguous block (the Room's Floor)
   from which the batch arrays are carved. Vectorization is a memory-layout
   decision, not a threading abstraction.

3. **The Chinese Room is the environment.** A world is a `Room`; its `Floor` is
   the inline state substrate; the `EnvironmentManifest` is the contract written
   into the Room that a joining agent reads. The agent talks to the Room through
   door-slot messages. There is no "simulation" separate from the "Room".

4. **Every environment declares a contract.** An environment is not complete
   until its `EnvironmentManifest` (observation/action spaces, reward range,
   determinism, episode length, seam number) is valid and seam-tested.

5. **Determinism by seed.** Identical seed + identical action sequence gives
   bit-identical state. For every Seeded world this is a **release gate**, not
   just an expectation (§16.1).

6. **One uniform agent loop.** `ResetBatch → observe → write actions →
   StepBatch → read rewards/terminations`, repeated. A random agent and a learned
   PPO policy both plug into the same `Gym` surface.

7. **Seam-numbered verification.** Every module owns a contiguous slice of a
   single global seam numbering; the full tree compiles into one translation
   unit and every gate is `#if _Seam >= N`. There is no silent "compiles but
   untested" state.

8. **Hard public/private boundary.** No private model internals, codec, or
   research code enters iGeek. Private model weights and private research stay
   private. iGeek is the clean, source-available gym only. This boundary is
   enforced by an IP sweep before every publish — a token list with an explicit
   allowlist, reporting line numbers, not raw substring matching (§15.5).

---

## 3. Layered architecture

```
┌─────────────────────────────────────────────────────────────┐
│  Worlds/           (Arm, Car2D, Pac, Terminal, BodyWorld, …) │
│   one Environment subclass + Manifest + seam test each        │
├─────────────────────────────────────────────────────────────┤
│  iGeek core        (Gym, Policy, PPO, Agent, Tensor,          │
│                     Metrics, RolloutCompare, JobQueue)        │
├─────────────────────────────────────────────────────────────┤
│  CrabsTK           (math, geometry, Exo render, Floor)       │
├─────────────────────────────────────────────────────────────┤
│  ASCIICrabs        (containers, strings, Room, Dic, …)        │
└─────────────────────────────────────────────────────────────┘
```

- **ASCIICrabs** supplies the memory model: `Room`, `Floor`, `Dic`, `List`,
  strings, and the Operand/Star reducer machinery.
- **CrabsTK** supplies math/geometry and the Exo render layer used by the
  browser/WebGL viewers.
- **iGeek core** defines the environment and learning abstractions (below).
- **Worlds/** are concrete environments, each a thin subclass that fills in a
  `Manifest` and a step function, plus an optional browser viewer.

---

## 4. Core abstractions

### 4.1 Environment

`Environment` (`Environment.h`) is the base of every world. It owns exactly two
things plus a name and a state count:

- `EnvironmentManifest manifest_` — the contract (see 4.3).
- `TRoom<ROM_D> room_` — the Chinese Room, the state substrate.

Public contract:

- `Manifest()` / `SetManifest()`
- `Room()`
- `ComputeReward(achieved, desired, info)` — one scalar `FPC` reward per step
- `EnvironmentCount()`, `Reset()`, `Done()`

Design note (recorded rationale): `Environment` is **standalone** — it does not
`public`-inherit `TRoom`. Instantiating `TRoom` directly against the current
ASCIICrabs API fails to compile (`TRoom::Main()`/`Star()` carry upstream bugs:
nil `ExecAll`, `OpFirst`/`OpLast` type mismatch, `OpPush` undeclared — logged in
`ASCIICrabs/AGENT_PLAN.md`). The Operand "data-node" role (storing percepts and
actions as Crabs datums) is therefore **opt-in per world**, not inherited.

### 4.2 The Chinese Room (`Room` / `Floor`)

The Room is the environment's thread and memory. Its `Floor` is the inline
memory block; the vectorized batch arrays (observation/action/reward/
termination/action-mask) are carved out of it. The manifest is serialized into
the Floor as ASCII tuples (`EnvironmentManifestDump`), so the "what is in this
Room" contract is itself contiguous data in the Room, not an external YAML file.

Door slots (`TBIn`/`TBOut`, round-robined by `Room`) are how a terminal or other
interface attaches to an existing Room without becoming a new environment — a
`TerminalKernel` is a Star reducer on a Slot, not a separate `Environment`
subclass.

### 4.3 EnvironmentManifest

A fixed-size POD (`EnvironmentManifest.h`) describing one environment. `manifest_version`
is currently 1:

```
name, version, kind, domain, description, modality,
reward_low, reward_high, reward_higher_is_better, determinism,
observation_count, action_count, max_episode_steps,
environment_count_max, world_name, seam_number, manifest_version
```

It is **not a YAML file** — it is a contiguous block of typed data. It
round-trips in three forms, all seam-tested:

- POD (in-memory), validated by `EnvironmentManifestValidate`;
- `ManifestDic` (a `TDic<>`), read/written by typed getters/setters and
  serialized to JSON by `EnvironmentManifestPrintJson`;
- ASCII tuples in the Floor (`EnvironmentManifestDump`/`Load`).

`kind` ∈ {Environment, Benchmark}, `domain` ∈ {Robotics, Game, Science,
Classical}, `determinism` ∈ {Seeded, Stochastic, Unknown}.

**Typed action/observation space (manifest_version 2 — to be added).** The
current `action_count` + single-`ISC`-per-env model cannot drive continuous
control. Version 2 appends:

```
action_space_kind      // ActionSpaceKind: Discrete | MultiDiscrete | ContinuousBox
action_dim             // continuous dims, or discrete sub-actions
action_low[ActionDimMax]   // continuous lower bound (FPC)
action_high[ActionDimMax]  // continuous upper bound (FPC)
observation_dtype      // ObsDType: ObsFPC (float) | ObsIUA (uint8, byte/ASCII worlds)
```

- **Discrete** — one integer per env (`action_dim == 1`).
- **MultiDiscrete** — `action_dim` independent discrete sub-actions.
- **ContinuousBox** — `action_dim` continuous values bounded by
  `action_low`/`action_high`.

This resolves the continuous-control contradiction: BodyWorld (joint torques)
and BandoWorld (FPV controls) are `ContinuousBox` and must not be forced into a
single `ISC` per env. `EnvironmentManifestPrintJson` remains the single source
of shapes (§16.2), now including the space kind, dim, bounds, and dtype.

### 4.4 Gym (the vectorized batch loop)

`Gym` (`Gym.h`) `public`-inherits `Environment` and adds a batch of parallel
environments. It owns one contiguous slab (laid out by `GymSlabLayout`, §5.2)
carving these regions:

- `observations_`  — `[env_count][observation_len]`  (`observation_dtype`)
- `actions_`       — `[env_count * action_dim]`      (`ISC` or `FPC`, per space)
- `rewards_`       — `[env_count]`                    (`FPC`)
- `terminated_`    — `[env_count]`                    (`BOL`, absorbing terminal)
- `truncated_`     — `[env_count]`                    (`BOL`, time-limit cutoff)
- `action_mask_`   — `[env_count][action_count]`      (`FPC`)
- `final_observations_` — `[env_count][observation_len]` (terminal obs, pre-reset)

The loop is one uniform contract:

```cpp
gym.ResetBatch();
while (!done) {
  // read gym.Observations() and gym.ActionMask()
  gym.DiscreteActions()[env] = ...;      // Discrete / MultiDiscrete
  // or gym.ContinuousActions()[env * dim + d] = ...;   // ContinuousBox
  gym.StepBatch();
  // read gym.Rewards(), gym.Terminated(), gym.Truncated()
}
```

**Typed action views — no virtual per-step dispatch.** `actions_` is one
contiguous region; its interpretation is fixed by the world's `ActionSpaceKind`,
which is a compile-time constant per world (each world is its own `Environment`
subclass/template). `Gym` exposes two aliases over the same bytes — only one is
valid for a given world — so the loop body selects the view statically:

```cpp
ISC* DiscreteActions()   { return (ISC*)actions_; }   // [env_count]
FPC* ContinuousActions() { return (FPC*)actions_; }   // [env_count * action_dim]
```

**Termination vs truncation.** A single `terminals_` flag silently corrupts GAE/
PPO bootstrapping when an episode ends by `max_episode_steps` rather than a true
absorbing state. The split is:

- `terminated_[i]` — a true absorbing terminal (goal/death); GAE bootstrap = 0.
- `truncated_[i]` — a time-limit cutoff; GAE bootstrap = `V(s_final)`.

**Vectorized auto-reset contract (`StepBatch()`).** When an environment finishes,
the batch does not stall. After each step:

1. apply actions and advance every environment one step;
2. for each env `i` that finished this step:
   - set `terminated_[i]` / `truncated_[i]` per the cause;
   - copy the terminal observation into `final_observations_[i]` (pre-reset);
   - reset env `i` in place (fresh episode, continuing its per-env seed
     schedule);
3. `observations_[i]` now holds the first observation of env `i`'s next episode.

This makes PPO value bootstrapping exact: the value target at a terminal step
uses `final_observations_[i]` with the correct bootstrap (§4.6).

Ownership rule: the slab is laid out by `GymSlabLayout` and backed by
caller-provided memory (or an internal arena fallback); no allocation happens on
the hot path. The policy writes `actions_`; the Gym writes the other regions
after `StepBatch`.

### 4.5 Policy (the trainable head)

`Policy` (`Policy.h`) is a pure-virtual interface so the PPO loop depends on no
concrete network. Contract, all batched `[B, …]` where `B = EnvironmentCount`:

- `ActionCount()`, `ObservationLength()`
- `Forward(obs, logits, values)` — deterministic observation → action logits + value
- `SampleActions(logits, actions, logp)` — categorical sample using the world RNG
- `Backward(…)` — surrogate `L_b = -logp[b]·adv[b]` and value loss
  `V_b = (value[b]-return[b])²` gradients (`grad_logits`, `grad_value`)
- `SetLearnRate(lr)`

The concrete net is `TransformerPolicy` — a compact transformer (MHSA + FFN,
each with residual + layernorm), declared here, implemented in `PolicyNet.hxx`.
`TransformerBlock` is a pure weight POD (no forward logic in the struct).

`TransformerPolicy` and `PolicyNet.hxx` are **public** in iGeek — a non-random
example agent can wrap them with zero private code. Only the private research
side is private.

### 4.6 PPO (the training loop)

`PPO` (`PPO.h`) is a CPU, no-stdlib mirror of a fused clipped-PPO kernel:
clipped policy loss, value-clip (vf-clip), entropy bonus, GAE advantages. The
rollout buffer is preallocated at init (`[horizon·env_count]` rows) and freed at
close. One `TrainStep()` collects a rollout then runs `epochs` update epochs.

**GAE bootstrapping is exact** (§4.4): at an episode end,

- `terminated_[i]` → advantage bootstrap = 0 (absorbing; no future value);
- `truncated_[i]` → advantage bootstrap = `V(s_final)` (the value of the final
  observation, held in `final_observations_[i]`).

**Official public PPO defaults.** These are the compiled-in defaults agents use
and document. They are standard, battle-tested values (CleanRL /
Stable-Baselines3 / Schulman et al.) chosen for stability on the current Gym
worlds, and must be overridable per world or per run.

| Parameter | Symbol | Default | Notes |
|-----------|--------|---------|-------|
| Discount factor | `gamma` | **0.99** | Standard for most Gym tasks |
| GAE lambda | `lambda` | **0.95** | Bias-variance tradeoff for advantages |
| Clip range | `clip_eps` | **0.2** | PPO clip ε |
| Value-function clip | `vf_clip_eps` | **0.2** | 0.0 disables |
| Entropy coefficient | `entropy_coef` | **0.01** | 0.0 = pure exploitation |
| Value loss coefficient | `value_coef` | **0.5** | Scales value loss |
| Learning rate | `lr` | **3e-4** | Adam; may linear-decay |
| Update epochs | `epochs` | **4** | Passes over the rollout |
| Minibatch size | `minibatch_size` | **64** | Or `horizon·env_count/4` |
| Rollout horizon | `horizon` | **128** | Steps before each update |
| Max gradient norm | `max_grad_norm` | **0.5** | Gradient clipping |
| Target KL (optional) | `target_kl` | **0.015** | Early-stop if exceeded |

Minimal working set (copy-paste into code or config):

```cpp
struct PPOConfig {
  FPC gamma         = 0.99;
  FPC lambda        = 0.95;
  FPC clip_eps      = 0.2;
  FPC vf_clip_eps   = 0.2;
  FPC entropy_coef  = 0.01;
  FPC value_coef    = 0.5;
  FPC lr            = 3e-4;
  ISC epochs        = 4;
  ISC horizon       = 128;
  ISC minibatch_size = 64;
  FPC max_grad_norm = 0.5;
};
```

Tuning notes:

- Start with the table. Do not invent new defaults.
- Sparse-reward worlds (e.g. Maze2D, Pac): try `entropy_coef = 0.02` and
  `horizon = 256`.
- Value loss dominating: lower `value_coef` to 0.25.
- Document any world-specific overrides next to the example command.

Implementation status: `gamma`, `lambda`, `clip_eps`, `vf_clip_eps`,
`entropy_coef`, `value_coef`, `horizon`, `epochs` already exist in `PPO.h`;
`lr` lives on `Policy` via `SetLearnRate`. `minibatch_size`, `max_grad_norm`,
`target_kl`, and the terminated/truncated bootstrap split are **to be added**.

### 4.7 Agent (the agent side)

`Agent` / `AgentSlot` / `AgentState` scaffold the multi-agent case: an agent is
an `Agent` with a slot into a Room, carrying an `AgentState`. The canonical
single-agent example is `RandomPolicyAgent.h/.hxx`, which samples a uniform
legal action every step — copy it and swap the sampling to build a new agent.

---

## 5. Data layout (contiguous batch)

### 5.1 The flat batch

The entire batch is flat, 1-D, indexed `[env * feature + i]`. There are no
per-env objects, no indirection. This is the property that makes the loop a
candidate for a single fused kernel: the regions are one contiguous slab, and
both the policy and the gym read/write it in place.

### 5.2 Caller-owned slab (`GymSlabLayout`)

The batch is one **64-byte-aligned** slab whose layout is computed by a pure
helper — no allocation, no side effects — so the same layout code serves every
backing store.

```cpp
struct GymSlabLayout {
  ISZ observation_offset;   // env_count * obs_len * sizeof(dtype)
  ISZ action_offset;        // env_count * action_dim * sizeof(action dtype)
  ISZ reward_offset;        // env_count * sizeof(FPC)
  ISZ terminated_offset;    // env_count
  ISZ truncated_offset;     // env_count
  ISZ action_mask_offset;   // env_count * action_count * sizeof(FPC)
  ISZ final_obs_offset;     // env_count * obs_len * sizeof(dtype)
  ISZ rng_offset;           // env_count * sizeof(PRNGState)
  ISZ total_bytes;          // 64-byte aligned total
};
GymSlabLayout GymSlabLayout(const EnvironmentManifest& m, ISC env_count);
```

**Caller-owned backing (zero-copy).** `Gym` accepts an external aligned buffer —
`Room::Floor`, `cudaHostAlloc` pinned host memory, or a Python buffer — with an
internal arena as the fallback:

```cpp
A<World>Gym gym(params, env_count, seed, backing, backing_bytes);  // caller-owned
A<World>Gym gym(params, env_count, seed);                          // internal arena
```

The hot path (`StepBatch`) performs **zero heap allocations**; `total_bytes` is
computed once at construction.

**Alignment invariant (false-sharing / MESI).** Each environment's slice — and
each agent's slice in a multi-agent world — starts on a 64-byte boundary, so
parallel step threads never share a cache line and coherence traffic stays
minimal. The 64-byte alignment is exactly the hardware requirement that keeps
MESI traffic low: each thread's env range stays Exclusive/Modified on its owning
core, and false-sharing between adjacent environments is avoided.

**Multi-agent flattening (Puffer-style).** A world with `agents_per_env > 1`
flattens `[env_count * agents_per_env]` into the primary batch dimension, with an
`agent_env_id_[agent]` index mapping each flattened agent back to its env.
Single-agent (`agents_per_env == 1`) and multi-agent worlds therefore run through
the same `Gym` + `PPO` kernel with no second code path.

### 5.3 Zero-copy C ABI + DLPack bridge

A C ABI (`extern "C"`, no exceptions, no stdlib) exposes the slab to external
trainers without per-step copies:

```c
const GymAbi* igeek_gym_open(const CHA* world, ISC env_count, ISC seed);
void           igeek_gym_step(GymAbi*, const void* actions);
void           igeek_gym_reset(GymAbi*);
const void*    igeek_gym_observations(const GymAbi*);  // pointer into the slab
const void*    igeek_gym_rewards(const GymAbi*);
void           igeek_gym_close(GymAbi*);
```

**DLPack bridge.** The slab is wrapped as a `DLManagedTensor` (shape, dtype, and
strides taken from the Manifest), so PyTorch / JAX read observations as a
zero-copy tensor. Backed by `cudaHostAlloc` pinned host memory with an optional
double-buffered async H2D transfer, per-step observations are never copied on
the Python side.

---

## 6. The seam test system

- `_Seams/` is the root; each module owns a `_Seams.yaml` listing exactly its
  `.hxx` units, and `01.Core.hxx` / `02.Release.hxx` carry the tests.
- `_Seams.cpp` is a **single translation unit** that `#define`s a contiguous
  global numbering (`_iGeekCore … _iGeekRelease`), includes every module's
  `_Seams.hxx`, and runs the whole tree via `TTestTree<…>`.
- Every module's `01.Core.hxx` / `02.Release.hxx` define `Core(const CHA*)` and
  `Release(const CHA*)` returning `const CHA*` (`_NilP` on pass, error string on
  fail), gated by `#if _Seam >= _iGeek<World>Core/Release`. The module's
  `_Seams.hxx` dispatches to `Core`, and to `Release` at the release seam. The
  dispatch operator is pinned to `==` (§13).
- The numbering is generated by `SyncSeams` from the root `_Seams.yaml` (§13);
  it must stay in lockstep with `_Seams.cpp`'s include order.

BodyWorld is now wired (Phase 0 complete): `01.Core.hxx` / `02.Release.hxx`
expose `Core`/`Release` → `const CHA*` wrappers over the legacy
`RunBodyCore()`/`RunBodyRelease()` bodies (kept for the standalone checks
harness); seam numbers `_iGeekBodyWorldCore`/`_iGeekBodyWorldRelease` (70/71)
precede `_iGeekRelease` (72); and the module is registered in both `_Seams.cpp`
and `Release.hxx`. The full suite is green.

---

## 7. The world model

A world is, at minimum:

1. an `Environment` subclass with a valid `EnvironmentManifest`;
2. a seam module under `_Seams/<Module>/` with `01.Core.hxx` and
   `02.Release.hxx` (core physics/contract checks + a release acceptance run),
   including a determinism check when the world is Seeded (§16.1);
3. a browser viewer (Flask server, and optionally a WebGL/WASM demo).

Examples of the range:

- **Terminal** — a text TUI world; a `TerminalKernel` Star reducer on a Room
  Slot; fully manifest- and seam-tested (the release module).
- **BodyWorld** — a sagittal 7-body biped (`BodyState`, `BodyFk`, `BodyMass`,
  `BodyCom`, `BodyStep`, `ABodyEnv`); seam tests check forward kinematics,
  dynamics consistency, free fall, ground contact, determinism, and the manifest.
  Its action space is `ContinuousBox` (joint torques) — the canonical test of the
  typed-action contract in §4.3/§4.4.

---

## 8. Release scope (the "huge update")

The next public release adds five headline features, each with a contract to
satisfy:

1. **BandoWorld (FPV drone)** — a first-class Gym environment (position,
   attitude, velocity, obstacles, goals; `ContinuousBox` FPV controls).
   `Worlds/Bando2D/` already has C++ and maps to the `DroneWorld2D` seam module;
   the 3D `Worlds/Bando/` is viewer-only. Naming is resolved before publish.

2. **BodyWorld (humanoids & animals)** — an articulated-body environment
   (`ContinuousBox` joint torques, contacts, locomotion/balance). Phase 0 is
   done: seam units use the `Core`/`Release` convention and are wired into
   `_Seams.cpp` (seams 70/71); the full suite is green. The remaining work is
   deepening the determinism and dynamics seams (§16.6).

3. **Random agent** — `RandomPolicyAgent` is the canonical zero-training agent;
   it becomes the one-command "see a world" path.

4. **Default web backend** — a single entry point (`python -m igeek`) that
   discovers worlds, serves an index, serves the per-world viewers, and
   optionally drives the random (or example) agent (§16.7).

5. **Non-random public example agent** — one example that wraps the
   already-public `TransformerPolicy` / `PolicyNet.hxx` (or a clean classical
   baseline), ships with the official PPO defaults (§4.6), a one-command run,
   and a seam test or receipt. No private code. **To be added.**

Out of scope for this release: a full end-to-end trained-policy demo (follow-up),
rewriting existing mature worlds, and any change to the no-stdlib/contiguous core.

---

## 9. Extensibility

**Adding a world:** subclass `Environment`, fill a `Manifest` (including the
typed action/observation space when `manifest_version == 2`), add a
`_Seams/<Module>/` seam module (with `Core`/`Release` in the `const CHA*`
convention, and a determinism check if Seeded), register the module in
`_Seams.cpp` (via `SyncSeams`), then add a Flask viewer.

**Adding an agent:** copy `RandomPolicyAgent.h/.hxx` and swap the sampling, or
implement `Policy` and drive it with `PPO`.

---

## 10. Browser viewers

Every world ships a Flask LAN server (ports 6000–6016, one shared password via
`~/igeek.env`). The simulation runs headless; the server serves the world's
state to a browser. Three viewers use `flask-socketio`; the rest plain Flask.
`Worlds/Terminal/WebGL/` additionally carries a WASM/WebGL demo — the CrabsTK/Exo
renderer compiled to WebAssembly, proving "iGeek renders, WebGL displays".

Live state streaming is WebSocket (SSE fallback), with viewer frame rate
decoupled from the headless sim step rate (§13).

---

## 11. Naming and conventions (Chimera+)

Immutable → `CamelCase`; mutable → `lower_snake_case`; types are short CAPS
width codes (`CHA`, `ISC`, `IUD`, `BOL`, `FPC`, `FPD`); structs are `CamelCase`
with `T`/`A` prefixes; functions `CamelCase` with `_NC`/`C` markers; locals
`snake_case`; everything in `namespace _` (or `namespace iGeek`). The name tells
the kind, width, and mutability before you read the body. See `__ChimeraPlus.md`.

World naming: short names preferred (`Arm`, `Arm2D`, `Car2D`, `Bando2D`,
`BodyWorld`, …). The explicit 2D/3D convention is enforced by `SyncSeams` (§13),
not only documented in prose.

---

## 12. World inventory (at this revision)

C++ Gym worlds (17): Tile, Typing, Car2D, Pac, Cards, Space, Bike, Boat, Arm2D,
Bando2D, Arm, Terminal, Maze2D, Sudoku, Prisoner, Polygon, BodyWorld.

Viewer/WebGL-only (no C++ `Environment` yet): ExoArena, Car, Bando.

Maturity is intentionally uneven — this document defines the target shape; not
every world has reached it.

---

## 13. Recorded design decisions

- **Standalone `Environment`** (not `TRoom`-derived) — upstream `TRoom` bugs;
  Operand role opt-in per world (§4.1).
- **Scalar `FPC` reward per step** — matches the fused-kernel `Agent.rewards`
  and the single-scalar-reward decision; multi-metric episode data streams
  separately, not through `EnvironmentReward`.
- **Manifest in the Room, not a YAML** — the contract is contiguous typed data
  in the Floor, readable by a joining agent without a filesystem.
- **`GymEnvMax = 8`** — a console default, not a ceiling; dynamic caller-owned
  slab is the target (§5.2, §16.3).
- **Single-TU seam rollup** — one `.cpp` = one `.exe`; the seam tree and the
  include order are the source of truth for the global numbering.
- **Public/private boundary** — iGeek is the clean public gym; no private
  research internals enter it (§2.8).
- **BodyWorld seam convention** — `Core`/`Release` wrappers return `const CHA*`
  (`_NilP` on pass, error string on fail), matching CarWorld/TerminalWorld; the
  legacy `RunBodyCore()`/`RunBodyRelease()` (`ISC`) remain for the standalone
  checks harness (`BodyWorldChecks.cpp`).
- **Uniform `_Seams.hxx` dispatch = `==`** — at the full build every module runs
  `Core`; `Release` runs only at the exact release seam. This matches
  CarWorld/TerminalWorld/BodyWorld; Arm2D's `>=` is the outlier to fix. A lint
  check flags `>=` in a `_Seams.hxx` dispatcher.
- **`SyncSeams` is the single source of truth** — reads the root `_Seams.yaml`
  module order, generates the `_Seams.cpp` numbering, and validates the 2D/3D
  world-naming convention. No hand-maintained numbering. **To be added.**
- **WebSocket (SSE fallback) for live view** — `python -m igeek serve` streams
  state over WebSocket; the viewer frame rate (30–60 Hz decimated snapshots) is
  decoupled from the headless sim step rate.

---

## 14. Open design questions

1. Whether the three viewer-only worlds (ExoArena, Car, Bando) become full Gym
   environments or are relabeled as viewer demos.
2. Exact observation/action shapes (and reward shaping) for BodyWorld and
   BandoWorld.
3. Seam-ID stability — pin seam IDs as an ABI now (pre-v1.0) or defer.

---

## 15. Publication hygiene

The public repo must never carry the private research names, lanes, or method.
Before any `git add -A`, these five items must hold.

### 15.1 `Docs/` is gitignored

`Docs/` holds these design drafts (internal, like `_Agent/`). Add `Docs/` to
`.gitignore` so no draft ships.

### 15.2 Scrub the four untracked files that name the private project

They would ride along in a blanket add and each references the private project:

- `WebGL/build_igeek_webgl.sh`
- `WebGL/build_igeek_body_webgl.sh`
- `Worlds/BodyWorld/MuJoCo/BodyWorldMj.cxx`
- `Worlds/Terminal/WebGL/README.md`

Rename to drop the reference, move them under `_Agent/`, or ignore them. Do not
let them ride along.

### 15.3 Confirm the 20 pending deletions

`Worlds/Arm` demos are among the staged deletions. A publish "of all changes"
would delete them from the public repo. Confirm that is intended before it
becomes the public record.

### 15.4 Reword the already-public negative statement

`Worlds/Arm/README.md` currently names the private project in a true-negative
sentence. Reword to a neutral form that states the fact without the name:

> does not import any learned model and does not import any external codec.

### 15.5 IP sweep is a token list + allowlist, not raw substrings

Case-insensitive token matching already false-positives inside base64/CSS blobs
and against the legitimate negative sentence in §15.4. A naive sweep either
fails every push or gets switched off. The sweep must be:

- a **token list** (whole-token matches, not substrings);
- with an **explicit allowlist file** of permitted occurrences;
- **reporting line numbers** for every hit, rather than only pass/fail.

---

## 16. Science gaps and roadmap

Ordered by leverage — what must be true for iGeek to be evidence, not a demo.

### 16.1 Determinism seam — release gate (highest priority)

Principle 5 is elevated from an expectation to a **release gate**. For every
world whose Manifest has `determinism == Seeded`, the module's `Core` must run a
determinism check, and the suite must fail if any Seeded world lacks it or fails
it.

Contract: two fresh environments, the same seed, driven by the identical action
sequence for N steps, must yield bit-identical state (not merely equal metrics).
The action sequence is drawn from a fixed seed — not the environments' own RNG —
so the two RNG streams cannot diverge mid-episode.

```cpp
// Required in every Seeded world's 01.Core.hxx.
inline const CHA* Determinism(const CHA* args) {
#if _Seam >= _iGeek<World>Core
  A<World>Env a, b;
  a.ResetSeed(23);  b.ResetSeed(23);
  for (ISC i = 0; i < NSteps; ++i) {
    a.Actions()[0] = b.Actions()[0] = FixedAction(i);  // fixed schedule
    a.StepBatch();  b.StepBatch();
  }
  _Check(memcmp(&a.State(), &b.State(), sizeof(a.State())) == 0);  // bit-identical
  return failures ? "<WORLD>_DETERMINISM_FAIL" : _NilP;
#endif
  return _NilP;
}
```

**Padding trap (to be added).** A raw `memcmp` over a struct false-fails on
uninitialized padding bytes. State / Floor regions must either be
zero-initialized on init/reset (`memset`) so padding bytes are deterministic, or
compared via a canonical packed byte span / deterministic state hash. The state
type must be trivially copyable:

```cpp
static_assert(__is_trivially_copyable(State), "State must be trivially copyable");
// (or std::is_trivially_copyable_v<State> in test code)
```

**Per-env inline PRNG (to be added).** Each environment's Floor slice carries
its own PRNG state (SplitMix64 / PCG / counter-based), derived from
`(base_seed, env_index)`:

```cpp
PRNGState prng = SplitMix64Seed(base_seed + SplitMix64(env_index));
```

Global / static RNGs are banned — they break batch-invariance and reproducibility.

**Batch-invariance check (to be added).** Environment `k` run alone
(`env_count = 1`, seed `S_k`) must produce bit-identical state and rewards to
slot `k` inside a batched run (`env_count = 1024`, same per-env seed `S_k`) under
the same action schedule. This guards against cross-env memory bleed and shared
RNG coupling.

`NSteps` is the world's `max_episode_steps` (or a fixed bound that exercises the
full state transition). The gate is enforced at the release rollup: a table maps
each Seeded world to its determinism check, and a missing entry or a non-`_NilP`
result fails the suite. **To be added** in full; today some worlds (BodyWorld,
Arm2D) carry a determinism check but it is not yet a uniform, enforced gate.

### 16.2 Manifest as the single source of shapes

Every probe, viewer, and evaluation tool obtains observation length, action
count, environment count, action space kind, and dtype exclusively from the
Manifest — in-process from `EnvironmentManifest`, out-of-process from
`EnvironmentManifestPrintJson`. Hand-written numeric sizes are banned.

```cpp
// Correct read path — sizes come from the manifest, never a literal.
const EnvironmentManifest& m = env.Manifest();
ISC obs  = m.observation_count;
ISC act  = m.action_dim;         // (or m.action_count for Discrete)
ISC envs = gym.EnvironmentCount();

// Out-of-process tools parse the JSON, which is the single source:
//   $ python -m igeek probe <world>
//   -> prints EnvironmentManifestPrintJson(&m); every tool reads it.
```

A world change that alters a shape must not silently invalidate a probe and read
as a science result — the probe reads the new shape from the manifest and fails
loudly only if the manifest itself is invalid. **To be added**: a lint/grep gate
that flags numeric observation/action literals in probe and tool code.

### 16.3 Batch size — dynamic, caller-owned slab

`GymEnvMax = 8` is a default, not a cap. `Gym` takes `environment_count` at
construction and lays out a single caller-owned slab from it (§5.2), so
capacity-style audits (hundreds to thousands of parallel environments) run
inside iGeek without an external harness or per-env heap allocations.

```cpp
A<World>Gym gym(params, /*environment_count=*/1024, seed, backing, backing_bytes);
gym.ResetBatch();  // one 64-byte-aligned slab, zero hot-path allocations
```

**To be added**: the `GymSlabLayout` helper, caller-owned backing, and the
replacement of fixed `GymEnvMax` array members with slab regions.

### 16.4 Receipt convention — required on every evaluation

Every evaluation emits a receipt. Minimal JSON:

```json
{
  "protocol_sha256": "<hash of world + metric + stopping rule + config>",
  "world": "armworld2d",
  "policy": "transformer-ppo-defaults",
  "seeds": [23, 47, 89],
  "denominators": {
    "policy_seeds": 1,
    "eval_episodes": 500,
    "steps": 100000,
    "rollouts": 1
  },
  "replay_diff": "<hash of the deterministic replay trace>",
  "sps_sim": 0,
  "bytes_per_env": 0,
  "compiler": "g++ 14.2.0",
  "flags": "-O2",
  "cpu": "...",
  "git_commit": "..."
}
```

Required keys: `protocol_sha256`, `seeds`, `denominators`, `replay_diff`.
Provenance keys (`world`, `policy`, `git_commit`) are recommended. Throughput and
hardware keys (`sps_sim`, `bytes_per_env`, `compiler`, `flags`, `cpu`) are
required for any speed claim (§16.8).

`denominators` **distinguishes training/policy seeds from evaluation episodes**:
500 episodes from 1 policy seed are never reported as `n = 500` independent
training replicates. `protocol_sha256` pins the exact evaluation protocol;
`replay_diff` lets a re-run byte-compare its trace. A number without a receipt is
not a result. **To be added** in full.

### 16.5 Paired comparison — RolloutCompare table + exact McNemar + bootstrap CI

`RolloutCompare` must produce, for two policies A and B on identical seeds:

| metric | A | B | delta (B−A) | n |
|--------|---|---|-------------|---|
| mean return | … | … | … | eval_episodes |
| success rate | … | … | … | eval_episodes |
| mean episode length | … | … | … | eval_episodes |
| per-episode wins | … | … | … | eval_episodes |
| discordant pairs | b | c | — | pairs |
| exact McNemar | — | — | p | pairs |
| mean_return 95% CI (bootstrap) | [lo, hi] | [lo, hi] | — | eval_episodes |

Output schema:

```json
{
  "policy_a": "…",
  "policy_b": "…",
  "seeds": [23, 47, 89],
  "n_episodes": 500,
  "mean_return":         { "a": 0, "b": 0, "delta": 0, "ci_95": [0, 0] },
  "success_rate":        { "a": 0, "b": 0, "delta": 0 },
  "mean_episode_length": { "a": 0, "b": 0, "delta": 0, "ci_95": [0, 0] },
  "per_episode_wins":    { "a": 0, "b": 0, "ties": 0 },
  "discordant_pairs":    { "a_wins": 0, "b_wins": 0 },
  "mcnemar_exact_p": 1.0,
  "low_power_warning": false
}
```

- **Binary outcomes** (success rate, per-episode win/loss): exact McNemar on the
  discordant pairs (`a_wins` vs `b_wins`), two-sided binomial.
- **Continuous metrics** (`mean_return`, `mean_episode_length`): paired bootstrap
  95% CI (and/or paired permutation test) on seed-paired episode deltas.
- **Low-power warning**: when the discordant-pair count is too small for the
  test to have power, `RolloutCompare` emits `low_power_warning = true` rather
  than a misleading p-value.

`RolloutCompare` already exists as a trace diff (matched / flipped / length); the
statistical table above is **to be added**.

### 16.6 BodyWorld seam coverage

Phase 0 (convention + wiring) is done. The remaining work is deepening the
determinism and dynamics seams so BodyWorld is among the strongest-covered
worlds, not the thinnest — it is the world closest to the physical-plausibility
claims, and the canonical `ContinuousBox` test. Concretely: make its determinism
check match §16.1 (padding-safe, per-env PRNG, batch-invariance), and extend the
dynamics checks (contact, center of mass, energy balance) until the coverage
ordering is corrected. **To be added.**

### 16.7 Single headless + visual entry point

One command replaces the 17 per-world Flask servers:

```
python -m igeek list
python -m igeek eval <world> --policy <example|random> --seeds 23 47 89
python -m igeek bench <world>
python -m igeek serve <world> [--agent random|example]
```

(a) `list` enumerates worlds from their Manifests (not a hardcoded table).
(b) `eval` runs a headless evaluation and emits a receipt (§16.4).
(c) `serve` serves the existing Flask viewer, optionally driving a random or
example agent; live state over WebSocket with SSE fallback (§13).
(d) `bench` runs the throughput microbenchmark (§16.8).
**To be added** in full.

### 16.8 Throughput & hardware efficiency protocol

A contiguous zero-stdlib gym must prove its speed empirically. The standard
benchmark (`python -m igeek bench <world>` / C++ bench seam) reports:

- **Raw C++ SPS**: single-thread steps-per-second and multi-thread scaling at
  `env_count = 1, 64, 1024, 4096`, under a fixed/random action schedule.
- **End-to-end Python/DLPack SPS**: zero-copy bridge overhead, quantifying the
  cost of the §5.3 boundary.
- **Memory footprint**: exact `bytes_per_env` and total slab size against the
  cache budget.

**Cache budget (public hardware targets).** L2 per core ~1 MB (AMD Zen 5) to
2–3 MB (Intel P-cores); L3 32–96 MB typical, 128–192 MB on X3D. Targets: keep
`bytes_per_env × active_envs_per_core` well under ~512 KB–1 MB (L2-resident),
and the total slab within L3. At `bytes_per_env` = 4–16 KB, 1024 envs = 4–16 MB
(L3-resident), 4096 envs = 16–64 MB (L3-resident, borderline on smaller parts).

**Coherence.** The 64-byte per-env alignment in §5.2 is exactly what keeps MESI
traffic minimal: each thread's environment range stays Exclusive/Modified on its
owning core, and false-sharing between adjacent environments is avoided. The
bench report notes whether measured SPS was limited by coherence (poor scaling
past a thread count) or by pure compute / L3 capacity.

The evaluation receipt (§16.4) carries `sps_sim`, `bytes_per_env`, and the
build/hardware fingerprint (`compiler`, `flags`, `cpu`, `git_commit`).
**To be added** in full.

### 16.9 Lower-leverage improvements

- `EnvironmentManifestValidate` at build time, failing the build rather than
  warning.
- Enforce the 2D-suffix naming rule in `SyncSeams` (§13), not only in prose.
- `python -m igeek` over WebSocket (§13).
- Pin seam IDs as an ABI now, while still pre-v1.0.
