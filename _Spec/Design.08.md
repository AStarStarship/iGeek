# iGeek — Design Document

Version: .08 — Champion-Gym Criteria and Evidence
Date: 2026-12-13
Repository: https://github.com/AStarStarship/iGeek
Status: internal — working draft, supersedes nothing; .07 remains the v1.0 publish freeze

---

Draft .07 froze the v1.0 implementation and publishing contract. This draft adds
the ten measurable bars that make the gym defensible on its merits, states what
each bar requires of the code, and records the measured status of each one as of
this date. A bar is marked met only when a run in this tree produced the number
cited for it; anything else is marked open.

---

## 1. Data layout is the ABI

One caller-owned, 64-byte-aligned buffer per batch, ten regions, each base
rounded up by `GymSlabAlign64()`:

```
observations, actions, rewards, terminated, truncated, action_mask,
final_obs, rng, agent_env_id, world_state
```

Every region is dense and stride-1 structure-of-arrays, so a tensor consumer can
wrap it without a copy. `terminated` and `truncated` are one byte per
environment (`IUA`), which is what makes 64 environments exactly one cache line.

Enforced in `GymSlabLayout.h`, not merely documented:

- `static_assert(sizeof(IUA) == 1)`
- `static_assert(sizeof(BOL) == 1, ...)`
- `GymSlabAlign64` self-checks at 0, 1 and 63 bytes

A typedef drift breaks the build instead of silently re-sizing the slab.

Status: layout locked and tested. Zero-copy *export* is open — the slab is
bindable and the getters return raw region pointers, but there is no `GymAbi.h`,
no shared-object target and no DLPack descriptor yet. Until those exist,
zero-copy is a property of the layout, not of the public interface.

---

## 2. Termination, truncation, auto-reset

`terminated` is absorbing and takes a GAE bootstrap of 0; `truncated` is a time
limit and takes `V(final_obs)`. Auto-reset writes the pre-reset observation into
`final_obs` before resetting, so a value target is never corrupted by an episode
hitting `max_episode_steps`.

Status: mechanism present — distinct `terminated_offset`, `truncated_offset`
and `final_obs_offset` regions with `Terminated()`, `Truncated()` and
`FinalObservations()` accessors, and in-place auto-reset in the batch loop. The
gap is proof: no test asserts identical returns and identical bootstrap values
under N=1 and N=1024.

---

## 3. Determinism as a gate

Contract:

- per-environment SplitMix64 with the identity invariant
  `PRNGSeed(s, base, 0) == base`;
- batch-invariance — env 0 alone is bit-identical to env 0 inside a batch of
  1024, including across 64-env chunk boundaries;
- padding-safe state comparison (trivially copyable, poison/verify);
- deterministic builds (`-fno-fast-math -ffp-contract=off`) recorded in every
  receipt;
- falsification: flipping one bit, or dropping one Seeded world, must make the
  suite exit non-zero.

Status: construction holds — one SplitMix64 seeded by `(seed_, env_index)`, and
the reset path re-seeds per environment instead of threading shared state. The
gate is open: no batch-invariance test and no falsification probe. Construction
is not evidence; this is the largest remaining hole.

---

## 4. Manifest-driven shapes

`EnvironmentManifest` is the single source of truth for observation dtype,
action-space kind, action dim/nvec, bounds, agents per environment and
`world_state_bytes`. Changing a shape changes the slab layout with no code
change in the agent loop.

Status: met for the layout — `GymSlabLayoutCompute(m, env_count)` derives every
offset from the manifest, and `Validate()` gates a world's manifest. Open: the
manifest does not yet reach a joining agent through the Room; the Dump/Load path
has no callers.

---

## 5. Honest paired comparison

Two rollouts on the same seeds are paired data, not two independent samples, so
the comparison layer reports:

- exact McNemar on paired binary outcomes, using only the discordant pairs;
- paired bootstrap 95% percentile CI on per-episode differences, with a
  recorded seed so the interval replays;
- `low_power` when there are fewer than 10 discordant pairs (McNemar) or fewer
  than 10 pairs / all deltas identical (bootstrap);
- a pseudo-replication guard: one policy seed behind 500 episodes is reported as
  1 independent unit, never as n = 500.

Implementation in `RolloutCompare.h/.hxx`:

```cpp
struct McNemarResult { IUD both_true, a_only, b_only, both_false;
                       IUD discordant; FPD p_value; BOL low_power; };
struct PairedDelta   { IUD n; FPD mean, ci_low, ci_high;
                       IUD resamples, seed; BOL low_power; };
struct PairedDesign  { IUD paired_units, independent_units;
                       BOL pseudo_replication; };
```

The exact two-sided binomial tail is accumulated as unscaled binomial weights in
long double, then halved `m` times — exact in binary floating point. No log, exp
or libm is needed and no third-party statistics code is pulled in. The bootstrap
draws SplitMix64 from the caller's seed, so a receipt recording the seed can be
replayed.

Status: met. Twenty checks pass in the Gym seam, including `p = 1/512` exactly
for 10 discordant pairs, clamping at 1.0 for balanced discordance, deterministic
CI reproduction, the CI bracketing the mean, and the pseudo-replication guard.

---

## 6. Cache-aware execution

64-environment thread partitioning so the one-byte flag regions occupy exactly
one cache line per worker, with no false sharing on the hot path and a documented
relationship between slab size, cache hierarchy and measured steps per second.

Status: partitioning exists and follows from the layout (64 x 1 B = 64 B). The
documentation and the throughput receipt at env_count = 1/64/1024/4096 are open.

---

## 6b. Gymnasium interoperability

iGeek is not a Gymnasium environment and must not pretend to be one. Gymnasium is
a Python object-oriented API with its own spaces, vectorization model and
autoreset modes; iGeek is a contiguous, zero-copy, bit-reproducible C++ gym whose
data layout is also its ABI. The two interoperate through an explicit adapter
only. Treating them as drop-in compatible would destroy the properties that make
iGeek distinct.

Where they already agree:

- terminated vs truncated: Gymnasium's post-v0.26 `(obs, reward, terminated,
  truncated, info)` matches the slab's separate 1-byte flags and the exact GAE
  rule (terminated -> 0, truncated -> V(final_obs));
- vectorized step shape: `VectorEnv.step` returns batched pieces, and
  `StepBatch` writes the same pieces into dense stride-1 regions;
- action spaces: `Discrete`, `MultiDiscrete`, `Box` map onto manifest
  `action_space_kind` with `action_nvec` / `action_low` / `action_high`;
- observation dtypes: NumPy dtypes map through the locked DTB codes.

Where they must stay divergent:

- autoreset timing: iGeek resets in place inside the terminal step, copies the
  pre-reset observation into `final_observations_`, and never returns a
  zero-reward reset step or requires a caller-held mask — closest to
  `AutoresetMode.SAME_STEP`, not identical to it;
- memory model: no copy on the hot path, and `final_observations_` is a
  first-class region rather than a Python dict entry, so any reference to the
  previous observation is invalidated by the next step;
- info channel: the published surface is the slab plus a schema-valid receipt;
  multi-metric episode data streams separately and never rides in the reward;
- seeding: per-environment SplitMix64 with the identity invariant and the
  N=1 vs N=1024 gate is stricter than NumPy's per-env RNG, so an adapter must
  not reseed per reset or route randomness through NumPy;
- spaces as objects: flattening and sampling belong to the adapter or the agent,
  never to the C++ core.

Adapter contract (`GymnasiumIGeekEnv`, v1.0):

- owns or borrows the slab through the C ABI/DLPack;
- builds `observation_space` and `action_space` from the manifest;
- `reset`/`step` call the C ABI and wrap returned views as NumPy arrays,
  zero-copy where possible;
- returns the 5-tuple and puts the pre-reset observation in
  `info["final_observation"]` when either flag is set;
- documents SAME_STEP emulation and view invalidation.

Do not model the C++ `Environment` on `gymnasium.Env`, do not add Python
allocations or copies to the step path to satisfy `check_env` (that checker
exists to catch silent buffer reuse), and do not claim compatibility without the
adapter and the memory/autoreset note. Verification: adapter under
`SyncVectorEnv` and in a direct loop, flags compared against the slab,
`final_observation` compared against the pre-reset observation, and the receipt
records adapter-vs-native so published numbers never mix the two paths.

## 7. Public one-command surface

From a clean clone: `python -m igeek list / eval / bench / serve`, with `eval`
emitting a schema-valid receipt containing `protocol_sha256`, seeds,
`denominators.policy_seeds` vs `eval_episodes`, `replay_diff`, `sps_sim`,
`bytes_per_env`, compiler flags and commit. A non-random example agent must
produce that receipt in one command.

Status: open. The package directory exists; the CLI verbs, the receipt schema and
the example-agent wiring do not.

---

## 8. Clean public surface

The official sweep exits 0 on the published tree, no private research names or
agent handles in tracked files, `_Agent/` and design drafts ignored, and history
exposure either scrubbed or explicitly accepted.

Status: partial. The sweep is clean on this tree (exit 0, zero hits). In the
sibling repos the hits are a confidentiality token that collides
case-insensitively with the ordinary English word "gated" in design prose,
agent-scratch files pending removal, and one hard-coded developer username in a
test fixture. One pushed branch still carries two private-name mentions in
history; that needs a Captain decision.

---

## 9. Conformance that cannot silently pass

Every gate has a positive pass bar and a deliberate falsification probe that must
fail. The harness forces a non-zero exit on any failed check. Per-world single-TU
binaries exist, and YAML-to-header seam parity is a hard gate.

Status: partial. The harness exits non-zero on failure and the per-world binaries
run (`TerminalWorldSeams` 68/0, `ArmPhysicsChecks` 15/0, `ArmWorldChecks`
12/0, `ArmHeadless` 22/0), but falsification probes are not yet part of the
suite.

---

## 10. Measured baseline

Clean-first Release, this tree:

```
iGeek                326 PASS / 0 FAIL   exit 0
iGeek ASan+UBSan     326 PASS / 0 FAIL   0 diagnostics   exit 0
ASCIICrabs           build 0 errors, tests exit 0
TerminalWorldSeams   68 / 0    ArmPhysicsChecks 15 / 0
ArmWorldChecks    12 / 0    ArmHeadless      22 / 0
```

The 326 includes the twenty paired-statistics checks added with section 5; the
baseline before them was 306. This count describes what this suite checks, not
learning performance on any external benchmark.

---

## 11. Open items in dependency order

1. C ABI and DLPack export over the locked layout (section 1).
2. Batch-invariance test and falsification probes (sections 3, 9).
3. `python -m igeek` CLI and receipt emitter (section 7).
4. Throughput protocol and cache documentation (section 6).
5. Manifest delivery to a joining agent through the Room (section 4).
6. `_Agent/` removals and the history decision (section 8) — Captain only.

Deferred to v1.1: native continuous Gaussian PPO head, shipped checkpoints,
CUDA-graph and async extensions, Terminal reward shaping, manifest Dump/Load
callers, seam-24 `TTestTree` dispatch, and the `PRNGState` split into `Prng.h`.
