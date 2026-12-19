# iGeek Engineering Plan

Updated: 2026-12-13.
Scope: Environment/Gym architecture, world construction, and the Slot-based
agent connection model. This plan replaces the 2026-10-29 version.

## 1. Mission and repository boundaries

iGeek is a headless-first C++ environment engine for robotics, vehicle control,
games and scientific computing. Build reproducible Worlds with explicit
physics, contiguous observations/actions and measurable agent behavior.

- iGeek owns environments, simulators, classical reference controllers,
  model-neutral Environment/Gym interfaces, deterministic replay and metrics.
- ASCIICrabs owns abstract typed storage, schemas and Room/Slot primitives.
- CrabsTK owns reusable numerical kernels and concrete OS/device adapters.
- External policies connect through documented observation/action interfaces.
  Keep private model implementations, unpublished research, external codecs,
  internal handoffs, generated binaries, traces, machine-local evidence and
  machine-local paths OUT of this tree.
- External project references are bounded: this tree may cite only CrabsTK,
  SubsecondDb and ASCIICrabs. No other project, programme or product name
  belongs in source, docs, tests, targets or commit messages.
- Quaternion rotation math is ordinary shared robotics infrastructure. Keep
  it available for car, arm and spacecraft attitude/control work; do not
  remove useful public mathematics because another project also uses it.
- Publishing a license or source code is not a confidentiality mechanism.
  Review release contents before publication. LICENSE.md governs this tree;
  dependency licenses and third-party notices require separate review.

## 2. Core architecture: Environment, Gym, Room

### Environment (the base)
- Holds the EnvironmentManifest (the environment contract: name, domain,
  observation/action/reward specs, modality, determinism, seam number).
- Holds a TRoom (the Chinese Room — the state-machine substrate).
- The Room IS the environment: its Floor is inline static memory (no dynamic
  allocation), its Walls hold dynamic data, and its Door Slots (BIn/BOut)
  are the I/O boundary for agents.
- A Terminal is a Slot (Door) on the Room, not its own environment.

### Gym (a collection of Environments)
- Derives from Environment (Gym : public Environment).
- Is-A Environment: a Gym is itself an environment (recursive — a Gym can
  contain a Gym via envs_[GymEnvMax] of Environment*).
- Adds vectorized batch infrastructure: observations_, actions_, rewards_,
  terminals_, action_mask_, env_count_.
- StepBatch()/ResetBatch() drive the batch of contained environments.

### Batch engine (GymSlab + GymBatch)
- GymSlabLayoutCompute turns an EnvironmentManifest into dense, 64-byte
  aligned, stride-1 regions: observations, actions, rewards, terminals,
  truncations, action mask, final observations, per-env RNG, agent→env id and
  world state. Manifest v2 drives agents_per_env and world_state_bytes; a v1
  manifest yields the original one-agent/zero-state layout.
- GymSlab is a non-owning set of views into a caller-owned buffer.
  GymSlabBind rejects null, misaligned and undersized buffers; GymSlabBytes
  reports the exact size. No allocation; every region is DLPack-ready.
- GymBatch is the zero-allocation loop: Init / ResetAll / StepAll over a slab,
  C-style reset/step callbacks, auto-reset on terminal or truncation with the
  terminal observation captured in FinalObservations().
- Per-env randomness is PRNGState from ASCIICrabs seam 19, seeded from
  (base_seed, env_index); env k alone equals slot k in a batch.

### Room (Chinese Room) — the I/O model
- BIn/BOut are the transport-agnostic I/O slots. They can be physically wired
  to SPI (local device) or TCP/UDP (remote agent, SSH/RPC over a pipe).
  No separate "SPI slot" or "TCP slot" types are needed — BIn/BOut IS the
  abstraction; the physical layer is an implementation detail.
- The Room round-robins its Door Slots, reading volatile data from BIn,
  calling Star reducers, and writing results to BOut.
- The manifest is written to a Wall (dynamic memory), NOT the Floor.
  The Floor has no dynamic memory.

### Memory model
- Floor: inline static memory (TDic, 2048 bytes). No dynamic allocation.
  Batch arrays are carved from the Floor via CarveBatchArrays.
- Walls: dynamic memory. The manifest DIC/JSON lives here. Variable-size
  environment state (environments aren't all the same size) uses dynamic
  allocation or one large preallocated block.
- Environments require dynamic memory or one giant block of memory because
  they aren't uniform in size.

## 3. World inventory and status

### Worlds with real dynamics (StepBatch calls physics/logic Step)
- Car2D (Worlds/Car2D/) — ACarGym, TCarControl, 3-action steer
- Arm (Worlds/Arm/) — AArmGym, 2-revolute-joint arm, 2D+3D mixed
- Bike (Worlds/Bike/) — ABikeGym, planar bicycle model
- Pac (Worlds/Pac/) — PacWorldGym, classic Pac-Man
- Sudoku (Worlds/Sudoku/) — ASudokuGym, constraint solver

### Worlds needing work
- Terminal (Worlds/Terminal/) — TermStep() IS wired: TerminalEnvironment.hxx:137
  routes actions through it. What is missing is proof of isolation (the kernel
  and counters are shared by the loop) and a goal-state judge; a command that
  prints output is not proof of success.
- Cards (Worlds/Cards/) — BlackjackGym is STANDALONE (doesn't derive from
  Gym/Environment). Has its own manifest_ + batch interface. Inconsistent
  with the other 6 worlds. Decision: make it derive from Environment for
  consistency, or accept the exception.
- Car2D (Worlds/Car2D/CarGym.hxx:63) — on termination the car is ResetSeed()-ed
  BEFORE CopyObservation(), so the observation published with terminals_[i]=1
  is the next episode's first frame and the true final observation is never
  captured. Needs a pre-reset copy (FinalObservations) before any Gymnasium or
  GAE work depends on it.
- Sudoku (Worlds/Sudoku/SudokuWorld.hxx:247) — rewards match a single solved
  target. Either prove puzzle uniqueness or score against the constraint set,
  otherwise a valid alternative completion is penalised as an error.
- Maze2D, Polygon, Prisoner, Space, Tile — status unverified; need individual
  inspection to confirm whether they have real dynamics or are placeholders.

## 4. Current evidence

Measured 2026-12-13, this session, scratch build dirs outside the tree
(`ig1`, `ig-asan`):

- Clean build, 0 errors, single-TU `_Seams/_Seams.cpp`.
- Release: 334 PASS / 0 FAIL, exit 0, `Unit tests completed successfully! (:-)+=<`.
- ASan + UBSan: 334 PASS / 0 FAIL, exit 0, 0 sanitizer diagnostics.
- Batch-invariance gate (new, `GymEnvTrace` / `GymCaptureEnv` / `GymTraceCompare`
  in GymBatch.h, checks in `_Seams/Gym/05.RandomPolicyAgent.hxx`):
  env 0 at 1 env is word-identical to env 0 at 64 and 1023 envs over 200 steps,
  comparing observation bits, reward bits, both flags and the per-env PRNG word.
  Both falsification probes fire: a single flipped bit and one re-seeded world
  each fail the gate.
- Capture bug found and fixed while building that gate: the snapshot originally
  aliased a 4-byte float through a wider integer (and then through an `IUC`
  array, which is 4 bytes per element). The upper bytes of the "wide" word were
  neighbouring memory, which is why the logged values were
  `0x3F320000` (solo) versus `0x002xxxxx3F320000` (wide) — identical low 32
  bits, contaminated high bits. The capture now uses a union over `IUA`
  (one-byte) elements; Release and ASan agree.
- Training-path fixtures (`PPO.h` + `_Seams/CardsWorld/05.PPO.hxx`): golden
  endings with reward 2, V(s_t) 5, gamma 0.9, next value 7, final value 11
  -> absorbing termination advantage -3.0 / target 2.0, truncation 6.9 / 11.9,
  ordinary boundary 3.3 / 8.3; clipped surrogate 1.5*+1 -> 1.2 and 0.5*-1 -> -0.8;
  clip gate 0 at ratio 1.5, 1 at ratio 1.1. All pass.
- The Cards PPO seam had never been compiled: `05.PPO.hxx` was not included by
  `_Seams/CardsWorld/_Seams.hxx`, and when included it failed to compile because
  a seam function named `PPO` hid the class and `CRABS_COUT` is undefined in that
  TU. So the training path had zero suite coverage — which is how the stale-logit
  and inert-clip defects survived. Now renamed `PpoTest`, compiled and called
  from `Core()`: the toy task trains from 0.0 to 1.0 mean reward in 300 steps and
  the golden fixtures gate (probe: flipping the terminated flag to false turns
  the suite red with `cards_world_ppo_test_failure`).
- Harness hole closed: PacWorld's training checks printed `FAIL ...` but computed
  the printed verdict and the failure counter from two different expressions, so
  a printed FAIL still left `fails == 0` and the seam returned `_NilP`. Both now
  derive from one boolean, and the seam returns a failure string. Probe: forcing
  the boolean false produces `VERIFY_TRAIN_FAILED`, `Error in seam
  pacworld_training_failed`, exit 1.
- IP sweep (Tools/ip_sweep.py, tokens outside the tree): exit 0, zero
  unallowlisted hits. Fault-injection probe exits 1 with path:line.
- Manifest v2 (Draft 7 §3): typed action spaces (Discrete/MultiDiscrete/
  ContinuousBox), observation dtype, agents_per_env and world_state_bytes
  validate field-by-field; a v1 manifest round-trips unchanged.
- GymSlab/GymBatch: 1024 envs x 2 agents = 2048, every view 64-byte aligned and
  inside the caller buffer; misaligned and undersized buffers rejected;
  truncation vs terminal distinguished; auto-reset verified.
- Agent API surface documented: RandomPolicyAgent.h/.hxx, Policy.h,
  LinearPolicy.hxx, PPO.h/.hxx, loop contract in README.md.

## 5. Open work (priority order)

### P0a: Training-path correctness (measured defects, corrected path opt-in)
`PPO::SetCorrectedTraining(true)` selects the corrected path; default is the
legacy path so recorded runs stay reproducible. What the corrected path changes:
1. Ending flags are read from transition t, not from row t+1 (the slab
   auto-resets, so row t+1 is already the next episode).
2. Horizon boundary bootstraps from V(s_T) instead of zero.
3. Value targets stay on the raw-return scale; only the POLICY advantage is
   normalised. Legacy overwrote the target with the normalised advantage.
4. Logits/values are recomputed from the current weights each epoch, so the
   ratio and the two-sided clip are live. Legacy fed the stored behaviour logits,
   which forces ratio == 1 and makes clipping inert.
5. Truncation bootstraps and cuts GAE without being scored as death — the maths
   is in place, but Gym (as opposed to GymBatch/GymSlab) exposes no Truncated()
   accessor, so PPO over Gym cannot yet observe a time limit. Add the accessor
   before claiming truncation handling.
RESOLVED (2026-12-13, four-run ablation + two follow-ups, all probes in
`_Agent/`, results in `_Agent/ppo_ablation*.txt`):
- Clip is not the cause. Corrected with clip disabled fails exactly like
  corrected with clip 0.2 (toy 4-action, optimum +1.0, 400 rollouts, 3 seeds:
  0.500 both).
- Epoch count interacts with ROLLOUT SIZE, not with the surrogate. Toy at N=8
  (horizon 1 x batch 8): e4 fails, e1 learns. Same toy at N=32/128: e4 learns.
  Multi-epoch on a handful of on-policy samples saturates the softmax onto a
  stale batch; that is overfitting, not a broken epoch loop.
- The PacWorld collapse was a real bug, and not in PPO: with corrected mode the
  value target stays on the raw-return scale (defect 3 above), PacWorld returns
  reach ~1e3 (bonus +500), and a plain 2*(v-ret) gradient at lr 0.1 sent W_v to
  +inf within 50 rollouts. Instrumented trace: val=+5.0e3 at r50, then inf, then
  NaN; greedy reward pinned at -0.1 (always "Stay"). Legacy never showed it
  because its value target was the normalised advantage - the defect was
  accidentally acting as a return normaliser.
- Fix 1: Huber clamp on the critic error (|miss| <= 10) in
  `TLinearPolicy::Backward`. Corrected e2 on PacWorld now holds +62.4 instead of
  NaN; corrected e1 reaches +64.9.
- Fix 2: `TLinearPolicy::Forward` built the lazy weights with the literal 12345,
  so EVERY policy in the tree started from the same weights and "seed 11 vs 12"
  was the same run twice. It now builds from the constructor seed. Verified:
  seed 11 and seed 12 produce different logits.
- Consequence of fix 2: two seam fixtures had been passing only because their
  start was lucky. Cards' toy measured "before" after 20 warm-up TrainSteps and
  with sampled actions (r0 came back +1.0, so r1 > r0 was unsatisfiable); it now
  measures greedily before training (0.0 -> 1.0) and fails if the start is
  already optimal. PacWorld's linear-learns used seed 11, which starts at the
  maze ceiling (+64.9); it now uses seed 1 (-0.1 -> +65.5) and rejects a start
  above 5.0.
Standing rule: corrected mode stays opt-in until a learning result is quoted
with rollout size, seed, and the value-target scale — the three things that
turned out to matter. Suite after these fixes: 334 PASS / 0 FAIL in Release and
ASan, 0 sanitizer diagnostics.
Dead knobs (setters that nothing reads): `SetEntropyCoef`, `SetValueCoef`,
`SetVfClipEps`. The Cards PPO seam calls SetEntropyCoef(0.01f) believing it adds
an entropy bonus; `UpdatePolicy` never reads `ent_coef_`, `vf_coef_` or
`vf_clip_eps_`. Either wire them or delete them — a knob that silently does
nothing is worse than a missing feature.

### P0b: Build out the environments
1. Terminal: TermStep() is wired; next is an isolation proof (shared kernel and
   counters), a goal-state judge and a repeated-output test. A command that
   prints output is not proof of success.
2. Car2D: capture the pre-reset observation before ResetSeed() at terminal
   (CarGym.hxx:63), and publish it as the final observation.
3. Sudoku: prove puzzle uniqueness or score against the constraint set instead
   of one solved target.
4. Blackjack: decide standalone vs Environment-derivation. If deriving,
   refactor to : public Environment like the other 6.
5. Verify Maze2D, Polygon, Prisoner, Space, Tile: do they have real
   dynamics or are they placeholders?

### P1: Manifest on a Wall
- EnvironmentManifestDump/Load (Floor TList serialization) has ZERO callers.
- The manifest must be written to a Wall (dynamic memory), not the Floor.
- A joining agent reads the manifest from the Wall to learn the environment
  contract before connecting.

### P2: BIn/BOut physical wiring
- BIn/BOut are transport-agnostic. Document how they map to:
  - SPI (local device: GPIO, bit-bang, or hardware SPI peripheral)
  - TCP/UDP (remote agent: socket pair, SSH tunnel, or RPC over a pipe)
- No new Slot types needed — the existing BIn/BOut abstraction handles both.

### P3: Release hygiene
- Label each World's README as tested headless, simulation-only, experimental
  or legacy, with an actual build entry point and measured limitations.
- Review stale graphics dependencies, source-header attribution, licenses.
- Keep compiled binaries, generated traces, machine-local evidence out of
  release payloads.

### P4: Champion-release plan (10 measurable bars)

Working plan, in dependency order. Owners are lanes, not individuals.

Phase 0 — foundation (in progress)
- Three-repo clean-first Release + ASan green. Current: iGeek 334 PASS / 0 FAIL
  Release and ASan, 0 sanitizer diagnostics; ASCIICrabs and the four world
  check binaries green.
- CrabsTK: generator emits package include + `namespace CTK` fence +
  `using namespace ::_; using namespace ::CTK::<Mod>;`; Data module builds and
  runs green. Residual modules (IPC ownership, Plot wiring, Forms cast, Code
  gate, Web assertions, JSX escape) taken from the recorded error list.
- Spec batches land: Status front-matter, link repairs, canonical Types.md,
  Slabs.md, EnvironmentManifest.md, Telemetry.md.
- Public-surface sweep green except the known seam-gating word collision in
  design prose (a confidentiality token collides with an ordinary English word)
  and the pending `_Agent/` removals. Captain executes the removals; agents
  never do.

Phase 1 — public one-command surface
- C ABI (`GymAbi.h` + shared-object target) over the locked slab layout, with
  zero-copy region getters. Shape: one opaque batch handle; version/capabilities,
  size query, bind, manifest, region lookup by id (dtype, lanes, rank, shape,
  element strides, storage extent, device, access, epoch), reset, step, last
  error, close. Explicit C linkage, status codes, overflow/alignment/capacity/
  non-overlap validation, and a pure-C consumer in the suite.
- DLPack export on a lease, not a bare pointer: a fresh managed descriptor per
  export with a real deleter, consumed once; a synchronous borrow view valid
  until the next mutation for collectors; an explicit snapshot when the caller
  cannot promise a lifetime. Close blocks new work and waits for leases or
  returns busy. Never free storage behind a consumer. Test double export, late
  delete, unconsumed capsule, close-while-leased and blocked writer.
- `python -m igeek list / eval / bench / serve`; `serve` decouples viewer frame
  rate from sim step rate (WebSocket, SSE fallback). Unsupported sizes fail
  explicitly; a stub never emits a success receipt.
- Non-random example agent with official PPO defaults, plus a classical/PD
  controller for ContinuousBox worlds.
- Receipt emitter (Puff + Ryu JSON): protocol_sha256, seeds,
  denominators.policy_seeds vs eval_episodes, replay_diff, sps_sim,
  bytes_per_env, compiler flags, commit, dirty state, adapter mode.
- Fresh-clone quickstart verified with network disabled after clone.

Phase 1b — Gymnasium interoperability (adapter, not emulation)
- iGeek is not a Gymnasium environment and must not claim to be. It is a
  contiguous, zero-copy, bit-reproducible C++ gym whose layout is its ABI.
- Ship a thin Python adapter `GymnasiumIGeekEnv` that owns or borrows the slab
  through the C ABI/DLPack, builds `observation_space`/`action_space` from the
  manifest, and returns the 5-tuple `(obs, reward, terminated, truncated, info)`.
- It emulates `AutoresetMode.SAME_STEP` (auto-reset is inside the terminal step;
  no zero-reward reset step, no caller-held mask) and documents that views are
  invalidated by the next step.
- Pre-reset observation goes to `info["final_obs"]` with the `_final_obs`
  validity mask (the current Farama contract); keep `final_observation` as a
  versioned alias. Episode metrics stream separately and never ride inside the
  reward.
- Read-only views are not frozen memory: they stop some consumer writes but do
  not stop the producer reusing the buffer. Provide a safe adapter that
  materialises returned values (retained observations, rewards, flags, masks,
  ending rows) and a borrowed mode for collectors that copy history before the
  next write. Limit zero-copy claims to the boundary actually verified, and
  report adapter overhead separately.
- Do not satisfy `check_env`'s fresh-object rule by copying: that check exists to
  catch silent buffer reuse, and copying would destroy the zero-copy path.
- Verification: adapter under `SyncVectorEnv` and in a direct loop; flags must
  match the slab, `final_observation` must be the pre-reset observation, and the
  receipt must record adapter-vs-native so published numbers never mix the two.
- README wording: "Gymnasium adapter available" — never
  "Gymnasium-compatible" without the note on memory and autoreset differences.

Phase 2 — determinism as a gate (largely landed)
- PRNG identity invariant `PRNGSeed(s, base, 0) == base` asserted for every
  Seeded world. Landed.
- Batch-invariance gate: env 0 alone is bit-identical to env 0 inside a batch of
  64 and 1023 envs over 200 steps. Landed (8 checks).
- Falsification probes: a single flipped bit and one re-seeded world each fail
  the gate. Landed.
- Next: compare a poisoned twin rather than only slots 0/64/1023; add 1, 63, 65,
  127, 128 and 4096; cover both flags, action masks, final observations, agent→
  env ids and world state; poison padding and guard bytes so an overwrite of a
  neighbouring region is caught even when env 0's visible row is unchanged.
  A whole-slab hash cannot compare different batch lengths — use canonical
  per-step hashes plus field-level first differences.
- `-fno-fast-math -ffp-contract=off` recorded in every receipt.

Phase 3 — honest comparison and throughput
- RolloutCompare: exact McNemar on paired binaries, paired bootstrap 95% CI,
  low_power_warning below 10 discordant pairs, pseudo-replication guard so one
  policy seed is never reported as N independent replicates. Landed; 20 checks.
- Reporting rule: 500 paired episodes from one checkpoint pair are within-pair
  results. No across-training interval is estimable from one seed; independent
  training replicates are required for a training claim, and shared jobs need a
  crossed/cluster-aware analysis. Low-power flags are warnings, not a sample
  size calculation.
- Cross-check the exact binomial against a trusted offline reference at large
  discordant counts, balanced and extreme tails, and underflow.
- Throughput receipts at env_count = 1 / 64 / 1024 / 4096 against measured
  cache budgets, same receipt fingerprint.
- One worked end-to-end comparison example.

Phase 4 — world completeness and naming
- Viewer-only worlds (ExoArena, Car, Bando) promoted or labelled ViewerDemo in
  the manifest and README.
- 2D/3D naming convention enforced in the generator.
- Remaining per-world `_Seams.cpp` entry TUs generated, not hand-written.
- BodyWorld/BandoWorld shapes live only in the manifest.
- Seam parity: regenerate in a clean temporary directory from pinned inputs and
  compare bytes to the checked-in outputs; independently enumerate the numbered
  seams and compare the ordered identities to the YAML, to the header constants
  and to the runtime registration record. Include the generator version and
  inputs in the receipt; reject duplicates, missing suites, gaps outside the
  documented reservations and an empty run; mutate one of each deliberately.
  Numbered seam files stay user-owned.
- Licensing: the current LICENSE restricts commercial use and contains broad
  improvement-donation terms. Marketing says "source-available" while that
  holds; any change needs the rights holder, not an agent. (Captain decision.)

Phase 5 — publication
- Captain executes removals and any authorized history scrub; final matrix
  (three repos, Release + ASan, IP sweep) on the published tree.
- Tag; release notes state the accepted Terminal constant reward, the deferred
  native Gaussian head, ViewerDemo labelling, and that seam IDs may renumber
  pre-tag.

Deferred to v1.1: native continuous Gaussian PPO head, shipped checkpoints,
CUDA-graph/async extensions, Terminal reward shaping, manifest Dump/Load
callers, seam-24 TTestTree dispatch, PRNGState split into Prng.h.

Daily rules: g++ 14.2.0 + cmake 3.31.6, `-std=gnu++23 -fno-fast-math
-ffp-contract=off`; clean-first after header edits; Release and ASan after every
milestone; shapes from the manifest only; no private research names, agent
handles or design-draft prose in tracked files; no git writes from agents.

Harness rule: a check that prints FAIL must make the seam return non-zero, and
the printed verdict and the failure counter must come from ONE expression. Two
seams failed this: PacWorld printed FAIL while incrementing nothing (exit 0), and
the Cards PPO seam was never compiled at all because its function name hid the
class it tested. A green headline over an uncompiled seam is worse than a red
one. When adding a check, prove it fails: mutate the condition, watch the suite
go red, then revert.
Corollary: the PASS count is not a coverage number. Wiring the whole PPO seam in
left the total at 334 because those checks print no PASS line; only a probe of
the binary (its failure string) showed the seam had been dead. A gate that counts
lines cannot tell a suite that grew from one that never ran.

## 6. Engineering and verification contract

- C++23; ASCIICrabs types only (NO C++ standard library — "their code is
  dogshit"); functional casts IUD(x)/ISC(x); Uniprinter for strings.
- Chimera+ naming: immutable→CamelCase, mutable→lower_snake_case; _D suffix
  = default type macros; _P = bare params, _A = typename decl lists.
- No trailing const on member functions. No const refs.
- 2-space indent; .h/.hpp/.hxx module conventions.
- Fixed-capacity/preallocated contiguous buffers for hot paths; dynamic
  memory for variable-size state (Walls, not Floor).
- No VLAs, no C++ standard containers, no heap allocation in simulation ticks.
- Write a failing behavior test first, fix the smallest owned scope, then run
  Release, relevant sanitizers, deterministic replay and affected consumers.
- Measure with ClockNowFPD() and 64-bit counters. Report setup/IO scope,
  control frames, physics substeps, simulated time, wall time and batch size.

## 7. Build entry points

Single-TU build (current):
    cd _Seams
    cmake -S . -B build
    cmake --build build          # or --clean-first for full verify
    ./build/iGeek                # full suite; look for "Unit tests completed"

The _Seams/_Seams.cpp rollup is the only compiled translation unit. All world
sources are #included from it via the seam table.

## 8. Publish hygiene (M0)

- The publish set is exactly `git ls-files --cached --others --exclude-standard`.
  Never `git add -A`; triage by evidence, not guesswork.
- An untracked file belongs in the publish set when the green suite compiles it.
  Run `g++ -MM` on `_Seams/_Seams.cpp` with the build's include paths and stage
  every untracked header the graph names (currently `GymBatch.h`, `GymSlab.h`).
- `Docs/` and `_Agent/` are gitignored. Internal checklists live in `Docs/`
  (`Docs/PUBLISH_CHECKLIST.md`); handoffs live in `_Agent/`. Neither publishes.
- `Tools/ip_sweep.py` is the token gate. Token and allowlist files live outside
  the tree (`~/.config/igeek-ipsweep/`). The fault-injection probe must exit 1
  with `path:line`; the repository must exit 0.
- A single `*` in `.gitignore` does not cross `/`: use `**/` for nested paths.
  A pattern that silently stops matching exposes dev files to the publish set.
  `.gitignore` also does not untrack a file already in HEAD; audit both tracked
  and ignored files with the sweep before publishing.
- Renaming or deleting a world is authorized only with a 1:1 old-to-new map and
  a green suite; never restore a deleted file from git.

## 9. Coordination and change discipline

- The coordinator is the sole editor of this plan.
- Preserve dirty/untracked work. No commits, pushes, resets, stashes, branch
  changes, blanket reverts or deletion without explicit human authorization.
- Read root/nested AGENTS.md and actual API definitions before implementation.
- Check live Git state; old branch names and completion messages are not proof.
- If a board record is explicitly requested, always target board `astarship`.
  Keep task bodies public-safe; a card is not evidence that work executed.
- Agent files: max 3 per agent (Task/Report/Context). One Report file, no
  numbered per-task. Reports = drafts → Papers/.

## 10. Key file map

- Environment.h/.hxx — base env: manifest_ + room_ + accessors
- Gym.h — Gym : public Environment; batch arrays
- GymSlabLayout.h / GymSlab.h — manifest→region layout; non-owning views
- GymBatch.h — zero-allocation slab batch loop (reset/step, auto-reset, PRNG);
  GymEnvTrace / GymCaptureEnv / GymTraceCompare are the bitwise invariance gate
- PPO.h / PPO.hxx — GAE + clipped PPO; PpoGaeOneStep, PpoRatio,
  PpoClippedSurrogate and PpoClipGate are the fixture-pinned maths;
  SetCorrectedTraining selects the corrected path
- EnvironmentManifest.h/.hxx — POD manifest (17 fields, observation_count),
  Validate/ToDic/DicTo/PrintJson/Dump/Load
- Worlds/<World>/ — the 20 world dirs on disk (sources)
- _Seams/<Module>/ — seam test units: 20 module dirs plus Core/Gym/Classical.
  Module names can lag world renames (BikeWorld↔Worlds/Bike, MazeWorld↔
  Worlds/Maze2D, DroneWorld2D↔Worlds/Bando2D); do not assume a 1:1 name map.
- _Seams/_Seams.cpp — rollup + seam table
- ASCIICrabs/Room.hpp — TRoom (Chinese Room), ROM_D, CRState, Slot/Door model
- ASCIICrabs/Clock.h/.hxx — ClockNowFPD

## 11. Conventions / user preferences

- No C++ standard library — ASCIICrabs only
- No trailing const on member functions; no const refs
- Chimera+ naming (see section 6)
- User dislikes Git; agent does not own git state; never restore deleted files
- User wants concise, non-hype answers; communication via code and proof
- Check in code frequently (user: agents cause dumpster fires)
- User's son is David. Never address the user as David.
