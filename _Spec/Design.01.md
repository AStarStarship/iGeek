# iGeek — Design Document

Version: .01
Date: 2026-12-12
Author: AStarship fleet (LM lane)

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

---

## 2. Design principles

These are the "why" behind every structural choice. They are non-negotiable
and precede any particular world or algorithm.

1. **No standard library.** The core compiles against ASCIICrabs and CrabsTK
   only. Fixed-size arrays replace `std::vector`; the toolkit supplies strings,
   rooms, dictionaries, and math. This is a constraint and a feature: it keeps
   every allocation visible and every buffer contiguous.

2. **Contiguous, data-driven state.** The environment's state is not an object
   graph scattered across the heap; it is a contiguous block (the Room's Floor)
   from which the batch arrays are carved. Vectorization is a memory-layout
   decision, not a threading abstraction.

3. **The Chinese Room is the environment.** A world is a `Room`; its `Floor` is
   the inline state substrate; the `EnvironmentManifest` is the contract written
   into the Room that a joining agent reads. The agent talks to the Room through
   door-slot messages. There is no "simulation" separate from the "Room" — they
   are one.

4. **Every environment declares a contract.** An environment is not complete
   until its `EnvironmentManifest` (observation/action sizes, reward range,
   determinism, episode length, seam number) is valid and seam-tested.

5. **Determinism by seed.** Identical seed + identical action sequence gives
   bit-identical state. Every world is expected to pass a determinism seam check.

6. **One uniform agent loop.** `ResetBatch → observe → write actions →
   StepBatch → read rewards/terminals`, repeated. A random agent and a learned
   PPO policy both plug into the same `Gym` surface.

7. **Seam-numbered verification.** Every module owns a contiguous slice of a
   single global seam numbering; the full tree compiles into one translation
   unit and every gate is `#if _Seam >= N`. There is no silent "compiles but
   untested" state.

---

## 3. Layered architecture

```
┌─────────────────────────────────────────────────────────┐
│  Worlds/           (Arm, Car2D, Pac, Terminal, BodyWorld…) │
│   one Environment subclass + Manifest + seam test each     │
├─────────────────────────────────────────────────────────┤
│  iGeek core        (Gym, Policy, PPO, Agent, Tensor,      │
│                     Metrics, RolloutCompare, JobQueue)     │
├─────────────────────────────────────────────────────────┤
│  CrabsTK           (math, geometry, Exo render, Floor)    │
├─────────────────────────────────────────────────────────┤
│  ASCIICrabs        (containers, strings, Room, Dic, …)     │
└─────────────────────────────────────────────────────────┘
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
memory block; the vectorized batch arrays (observation/action/reward/terminal/
action-mask) are carved out of it. The manifest is serialized into the Floor as
ASCII tuples (`EnvironmentManifestDump`), so the "what is in this Room" contract
is itself contiguous data in the Room, not an external YAML file.

Door slots (`TBIn`/`TBOut`, round-robined by `Room`) are how a terminal or other
interface attaches to an existing Room without becoming a new environment — a
`TerminalKernel` is a Star reducer on a Slot, not a separate `Environment`
subclass.

### 4.3 EnvironmentManifest

A fixed-size 17-field POD (`EnvironmentManifest.h`) describing one environment:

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

### 4.4 Gym (the vectorized batch loop)

`Gym` (`Gym.h`) `public`-inherits `Environment` and adds a fixed batch of
parallel environments (`GymEnvMax = 8`). It owns **five flat arrays**:

- `observations_`  — `[env_count][observation_len]`  (`FPC`)
- `actions_`       — `[env_count]`                    (`ISC`, policy writes)
- `rewards_`       — `[env_count]`                    (`FPC`)
- `terminals_`     — `[env_count]`                    (`FPC`)
- `action_mask_`   — `[env_count][action_count]`      (`FPC`)

The loop is one uniform contract:

```cpp
gym.ResetBatch();
while (!done) {
  // read gym.Observations() and gym.ActionMask()
  gym.Actions()[env] = ...;   // one action per env
  gym.StepBatch();
  // read gym.Rewards() and gym.Terminals()
}
```

Ownership rule: the five arrays are allocated by the subclass and freed by it;
the base `Gym` never allocates or frees them. The policy writes `actions_`; the
Gym writes the other four after `StepBatch`.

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

### 4.6 PPO (the training loop)

`PPO` (`PPO.h`) is a CPU, no-stdlib mirror of a fused clipped-PPO kernel:
clipped policy loss, value-clip (vf-clip), entropy bonus, GAE advantages. The
rollout buffer is preallocated at init (`[horizon·env_count]` rows) and freed at
close. One `TrainStep()` collects a rollout then runs `epochs` update epochs.
Hyperparameters: gamma, lambda, clip_eps, vf_clip_eps, entropy coef, value coef.

### 4.7 Agent (the agent side)

`Agent` / `AgentSlot` / `AgentState` scaffold the multi-agent case: an agent is
an `Agent` with a slot into a Room, carrying an `AgentState`. The canonical
single-agent example is `RandomPolicyAgent.h/.hxx`, which samples a uniform
legal action every step — copy it and swap the sampling to build a new agent.

---

## 5. Data layout (contiguous batch)

The entire batch is flat, 1-D, indexed `[env * feature + i]`. There are no
per-env objects, no `std::vector`, no indirection. This is the property that
makes the loop a candidate for a single fused kernel: the five arrays are one
contiguous slab, and both the policy and the gym read/write it in place.

---

## 6. The seam test system

- `_Seams/` is the root; each module owns a `_Seams.yaml` listing exactly its
  `.hxx` units, and `01.Core.hxx` / `02.Release.hxx` carry the tests.
- `_Seams.cpp` is a **single translation unit** that `#define`s a contiguous
  global numbering (`_iGeekCore … _iGeekRelease`), includes every module's
  `_Seams.hxx`, and runs the whole tree via `TTestTree<…>`.
- Every gate is `#if _Seam >= _iGeek<World>Core` / `Release`; the module's
  `_Seams.hxx` dispatches to `Core` below its release seam and `Release` at or
  above it.
- The numbering is derived from module order in the root `_Seams.yaml` and must
  stay in lockstep with `_Seams.cpp`'s include order (the generator
  `SyncSeams.py` is absent, so both are hand-maintained — a known hazard).

---

## 7. The world model

A world is, at minimum:

1. an `Environment` subclass with a valid `EnvironmentManifest`;
2. a seam module under `_Seams/<Module>/` with `01.Core.hxx` and
   `02.Release.hxx` (core physics/contract checks + a release acceptance run);
3. a browser viewer (Flask server, and optionally a WebGL/WASM demo).

Examples of the range:

- **Terminal** — a text TUI world; a `TerminalKernel` Star reducer on a Room
  Slot; fully manifest- and seam-tested (the release module).
- **BodyWorld** — a sagittal 7-body biped (`BodyState`, `BodyFk`, `BodyMass`,
  `BodyCom`, `BodyStep`, `ABodyEnv`); seam tests check forward kinematics,
  dynamics consistency, free fall, ground contact, determinism, and the manifest.

---

## 8. Extensibility

**Adding a world:** subclass `Environment`, fill a 17-field `Manifest`, add a
`_Seams/<Module>/` seam module, and register the module in `_Seams.cpp` (define
its seam numbers, `#include` its `_Seams.hxx`, add it to `TTestTree`), then add a
Flask viewer.

**Adding an agent:** copy `RandomPolicyAgent.h/.hxx` and swap the sampling, or
implement `Policy` and drive it with `PPO`.

---

## 9. Browser viewers

Every world ships a Flask LAN server (ports 6000–6016, one shared password via
`~/igeek.env`). The simulation runs headless; the server serves the world's
state to a browser. Three viewers use `flask-socketio`; the rest plain Flask.
`Worlds/Terminal/WebGL/` additionally carries a WASM/WebGL demo — the CrabsTK/Exo
renderer compiled to WebAssembly, proving "iGeek renders, WebGL displays".

---

## 10. Naming and conventions (Chimera+)

Immutable → `CamelCase`; mutable → `lower_snake_case`; types are short CAPS
width codes (`CHA`, `ISC`, `IUD`, `BOL`, `FPC`, `FPD`); structs are `CamelCase`
with `T`/`A` prefixes; functions `CamelCase` with `_NC`/`C` markers; locals
`snake_case`; everything in `namespace _` (or `namespace iGeek`). The name tells
the kind, width, and mutability before you read the body. See `__ChimeraPlus.md`.

---

## 11. World inventory (at this revision)

C++ Gym worlds (17): Tile, Typing, Car2D, Pac, Cards, Space, Bike, Boat, Arm2D,
Bando2D, Arm, Terminal, Maze2D, Sudoku, Prisoner, Polygon, BodyWorld.

Viewer/WebGL-only (no C++ `Environment` yet): ExoArena, Car, Bando.

Maturity is intentionally uneven — the design document defines the target shape;
not every world has reached it.

---

## 12. Recorded design decisions

- **Standalone `Environment`** (not `TRoom`-derived) — upstream `TRoom` bugs;
  Operand role opt-in per world (§4.1).
- **Scalar `FPC` reward per step** — matches the fused-kernel `Agent.rewards`
  and the single-scalar-reward decision; multi-metric episode data streams
  separately, not through `EnvironmentReward`.
- **Manifest in the Room, not a YAML** — the contract is contiguous typed data
  in the Floor, readable by a joining agent without a filesystem.
- **`GymEnvMax = 8`** — a console default; raise for wider vectorization.
- **Single-TU seam rollup** — one `.cpp` = one `.exe`; the seam tree and the
  include order are the source of truth for the global numbering.

---

## 13. Open design questions

1. Seam-ID stability under world rename — are seam IDs an ABI to pin, or is
   pre-first-release the right window to renumber?
2. Central `_Seams/` vs co-located seam tests for a public monorepo.
3. Whether the three viewer-only worlds (ExoArena, Car, Bando) become full Gym
   environments or are relabeled as viewer demos.
4. The explicit 2D/3D world-naming convention (Arm/Arm2D, Car/Car2D,
   Bando/Bando2D, but Maze2D and Boat).
