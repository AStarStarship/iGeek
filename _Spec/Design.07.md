# iGeek — Design Document

Version: .07 — v1.0 Implementation & Publish Freeze  
Date: 2026-12-13  
Repository: https://github.com/AStarStarship/iGeek  
Status: internal — gitignored, never published

---

This document is the self-contained specification for implementing and publishing iGeek v1.0. It defines the contracts, defect fixes, implementation order, acceptance tests, public surface text, hygiene steps, packaging rules, and milestones required to ship.

---

## 1. Defect fixes and resolved contracts

### 1.1 Structure-of-arrays layout and cache alignment

Dense structure-of-arrays buffers cannot give every environment a 64-byte-aligned slice. `rewards_` is 4 bytes per environment and `terminated_` is 1 byte per environment; forcing per-environment 64-byte alignment would destroy the dense stride-1 layout required for zero-copy views.

**Layout helper:**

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

**Alignment invariant:**

- Every region base offset is 64-byte aligned.
- Multi-threaded `StepBatch` partitions environments into contiguous chunks whose boundaries are multiples of 64 environments. This places every region boundary between threads on a 64-byte cache line, eliminating MESI false sharing while keeping every tensor dense and stride-1.
- Per-environment private state, when accessed independently, follows the same 64-environment chunk rule.

`world_state_offset` is driven by `world_state_bytes` in the Manifest, so the layout helper is fully manifest-driven.

### 1.2 Zero-copy C ABI and DLPack borrow contract

```c
typedef enum {
  IGKOk = 0,
  IGKErrorWorld,      // unknown world name
  IGKErrorBuffer,     // backing too small or misaligned
  IGKErrorManifest,   // invalid manifest
  IGKErrorBorrowed    // operation invalid while borrowed / after close
} IGKStatus;

const CHA* IGKLastError(void);

ISZ IGKGymSlabBytes(const CHA* world, ISC env_count);

IGKStatus IGKGymOpenSlab(const CHA* world, ISC env_count, ISC seed,
                         void* backing, ISZ backing_bytes, GymAbi** out);

IGKStatus IGKGymStep(GymAbi*);
IGKStatus IGKGymReset(GymAbi*);

const void* IGKGymObservations(const GymAbi*);
void*       IGKGymActions(const GymAbi*);             // writable in place
const void* IGKGymRewards(const GymAbi*);
const void* IGKGymTerminated(const GymAbi*);
const void* IGKGymTruncated(const GymAbi*);
const void* IGKGymActionMask(const GymAbi*);
const void* IGKGymFinalObservations(const GymAbi*);
const CHA*  IGKGymManifestJson(const GymAbi*);

void IGKGymClose(GymAbi*);
```

**DLPack borrow rule:**

- Tensors exported via DLPack are non-owning views valid until `IGKGymClose`.
- `IGKGymStep` mutates the slab in place. A caller must not read a borrowed view across a step that rewrote that region.
- Async GPU pipelines must use double-buffered caller-owned pinned slabs with a CUDA-event fence before reusing a slot.

### 1.3 Floating-point determinism build contract

Batch-invariance (one environment versus the same environment inside a large batch) breaks under auto-vectorization when FMA contraction or fast-math reassociation is enabled.

- Deterministic builds and the determinism / batch-invariance gate must compile with `-fno-fast-math -ffp-contract=off` (MSVC `/fp:precise`).
- The exact compiler flags are recorded in every receipt. A receipt without these flags cannot claim bit-reproducible determinism.

### 1.4 Continuous and MultiDiscrete policy cutline

Manifest v2 supports `ContinuousBox` and `MultiDiscrete`. Native C++ `Policy` and `PPO` remain discrete-only for v1.0.

- v1.0 native C++ `TransformerPolicy` + `PPO` cover `Discrete` and `MultiDiscrete` (per-dimension categorical) only.
- v1.0 `ContinuousBox` worlds ship with `RandomPolicyAgent`, a deterministic classical/PD example controller, and the zero-copy PyTorch DLPack bridge.
- Native C++ diagonal-Gaussian `Policy` head (mean + log-std) is deferred to v1.1.

`MultiDiscrete` requires per-dimension choice counts. Manifest v2 adds `action_nvec[ActionDimMax]` (or a pinned uniform count per dimension).

### 1.5 Packaging and phased execution

Packaging, build matrix, CI gates, and a milestone sequence with runnable exit checks are defined in sections 8 and 9. Every unbuilt item is assigned to a milestone.

---

## 2. Closed decisions

1. Viewer-only worlds (ExoArena, Car, Bando) are classified `ViewerDemo` (non-Gym) for v1.0. Upgrading them to full Gym worlds is post-v1.0.
2. BodyWorld and BandoWorld observation and action shapes live in each world’s `EnvironmentManifest`. Both must pass `EnvironmentManifestValidate` and the determinism gate before v1.0.
3. Seam IDs may be renumbered via `SyncSeams` during pre-v1.0 cleanup. They become a versioned ABI at the `v1.0.0` git tag.

---

## 3. Manifest v2 field list

`EnvironmentManifest` version 2 appends:

```
action_space_kind        // Discrete | MultiDiscrete | ContinuousBox
action_dim               // continuous dims, or discrete sub-actions
action_nvec[ActionDimMax] // MultiDiscrete per-dim choice counts
action_low[ActionDimMax]  // continuous lower bound (FPC)
action_high[ActionDimMax] // continuous upper bound (FPC)
observation_dtype        // ObsFPC (FPC) | ObsIUA (IUA)
agents_per_env           // default 1
world_state_bytes        // per-env world state size
```

`GymSlabLayoutCompute` is driven entirely by this manifest. The new fields are validated by `EnvironmentManifestValidate` and reported by `EnvironmentManifestPrintJson`.

---

## 4. Implementation order

Effort: S = small (< 1 day), M = medium (1–3 days), L = large (1 week+).

1. **Determinism release gate** — `_Seams/<World>/01.Core.hxx`, Seeded-world registry, `EnvironmentManifest.h`. Acceptance: every Seeded world has the check; missing entry or non-`_NilP` fails the suite. Effort M.
2. **Typed action/observation spaces + Manifest v2** — `EnvironmentManifest.h/.hxx`, `EnvironmentManifestValidate`, `ManifestDic`. Acceptance: BodyWorld and Bando2D declare `ContinuousBox`; discrete worlds still work; JSON prints the new fields. Effort M.
3. **`GymSlabLayoutCompute` + caller-owned slab** — `Gym.h`, new `GymSlabLayout.h`. Acceptance: 1024-env gym constructs with a caller buffer and zero hot-path allocation. Effort L.
4. **`terminated_` / `truncated_` + auto-reset** — `Gym.h/.hxx`, `PPO.h/.hxx`. Acceptance: truncation bootstraps with `V(s_final)`, true terminal bootstraps with 0. Effort M.
5. **Typed action views** — `Gym.h`. Acceptance: continuous and discrete worlds share one loop, no virtual per-step dispatch. Effort S.
6. **Receipt schema** — `MetricsReceipt`. Acceptance: every `eval` and `bench` emits a valid receipt. Effort M.
7. **`RolloutCompare` statistical table** — `RolloutCompare.h`. Acceptance: exact McNemar + paired bootstrap 95% CI + `low_power_warning`. Effort M.
8. **Throughput bench** — bench seam + `python -m igeek bench`. Acceptance: SPS at 1/64/1024/4096, DLPack overhead, `bytes_per_env` vs cache budget, hardware fingerprint. Effort M.
9. **`python -m igeek` entry point** — `pyproject.toml`, `igeek/` package. Acceptance: `list`, `eval`, `bench`, `serve` from a clean clone. Effort L.
10. **Non-random public example agent** — `ExamplePolicyAgent.h/.hxx`. Acceptance: wraps public `TransformerPolicy`, official PPO defaults, one-command run, no private symbols. Effort M.
11. **`SyncSeams` generator** — `Hatch/SyncSeams.py`. Acceptance: numbering generated from `_Seams.yaml`, 2D/3D naming validated, `==` dispatch lint. Effort M.
12. **BodyWorld deepened seams** — `_Seams/BodyWorld/`. Acceptance: determinism matches the gate; dynamics checks (contact, COM, energy) pass; coverage no longer the thinnest. Effort M.

---

## 5. Automated acceptance tests

Each test is accepted only when it is automated, runs in the seam suite or `python -m igeek`, and fails if the contract is broken.

**Determinism release gate**
- Seeded-world table exists; every world with `determinism == Seeded` has an entry. Missing entry fails the suite.
- Padding-safe compare: zero-initialized or packed-span comparison; state type is trivially copyable.
- Per-env PRNG lives in the Floor slice, derived from `(base_seed, env_index)`; no global/static RNG.
- Batch-invariance: environment *k* run alone (`env_count=1`, seed `S_k`) produces bit-identical state and rewards to slot *k* in a batch of 1024 under the same action schedule.
- Acceptance: full seam suite exits 0; deliberately breaking one world’s check makes the suite exit non-zero.

**Typed action/observation spaces**
- `manifest_version` is 2 for new worlds.
- `ActionSpaceKind`, `action_dim`, `action_nvec`, `action_low`, `action_high`, `observation_dtype` are present and validated.
- BodyWorld and Bando2D declare `ContinuousBox`; at least one discrete world still declares `Discrete`.
- Acceptance: JSON from `EnvironmentManifestPrintJson` contains the new fields; a world that omits them fails validation.

**`GymSlabLayoutCompute` + caller-owned slab**
- Returns 64-byte-aligned offsets and total size.
- Gym accepts an external aligned buffer; falls back to internal arena only when none is supplied.
- No heap allocation occurs inside `ResetBatch` / `StepBatch`.
- Acceptance: construct a 1024-env gym with a caller-supplied buffer; instrumented run shows zero mallocs on the hot path; observations, actions, and rewards lie inside the single slab.

**`terminated_` / `truncated_` + auto-reset**
- `StepBatch` resets a finished environment in place without stalling the batch.
- On truncation, `final_observations_` holds the pre-reset observation and `truncated_[i] = 1`.
- On true terminal, `terminated_[i] = 1` and bootstrap value is 0.
- Acceptance: a controlled episode that hits the time limit produces a non-zero bootstrap; a controlled absorbing terminal produces a zero bootstrap. GAE from the receipt matches the manual calculation.

**Typed action views**
- `DiscreteActions()` and `ContinuousActions()` are zero-cost views over the same slab region.
- No virtual call occurs per step.
- Acceptance: a continuous world writes through `ContinuousActions()` and a discrete world writes through `DiscreteActions()`; both produce correct step results in the same binary.

**Receipt schema**
- Every `eval` and `bench` writes JSON containing `protocol_sha256`, `seeds`, `denominators.policy_seeds`, `denominators.eval_episodes`, `replay_diff`, `sps_sim`, `bytes_per_env`, `compiler`, `flags`, `cpu`, `git_commit`.
- Acceptance: schema validation fails if any required key is missing; 500 episodes from 1 policy seed appear as `policy_seeds: 1`, `eval_episodes: 500`.

**`RolloutCompare` statistical table**
- Output contains exact McNemar *p* for binary metrics and paired bootstrap 95% CI for continuous metrics.
- `low_power_warning` is true when discordant pairs are below a stated floor.
- Acceptance: two identical policies produce *p* ≈ 1 and a CI covering zero; a known difference produces a CI excluding zero and a McNemar *p* below 0.05.

**Throughput bench**
- Reports single-thread and multi-thread SPS at `env_count` = 1, 64, 1024, 4096.
- Reports end-to-end Python/DLPack SPS.
- Reports `bytes_per_env` and total slab size.
- Acceptance: receipt contains the hardware fingerprint; numbers are reproducible to 1% across two runs on the same machine.

**`python -m igeek` entry point**
- `list` enumerates worlds solely from Manifests.
- `eval` runs headless and emits a receipt.
- `bench` runs the throughput protocol.
- `serve` streams over WebSocket with SSE fallback; frame rate is decoupled from step rate.
- Acceptance: a clean clone can run all four commands without editing source.

**Non-random public example agent**
- Uses only public `TransformerPolicy` / `PolicyNet.hxx`.
- Ships with the official PPO defaults.
- One-command run produces a receipt.
- Acceptance: no private symbols appear in the binary or source; suite stays green.

**`SyncSeams` generator**
- Reads root `_Seams.yaml` and emits the numbering used by `_Seams.cpp`.
- Validates 2D/3D naming.
- Lints for `==` dispatch.
- Acceptance: hand-edited numbering is overwritten; a deliberate `>=` fails the lint.

**BodyWorld deepened seams**
- Determinism check matches the gate.
- Additional dynamics checks (contact, center of mass, energy balance) are present and pass.
- Acceptance: BodyWorld’s seam count and coverage are no longer the thinnest among physical worlds.

**Global acceptance.** Full seam suite exits 0. A fresh clone can run `python -m igeek eval <world> --policy example` and obtain a receipt that passes schema validation. No private research tokens exist in the public tree.

---

## 6. Public surface contract (README text)

This text appears verbatim in the public README.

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

Copy `RandomPolicyAgent.h/.hxx` and replace the sampling. Every world declares its shapes in its `EnvironmentManifest`; read them from `EnvironmentManifestPrintJson` (or the in-memory manifest) — never hard-code observation or action sizes. The loop is the same for every world:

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

Official PPO defaults (discount 0.99, GAE lambda 0.95, clip 0.2, vf-clip 0.2, entropy 0.01, value coef 0.5, lr 3e-4, 4 epochs, horizon 128) ship with the example agent and are documented beside the run command.

---

## 7. Hygiene execution sheet

### 7.1 `.gitignore`

Add a single line under the existing `_Agent/` entry:

```
Docs/
```

### 7.2 Scrub or ignore (six paths)

Four files carry a private-project reference in source; scrub or ignore them:

- `WebGL/build_igeek_webgl.sh` (line 7)
- `WebGL/build_igeek_body_webgl.sh` (line 6)
- `Worlds/BodyWorld/MuJoCo/BodyWorldMj.cpp` (line 12)
- `Worlds/Terminal/WebGL/README.md` (lines 20, 33, 36–38)

Two are sweep hits requiring judgement, not scrub:

- The private city generator (gitignored, never published) — a token variant appears in a docstring. It is a private code name and the file stays excluded from the publish set, so no scrub is needed.
- `Worlds/Bando/Inspector/Traces/courtyard_complex_reference_s7.igkt` — a binary trace whose bytes coincidentally contain a token; add to the allowlist. It is a false positive, not a leak.

### 7.3 Confirm the 20 deletions

`git status` shows 20 staged deletions: 13 under `Worlds/Arm/` and 7 under `_Seams/ArmWorld/`. These are the `ArmWorld` → `Arm` rename (the new layout is untracked under `Worlds/Arm/` and `_Seams/Arm/`). Captain confirms the rename is intended before it becomes the public record.

### 7.4 Reword `Worlds/Arm/README.md`

Replace the sentence on lines 37–38 with the neutral form:

> The world does not contain a learned model and does not import any external codec; `AArmWorldEnv::Metrics()` is the whole telemetry surface (frames, tracking RMS, tip speed, collisions, collision-free frames).

### 7.5 Token-list + allowlist IP sweep (skeleton)

`Tools/ip_sweep.py` reads a token list and an allowlist from an external, gitignored file, and reports line numbers. Skeleton:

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
The token and allowlist files are external and gitignored, so the token values never enter the repo.

---

## 8. Public packaging, build matrix & CI contract

### 8.1 Dependencies

`ASCIICrabs` and `CrabsTK` resolve via git submodules or a sibling-checkout build flag, pinned to explicit commits. No package manager, no vendored copies, no header-only third-party libraries; the build must compile with no network.

### 8.2 Toolchain baseline

- C++23; `g++ 14+` or `clang++ 18+`; Linux x86_64 primary.
- Python 3.11+ via `pyproject.toml` for `python -m igeek`.
- FP determinism builds use `-fno-fast-math -ffp-contract=off`.

### 8.3 Required root files before publish

- `README.md` — 3-command quickstart: build seams, `eval`, `serve`.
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

## 9. Phased implementation & v1.0 publish plan

Every milestone has a runnable exit check. Items are **To be added** until their check passes.

### M0 — Pre-publish hygiene & repo scrub

`.gitignore` + `Docs/`; scrub the four source files; resolve the two judgement files; Captain confirms the 20 deletions; reword `Worlds/Arm/README.md`; wire `Tools/ip_sweep.py`.  
Exit: `ip_sweep.py` reports zero unallowlisted hits; `git status` shows no untracked internal file that would ride along.

### M1 — Manifest v2, `GymSlabLayoutCompute` & dynamic batch core

Typed spaces; `terminated_` / `truncated_` + auto-reset + `final_observations_`; caller-owned 64-byte-aligned slab; `SyncSeams` + uniform `==` dispatch.  
Exit: full seam suite green; 1024-env gym constructs with zero hot-path alloc; BodyWorld/Bando2D declare `ContinuousBox`.

### M2 — Hardened determinism gate & BodyWorld/BandoWorld parity

Per-env SplitMix64 PRNG; padding-safe compare; `-ffp-contract=off`; batch-invariance gate across all Seeded worlds; deepened BodyWorld dynamics/contact/energy seams; BandoWorld naming resolved.  
Exit: determinism + batch-invariance gate green for every Seeded world; BodyWorld coverage no longer the thinnest.

### M3 — Zero-copy C ABI, DLPack bridge & `python -m igeek` CLI

`list`, `eval` (with receipt), `bench`, `serve` (WebSocket + SSE fallback).  
Exit: a clean clone runs all four commands without editing source; `eval` emits a schema-valid receipt.

### M4 — Public non-random example agent, PPO completion & `RolloutCompare` stats

Add `minibatch_size`, `max_grad_norm`, `target_kl` + exact GAE bootstrap; ship the one-command public example agent; upgrade `RolloutCompare` with paired bootstrap 95% CI + exact McNemar + low-power warning.  
Exit: `python -m igeek eval <world> --policy example` produces a receipt; two identical policies give *p* ≈ 1 and a CI covering zero.

### M5 — Public release verification & tag `v1.0.0`

Fresh-clone build test; full seam suite green; throughput benchmark receipts captured; IP sweep zero unallowlisted hits; tag `v1.0.0`.  
Exit: all acceptance tests pass; publish checklist fully checked.

### Deferred to v1.1

- Native C++ continuous-control Gaussian PPO head.
- Full end-to-end trained checkpoints.
- Upgrading `ViewerDemo` worlds (ExoArena, Car, Bando) to full Gym worlds.
- CUDA-graph / async GPU ring-buffer extensions.