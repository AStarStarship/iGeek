# iGeek — Design Document

Version: .06 — Draft 6 (v1.0 Implementation & Publish Freeze)
Date: 2026-12-13
Repository: https://github.com/AStarStarship/iGeek
Status: internal — gitignored, never published

---

## Changelog (Draft 5 → Draft 6)

1. §1.1 — SoA cache-line contradiction resolved: layout helper renamed to
   `GymSlabLayoutCompute` (struct/function name collision); added
   `agent_env_id_offset`, `world_state_offset`, `env_count`, `total_agents`;
   alignment invariant replaced with 64-byte region bases + 64-env thread
   partitioning (dense stride-1 tensors stay intact).
2. §1.2 — C ABI completed: `IGKStatus` + `igeek_last_error`, slab-size query,
   caller-owned `open_slab`, in-place `actions` writes, full zero-copy getters,
   `manifest_json`, and the DLPack borrow rule.
3. §1.3 — FP determinism build contract: `-fno-fast-math -ffp-contract=off`
   (MSVC `/fp:precise`) required for the determinism/batch-invariance gate;
   flags recorded in every receipt.
4. §1.4 — Continuous/MultiDiscrete policy cutline: `action_nvec[]` added to
   Manifest v2; native C++ `PPO` is `Discrete`-only for v1.0; `ContinuousBox`
   worlds ship with `RandomPolicyAgent` + classical/PD controller + the PyTorch
   DLPack bridge; native Gaussian head deferred to v1.1.
5. §1.5 — packaging and phased-execution cutline added (new §17, §18).
6. §2 — three §14 open questions closed into §13 decisions (viewer worlds,
   shape source-of-truth, seam-ID pinning).
7. §4 — implementation order with per-item files, acceptance, and effort.
8. §5 — automated acceptance tests (fails the suite when a contract breaks).
9. §6 — public README "Getting started" and "Writing an agent" text.
10. §7 — hygiene execution sheet expanded to six files (two false positives
    routed to the allowlist; one docstring variant flagged for Captain review).
11. §9 — milestones M0–M5 with runnable exit checks, plus a v1.1 deferral list.

---

Draft 5 (`Design.05.md`) remains the locked architecture reference
(§1–§16). This document does not repeat its unchanged sections. It records every
resolution, fix, cutline, and milestone required to start coding and to publish
v1.0, and it supersedes Draft 5 wherever the two differ.

---

## 1. Defect fixes (compiler, layout, ABI, determinism, scope)

### 1.1 SoA cache-line contradiction resolved (§5.2)

The Draft 5 wording "each environment's slice starts on a 64-byte boundary" is
wrong for dense structure-of-arrays buffers: `rewards_` is 4 bytes/env and
`terminated_` is 1 byte/env, so adjacent environments necessarily share a cache
line and cannot each be 64-byte aligned without destroying the stride-1 DLPack
view. The corrected contract:

**Layout helper (renamed — fixes the struct/function name collision):**

```cpp
struct GymSlabLayout {
  ISZ observation_offset;    // [env_count * obs_len]
  ISZ action_offset;         // [env_count * action_dim]
  ISZ reward_offset;         // [env_count]
  ISZ terminated_offset;     // [env_count]
  ISZ truncated_offset;      // [env_count]
  ISZ action_mask_offset;    // [env_count * action_count]
  ISZ final_obs_offset;      // [env_count * obs_len]
  ISZ rng_offset;            // [env_count * sizeof(PRNGState)]
  ISZ agent_env_id_offset;   // [total_agents]   (agents_per_env > 1)
  ISZ world_state_offset;    // [env_count * world_state_bytes]
  ISC env_count;
  ISC total_agents;          // env_count * agents_per_env
  ISZ total_bytes;           // 64-byte aligned total
};
GymSlabLayout GymSlabLayoutCompute(const EnvironmentManifest& m, ISC env_count);
```

**Alignment invariant (corrected):**

- Every **region base offset** is 64-byte aligned.
- Multi-threaded `StepBatch` partitions environments into contiguous thread
  chunks whose boundaries are **multiples of 64 environments** (`64 × 1B = 64B`,
  `64 × 4B = 256B`), so every region boundary between threads lands on a
  64-byte cache line. This gives zero MESI false sharing across all SoA buffers
  while keeping every tensor 100% dense and stride-1 for DLPack.
- Per-env private `State` (when accessed independently) is padded/aligned or
  chunk-partitioned on the same 64-env boundary.

`world_state_offset` is driven by `world_state_bytes` in Manifest v2 (§3), so
per-env world state lives inside the same slab and `GymSlabLayoutCompute` is
100% manifest-driven.

### 1.2 Zero-copy C ABI + DLPack borrow contract (§5.3)

The Draft 5 ABI was incomplete (no status codes, no caller-owned backing, no
in-place action writes, no borrow rule). The corrected ABI:

```c
typedef enum {
  IGK_OK = 0,
  IGK_ERR_WORLD,      // unknown world name
  IGK_ERR_BUFFER,     // backing too small or misaligned
  IGK_ERR_MANIFEST,   // invalid manifest
  IGK_ERR_BORROWED    // operation invalid while borrowed / after close
} IGKStatus;

const CHA* igeek_last_error(void);

// Layout query before opening, so the caller can size the backing buffer.
ISZ igeek_gym_slab_bytes(const CHA* world, ISC env_count);

// Open with caller-owned backing; backing == nullptr selects the internal arena.
IGKStatus igeek_gym_open_slab(const CHA* world, ISC env_count, ISC seed,
                              void* backing, ISZ backing_bytes, GymAbi** out);

// Step reads actions directly from igeek_gym_actions() — no external copy.
IGKStatus igeek_gym_step(GymAbi*);
IGKStatus igeek_gym_reset(GymAbi*);

// Zero-copy getters — pointers into the slab, valid until igeek_gym_close.
const void* igeek_gym_observations(const GymAbi*);
void*       igeek_gym_actions(const GymAbi*);         // writable in place
const void* igeek_gym_rewards(const GymAbi*);
const void* igeek_gym_terminated(const GymAbi*);
const void* igeek_gym_truncated(const GymAbi*);
const void* igeek_gym_action_mask(const GymAbi*);
const void* igeek_gym_final_observations(const GymAbi*);
const CHA*  igeek_gym_manifest_json(const GymAbi*);   // manifest as JSON

void igeek_gym_close(GymAbi*);
```

**DLPack borrow rule:**

- Tensors exported via DLPack are **non-owning views valid until
  `igeek_gym_close`**.
- `igeek_gym_step` mutates the slab in place (standard vector-env semantics); a
  caller must not read a borrowed view across a step that rewrote that region.
- Async GPU pipelines must use double-buffered caller-owned pinned slabs
  (`cudaHostAlloc`) with a CUDA-event fence before reusing a slot.

### 1.3 Floating-point determinism build contract (§16.1)

`StepBatch` batch-invariance (`env_count = 1` vs `1024`) silently breaks under
GCC/Clang auto-vectorization when FMA contraction or fast-math reassociation is
enabled, because scalar and SIMD paths round differently. Therefore:

- Deterministic builds and the release determinism / batch-invariance gate MUST
  compile with `-fno-fast-math -ffp-contract=off` (MSVC `/fp:precise`,
  `/fp:contract-` off).
- The exact compiler flags are recorded in every receipt (§16.4), so a receipt
  without the FP flags cannot claim bit-reproducible determinism.

### 1.4 Continuous / MultiDiscrete policy cutline (§4.3, §4.5, §4.6)

Manifest v2 adds `ContinuousBox` (BodyWorld, BandoWorld) and `MultiDiscrete`,
while `Policy` (§4.5) is still discrete-only (logits + categorical sampling).
Reconciled by an explicit v1.0 cutline:

- **v1.0 — native C++ `TransformerPolicy` + `PPO` cover `Discrete` (and
  `MultiDiscrete` via per-dim categorical) only.**
- **v1.0 — `ContinuousBox` worlds ship with** `RandomPolicyAgent`, a
  deterministic classical/PD example controller, and the zero-copy PyTorch
  DLPack bridge.
- **v1.1 — native C++ diagonal-Gaussian `Policy` head** (mean + log-std,
  log-prob + entropy) for continuous control.

`MultiDiscrete` needs per-dim choice counts: Manifest v2 adds
`action_nvec[ActionDimMax]` (or a pinned uniform `action_count` per dim). See §3.

### 1.5 Packaging and phased-execution cutline (§17, §18)

Draft 5 scattered ten "To be added" items with no build/packaging spec and no
execution order. Draft 6 adds §17 (packaging, build matrix, CI) and §18
(milestones M0–M5 with runnable exit checks, plus a v1.1 deferral list), and
assigns every item to a milestone.

---

## 2. Closed open questions (moved to §13 decisions)

The three §14 questions are closed with v1.0 rulings:

1. **Viewer-only worlds (`ExoArena`, `Car`, `Bando`) are classified `ViewerDemo`
   (non-Gym) for v1.0.** They do not hold up the release; upgrading them to full
   Gym worlds is post-v1.0 (v1.1).
2. **BodyWorld / BandoWorld shapes live in each world's `EnvironmentManifest`
   header — the canonical source of truth.** No shapes are duplicated in this
   document. Both worlds must pass `EnvironmentManifestValidate` and the §16.1
   determinism gate before v1.0.
3. **Seam IDs are free to renumber via `SyncSeams` during pre-v1.0 cleanup, and
   are pinned as a versioned ABI starting at the `v1.0.0` git tag.**

§14 is now empty for v1.0.

---

## 3. Manifest v2 field list (final)

`EnvironmentManifest` version 2 (bumping `manifest_version` 1 → 2) appends to
the existing 17-field POD:

```
action_space_kind        // Discrete | MultiDiscrete | ContinuousBox
action_dim               // continuous dims, or discrete sub-actions
action_nvec[ActionDimMax] // MultiDiscrete per-dim choice counts (or pinned uniform)
action_low[ActionDimMax]  // continuous lower bound (FPC)
action_high[ActionDimMax] // continuous upper bound (FPC)
observation_dtype        // ObsFPC (float) | ObsIUA (uint8)
agents_per_env           // default 1
world_state_bytes        // per-env world state size (drives world_state_offset)
```

`GymSlabLayoutCompute` is 100% driven by this manifest (observation count,
action dim, action kind, dtype, `agents_per_env`, `world_state_bytes`). The
typed action/observation fields are validated by `EnvironmentManifestValidate`
and reported by `EnvironmentManifestPrintJson`.

---

## 4. Implementation order (dependency + leverage)

Effort: S = small (< 1 day), M = medium (1–3 days), L = large (1 week+).
Each item lists files, acceptance, and effort; the automated test is in §5.

1. **Determinism release gate** (§16.1) — `_Seams/<World>/01.Core.hxx`,
   a Seeded-world registry, `EnvironmentManifest.h`. Acceptance: every Seeded
   world has the check; a missing entry or non-`_NilP` result fails the suite.
   Effort M.

2. **Typed action/observation spaces + manifest v2** (§4.3) —
   `EnvironmentManifest.h/.hxx`, `EnvironmentManifestValidate`,
   `ManifestDic`. Acceptance: BodyWorld and Bando2D declare `ContinuousBox`;
   discrete worlds still work; JSON prints the new fields. Effort M.

3. **`GymSlabLayoutCompute` + caller-owned slab** (§5.2, §16.3) — `Gym.h`, new
   `GymSlabLayout.h`. Acceptance: 1024-env gym constructs with a caller buffer
   and zero hot-path allocation. Effort L.

4. **`terminated_` / `truncated_` + auto-reset** (§4.4, §4.6) — `Gym.h/.hxx`,
   `PPO.h/.hxx`. Acceptance: truncation bootstraps with `V(s_final)`, true
   terminal bootstraps with 0. Effort M.

5. **Typed action views** (§4.4) — `Gym.h`. Acceptance: continuous and discrete
   worlds share one loop, no virtual per-step dispatch. Effort S.

6. **Receipt schema** (§16.4) — `Metrics`/`Receipt`. Acceptance: every `eval` and
   `bench` emits a valid receipt. Effort M.

7. **`RolloutCompare` statistical table** (§16.5) — `RolloutCompare.h`.
   Acceptance: exact McNemar + paired bootstrap 95% CI + `low_power_warning`.
   Effort M.

8. **Throughput bench** (§16.8) — bench seam + `python -m igeek bench`.
   Acceptance: SPS at 1/64/1024/4096, DLPack overhead, `bytes_per_env` vs cache
   budget, hardware fingerprint. Effort M.

9. **`python -m igeek` entry point** (§16.7) — `pyproject.toml`, `igeek/`
   package. Acceptance: `list`/`eval`/`bench`/`serve` from a clean clone.
   Effort L.

10. **Non-random public example agent** (§8.5) — `ExamplePolicyAgent.h/.hxx`.
    Acceptance: wraps public `TransformerPolicy`, official PPO defaults,
    one-command run, no private symbols. Effort M.

11. **`SyncSeams` generator** (§13) — `Hatch/SyncSeams.py`. Acceptance: numbering
    generated from `_Seams.yaml`, 2D/3D naming validated, `==` dispatch lint.
    Effort M.

12. **BodyWorld deepened seams** (§16.6) — `_Seams/BodyWorld/`. Acceptance:
    determinism matches §16.1; dynamics checks (contact, COM, energy) pass;
    coverage no longer the thinnest. Effort M.

---

## 5. Automated acceptance tests

Each test is accepted only when it is automated, runs in the seam suite or
`python -m igeek`, and fails if the contract breaks.

**Determinism release gate (§16.1)**
- Seeded-world table exists; every world with `determinism == Seeded` has an
  entry. Missing entry fails the suite.
- Padding-safe compare: zero-initialized or packed-span comparison;
  `static_assert` (or equivalent) that State is trivially copyable.
- Per-env PRNG: state lives in the Floor slice, derived from
  `(base_seed, env_index)`; no global/static RNG.
- Batch-invariance: env *k* run alone (`env_count=1`, seed `S_k`) produces
  bit-identical state and rewards to slot *k* in a batch of 1024 under the same
  action schedule.
- Acceptance command: full seam suite exits 0; deliberately breaking one world's
  determinism check makes the suite exit non-zero.

**Typed action/observation spaces (§4.3)**
- `manifest_version` is 2 for new worlds.
- `ActionSpaceKind`, `action_dim`, `action_nvec`, `action_low`, `action_high`,
  `observation_dtype` are present and validated by `EnvironmentManifestValidate`.
- BodyWorld and Bando2D declare `ContinuousBox`; at least one discrete world
  still declares `Discrete`.
- Acceptance: JSON from `EnvironmentManifestPrintJson` contains the new fields;
  a world that omits them fails validation.

**`GymSlabLayoutCompute` + caller-owned slab (§5.2)**
- `GymSlabLayoutCompute(manifest, env_count)` returns 64-byte-aligned offsets
  and total size.
- Gym accepts an external aligned buffer; falls back to internal arena only when
  none is supplied.
- No heap allocation occurs inside `ResetBatch` / `StepBatch`.
- Acceptance: construct a 1024-env gym with a caller-supplied buffer;
  instrumented run shows zero mallocs on the hot path; observations/actions/
  rewards addresses lie inside the single slab.

**`terminated_` / `truncated_` + auto-reset (§4.4 / §4.6)**
- `StepBatch` resets a finished env in place without stalling the batch.
- On truncation (`max_episode_steps`), `final_observations_` holds the pre-reset
  observation and `truncated_[i] = 1`.
- On true terminal, `terminated_[i] = 1` and bootstrap value is 0.
- Acceptance: a controlled episode that hits the time limit produces a non-zero
  bootstrap; a controlled absorbing terminal produces a zero bootstrap. GAE
  computed from the receipt matches the manual calculation.

**Typed action views (§4.4)**
- `DiscreteActions()` and `ContinuousActions()` are zero-cost views over the
  same slab region.
- No virtual call occurs per step.
- Acceptance: a continuous world writes through `ContinuousActions()` and a
  discrete world writes through `DiscreteActions()`; both produce correct step
  results in the same binary.

**Receipt schema (§16.4)**
- Every `eval` and `bench` writes JSON containing `protocol_sha256`, `seeds`,
  `denominators.policy_seeds`, `denominators.eval_episodes`, `replay_diff`,
  `sps_sim`, `bytes_per_env`, `compiler`, `flags`, `cpu`, `git_commit`.
- Acceptance: schema validation fails if any required key is missing; 500
  episodes from 1 policy seed appear as `policy_seeds: 1`, `eval_episodes: 500`.

**`RolloutCompare` statistical table (§16.5)**
- Output contains exact McNemar *p* for binary metrics and paired bootstrap
  95% CI for continuous metrics.
- `low_power_warning` is true when discordant pairs are below a stated floor.
- Acceptance: two identical policies produce *p* ≈ 1 and a CI covering zero; a
  known difference produces a CI excluding zero and a McNemar *p* below 0.05.

**Throughput bench (§16.8)**
- Reports single-thread and multi-thread SPS at `env_count` = 1, 64, 1024, 4096.
- Reports end-to-end Python/DLPack SPS.
- Reports `bytes_per_env` and total slab size.
- Acceptance: receipt contains the hardware fingerprint; numbers are
  reproducible to 1% across two runs on the same machine.

**`python -m igeek` entry point (§16.7)**
- `list` enumerates worlds solely from Manifests.
- `eval` runs headless and emits a receipt.
- `bench` runs the throughput protocol.
- `serve` streams over WebSocket with SSE fallback; frame rate decoupled from
  step rate.
- Acceptance: a clean clone can run all four commands without editing source.

**Non-random public example agent**
- Uses only public `TransformerPolicy` / `PolicyNet.hxx`.
- Ships with the official PPO defaults.
- One-command run produces a receipt.
- Acceptance: no private symbols appear in the binary or source; suite stays
  green.

**`SyncSeams` generator**
- Reads root `_Seams.yaml` and emits the numbering used by `_Seams.cpp`.
- Validates 2D/3D naming.
- Lints for `==` dispatch.
- Acceptance: hand-edited numbering is overwritten; a deliberate `>=` fails the
  lint.

**BodyWorld deepened seams (§16.6)**
- Determinism check matches the Phase 0 contract.
- Additional dynamics checks (contact, COM, energy balance) are present and pass.
- Acceptance: BodyWorld's seam count and coverage are no longer the thinnest
  among physical worlds.

**Global acceptance.** Full seam suite exits 0. A fresh clone can run
`python -m igeek eval <world> --policy example` and obtain a receipt that passes
schema validation. No private research tokens exist in the public tree.

---

## 6. Public surface contract (README text)

This text appears verbatim in the public README. No internal design language.

### Getting started

```
# build the seam suite (single translation unit, no external deps)
cmake -S _Seams -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j8
./build/iGeek
```

A green run prints one `PASS` line per check and ends with
`Unit tests completed successfully! (:-)+=<`.

```
# run a headless evaluation and emit a receipt (JSON)
python -m igeek eval car2d --policy example --seeds 23 47 89

# watch a world in the browser
python -m igeek serve arm
```

### Writing an agent

Copy `RandomPolicyAgent.h/.hxx` and replace the sampling. Every world declares
its shapes in its `EnvironmentManifest`; read them from
`EnvironmentManifestPrintJson` (or the in-memory manifest) — never hard-code
observation or action sizes. The loop is the same for every world:

```cpp
gym.ResetBatch();
while (!done) {
  // read gym.Observations() and gym.ActionMask()
  gym.DiscreteActions()[env] = ...;   // discrete worlds
  // or gym.ContinuousActions()[env * dim + d] = ...;   // continuous worlds
  gym.StepBatch();
  // read gym.Rewards(), gym.Terminated(), gym.Truncated()
}
```

Official PPO defaults (discount 0.99, GAE lambda 0.95, clip 0.2, vf-clip 0.2,
entropy 0.01, value coef 0.5, lr 3e-4, 4 epochs, horizon 128) ship with the
example agent and are documented beside the run command.

---

## 7. Hygiene execution sheet (six files, commands, IP sweep skeleton)

### 7.1 `.gitignore`

Add a single line under the existing `_Agent/` entry:

```
Docs/
```

(Do not delete the existing `_Agent/` line.)

### 7.2 Scrub or ignore (six paths)

Four files carry a private-project reference in source; scrub or ignore them:

- `WebGL/build_igeek_webgl.sh` (line 7)
- `WebGL/build_igeek_body_webgl.sh` (line 6)
- `Worlds/BodyWorld/MuJoCo/BodyWorldMj.cxx` (line 12)
- `Worlds/Terminal/WebGL/README.md` (lines 20, 33, 36–38)

Two are sweep hits requiring judgement, not scrub:

- The private city generator (gitignored, never published) — a token variant
  appears in a docstring. It is a private code name and the file stays excluded
  from the publish set, so no scrub is needed.
- `Worlds/Bando/Inspector/Traces/courtyard_complex_reference_s7.igkt` — a binary
  trace whose bytes coincidentally contain a token; add to the allowlist. It is
  a false positive, not a leak.

### 7.3 Confirm the 20 deletions

`git status` shows 20 staged deletions: 13 under `Worlds/Arm/` and 7 under
`_Seams/ArmWorld/`. These are the `ArmWorld` → `Arm` rename (the new layout is
untracked under `Worlds/Arm/` and `_Seams/Arm/`). Captain confirms the rename is
intended before it becomes the public record.

### 7.4 Reword `Worlds/Arm/README.md`

Replace the sentence on lines 37–38 with the neutral form (drop the
private-project names):

> The world does not contain a learned model and does not import any external
> codec; `AArmWorldEnv::Metrics()` is the whole telemetry surface (frames,
> tracking RMS, tip speed, collisions, collision-free frames).

### 7.5 Token-list + allowlist IP sweep (skeleton)

`Tools/ip_sweep.py` reads a token list and an allowlist from an external,
gitignored file, and reports line numbers (not just pass/fail). Skeleton:

```python
#!/usr/bin/env python3
"""Token-list + allowlist IP sweep. Line-number reporting. No raw substrings."""
import argparse, pathlib, re, sys

def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--tokens", required=True, help="external file, one token/line")
    ap.add_argument("--allow", required=True, help="external allowlist, 'path:line' per line")
    ap.add_argument("root", help="repo root to scan")
    args = ap.parse_args(argv)

    tokens = [t.strip() for t in pathlib.Path(args.tokens).read_text().splitlines() if t.strip()]
    allow = set(l.strip() for l in pathlib.Path(args.allow).read_text().splitlines() if l.strip())

    hits = []
    for p in pathlib.Path(args.root).rglob("*"):
        if not p.is_file() or ".git" in p.parts:
            continue
        try:
            text = p.read_text(errors="replace")
        except Exception:
            continue
        for i, line in enumerate(text.splitlines(), 1):
            for tok in tokens:
                # whole-token match, not substring: case-sensitive, word-bounded
                if re.search(rf"\b{re.escape(tok)}\b", line):
                    key = f"{p}:{i}"
                    if key not in allow:
                        hits.append((str(p), i, tok, line.strip()))
    for path, line, tok, text in hits:
        print(f"{path}:{line}: {tok}: {text}")
    if hits:
        print(f"{len(hits)} unallowlisted hit(s)", file=sys.stderr)
        return 1
    print("IP sweep clean: zero unallowlisted hits")
    return 0

if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
```

Usage: `python3 Tools/ip_sweep.py --tokens <external> --allow <external> .`
The token and allowlist files are external and gitignored, so the token values
never enter the repo.

---

## 8. §17 Public packaging, build matrix & CI contract

### 8.1 Dependencies

`ASCIICrabs` and `CrabsTK` resolve via **git submodules or a sibling-checkout
build flag**, pinned to explicit commits. No package manager, no vendored copies,
no header-only third-party libraries; the build must compile with no network.

### 8.2 Toolchain baseline

- C++23; `g++ 14+` or `clang++ 18+`; Linux x86_64 primary.
- Python 3.11+ via `pyproject.toml` for `python -m igeek`.
- FP determinism builds use `-fno-fast-math -ffp-contract=off` (§1.3).

### 8.3 Required root files before publish

- `README.md` — 3-command quickstart: build seams, `eval`, `serve` (§6).
- `LICENSE`
- `CONTRIBUTING.md`
- `.gitignore` — including `Docs/` and `_Agent/`.
- `pyproject.toml`

### 8.4 CI / pre-push gates

- Single-TU seam build + test run (exit 0).
- Determinism + batch-invariance gate.
- Manifest-literal lint (no hand-written shapes).
- `_Seams.hxx` `==` dispatch lint.
- `Tools/ip_sweep.py` (zero unallowlisted hits).

---

## 9. §18 Phased implementation & v1.0 publish plan

Every milestone has a runnable exit check. Items are **To be added** until their
check passes.

### M0 — Pre-publish hygiene & repo scrub (§15, §7)

`.gitignore` + `Docs/`; scrub the four source files; resolve the two
judgement files; Captain confirms the 20 deletions; reword `Worlds/Arm/README.md`;
wire `Tools/ip_sweep.py`.
Exit: `ip_sweep.py` reports zero unallowlisted hits; `git status` shows no
untracked internal file that would ride along.

### M1 — Manifest v2, `GymSlabLayoutCompute` & dynamic batch core (§4.3, §4.4, §5.2, §16.2, §16.3)

Typed spaces; `terminated_`/`truncated_` + auto-reset + `final_observations_`;
caller-owned 64-byte-aligned slab; `SyncSeams` + uniform `==` dispatch.
Exit: full seam suite green; 1024-env gym constructs with zero hot-path alloc;
BodyWorld/Bando2D declare `ContinuousBox`.

### M2 — Hardened determinism gate & BodyWorld/BandoWorld parity (§16.1, §16.6)

Per-env SplitMix64 PRNG; padding-safe compare; `-ffp-contract=off`; batch-invariance
gate across all Seeded worlds; deepened BodyWorld dynamics/contact/energy seams;
BandoWorld naming resolved.
Exit: determinism + batch-invariance gate green for every Seeded world; BodyWorld
coverage no longer the thinnest.

### M3 — Zero-copy C ABI, DLPack bridge & `python -m igeek` CLI (§5.3, §16.7)

`list`, `eval` (with receipt §16.4), `bench` (§16.8), `serve` (WebSocket + SSE
fallback).
Exit: a clean clone runs all four commands without editing source; `eval` emits
a schema-valid receipt.

### M4 — Public non-random example agent, PPO completion & `RolloutCompare` stats (§4.6, §8.5, §16.5)

Add `minibatch_size`/`max_grad_norm`/`target_kl` + exact GAE bootstrap; ship the
one-command public example agent; upgrade `RolloutCompare` with paired bootstrap
95% CI + exact McNemar + low-power warning.
Exit: `python -m igeek eval <world> --policy example` produces a receipt; two
identical policies give *p* ≈ 1 and a CI covering zero.

### M5 — Public release verification & tag (`v1.0.0`)

Fresh-clone build test; full seam suite green; throughput benchmark receipts
captured; IP sweep zero unallowlisted hits; tag `v1.0.0`.
Exit: all §5 acceptance tests pass; `PUBLISH_CHECKLIST.md` fully checked.

### Deferred to v1.1

- Native C++ continuous-control Gaussian PPO head.
- Full end-to-end trained checkpoints.
- Upgrading `ViewerDemo` worlds (`ExoArena`, `Car`, `Bando`) to full Gym worlds.
- CUDA-graph / async GPU ring-buffer extensions.

---

## 10. Verification report

Run after writing this file (see §10 of the checklist in the working tree):

- Draft 5 (`Design.05.md`) untouched.
- Private-name/number grep scan on this file: zero leaks (verified below).
- §15 five items intact in Draft 5 (unchanged); §14 closed for v1.0.
- Milestones M0–M5 each carry a runnable exit check.
