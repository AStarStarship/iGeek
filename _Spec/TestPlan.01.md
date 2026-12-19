# iGeek — Test and Validation Plan

Version: 1.0  
Aligned 1:1 with the v1.0 Implementation & Publish Freeze specification (Milestones M0–M5).  

Every gate includes a positive pass bar and a falsification probe (a deliberate fault injection that must fail the gate). No check may silently pass by doing nothing.

---

## Master Validation Matrix

| Suite | Milestone | Surface Tested | Hard Pass Bar | Falsification Probe |
|-------|-----------|----------------|---------------|---------------------|
| V0 | M0 | Hygiene & IP sweep | 0 unallowlisted hits; clean `git status` | Inject synthetic token → exit 1 with `path:line` |
| V1 | M1 | Manifest v2, Slab, Auto-reset, `SyncSeams` | 0 stdlib, 64B bases, 0 hot-path allocs, `==` dispatch | Misaligned buffer → `IGK_ERR_BUFFER`; `>=` dispatch → lint fail |
| V2 | M2 | Determinism, Batch-invariance, BodyWorld | Bit-exact `N=1` vs `N=1024` across chunk edges | Drop 1 Seeded world or flip 1 state bit → suite exit non-zero |
| V3 | M3 | C ABI, DLPack zero-copy, `python -m igeek` | `tensor.data_ptr() == raw_ptr`; 4 CLI cmds pass | Undersized buffer / bad world / post-close call → error status |
| V4 | M4 | PPO bootstrap, Example Agent, `RolloutCompare` | Exact GAE match; McNemar + bootstrap calibrated | Identical policies → `p ≈ 1`; shifted policy → `p` below 0.05 |
| V5 | M5 | Offline fresh clone & `v1.0.0` release | 3-command README quickstart green, no network | Build with `-ffast-math` → compile or receipt gate fails |

---

## V0 — Pre-Publish Hygiene & Repo Scrub (M0)

**Target:** Hygiene execution sheet, packaging root files, CI gates.

- **Gitignore boundary**  
  `git check-ignore -v Docs/Design.06.md _Agent/test.tmp` matches `.gitignore` for both `Docs/` and `_Agent/`.

- **File scrub verification**  
  The four source paths (`WebGL/build_igeek_webgl.sh`, `WebGL/build_igeek_body_webgl.sh`, `Worlds/BodyWorld/MuJoCo/BodyWorldMj.cxx`, `Worlds/Terminal/WebGL/README.md`) are scrubbed or excluded from tracked/untracked staged files.

- **Judgement & rename sign-off**  
  Confirm resolution of the private city generator (gitignored, never published), allowlist entry for `Worlds/Bando/Inspector/Traces/courtyard_complex_reference_s7.igkt`, Captain confirmation on the 20 `ArmWorld` → `Arm` deletions, and neutral text at `Worlds/Arm/README.md` lines 37–38.

- **`Tools/ip_sweep.py` correctness & falsification**  
  - Pass: `python3 Tools/ip_sweep.py --tokens <ext_tokens> --allow <ext_allow> .` returns exit 0 (`IP sweep clean: zero unallowlisted hits`).  
  - Whole-token: temporary file containing `prefix<TOKEN>suffix` must not trigger (verifies `\b` boundary).  
  - Leak detection: temporary file containing a standalone `<TOKEN>` returns exit 1 and prints exact `path:line: token: line_text`.  
  - Allowlist: adding that exact `path:line` to a temporary allowlist restores exit 0.

---

## V1 — Manifest v2, Contiguous Slab & Core Contracts (M1)

**Target:** Layout, Manifest v2, auto-reset, typed views, `SyncSeams`.

### V1.1 Zero-Stdlib & Build-Flag Audit
- Compile `_Seams` with `-std=c++23 -fno-fast-math -ffp-contract=off`.  
- Include/header audit over core headers (`EnvironmentManifest.h`, `Gym.h`, `GymSlabLayout.h`, `Policy.h`, `PPO.h`) confirms zero `<vector>`, `<map>`, `<string>`, `<iostream>`, or `<algorithm>` includes.  
- **Falsification:** Passing `-ffast-math` fails compilation (compile-time `#if defined(__FAST_MATH__)` guard) or fails the receipt flag gate.

### V1.2 `EnvironmentManifest` v2 Validation
**Positive cases:**  
- `BodyWorld` and `Bando2D` pass `EnvironmentManifestValidate` with `manifest_version == 2`, `action_space_kind == ContinuousBox`, valid finite `action_low[d]` strictly below `action_high[d]`, and `world_state_bytes` set.  
- At least one discrete world (e.g., `Car2D`, `Pac`, `Terminal`) passes with `Discrete`; a `MultiDiscrete` fixture passes with valid `action_nvec[0..action_dim-1]`.  
- `EnvironmentManifestPrintJson` outputs all v2 fields.  
- Manifest round-trips identically through POD → `ManifestDic` → Floor ASCII dump/load.  

**Negative cases (each must return non-`_NilP`):**  
- Missing required v2 field when `manifest_version == 2`.  
- `ContinuousBox` with `action_low[d] >= action_high[d]` or NaN/Inf bounds.  
- `MultiDiscrete` with `action_nvec[d] <= 0` or `action_dim` exceeding `ActionDimMax`.  
- `agents_per_env <= 0` or `world_state_bytes < 0`.

### V1.3 `GymSlabLayoutCompute` & Caller-Owned Slab
Test across `env_count` in `{1, 8, 63, 64, 65, 1024}` and `agents_per_env` in `{1, 4}`:

- **64-byte base alignment:** Every offset and `total_bytes` satisfies `(val & 63) == 0`.  
- **Non-overlap & bounds:** Regions are strictly ordered and non-overlapping; every region fits inside `[0, total_bytes)`.  
- **Dense stride-1 invariant:** Adjacent elements inside `observations_`, `actions_`, `rewards_`, `terminated_`, `truncated_` have stride equal to element width.  
- **Multi-agent count:** `total_agents == env_count * agents_per_env`, and `agent_env_id_[e * agents_per_env + a] == e`.  
- **Caller-owned buffer & zero hot-path allocation:**  
  Construct a 1024-env gym over a caller-allocated 64B-aligned buffer. Verify all data pointers fall inside `[backing, backing + total_bytes)`.  
  Wrap `ResetBatch()` + 1,000 `StepBatch()` calls with a `malloc`/`calloc`/`realloc`/`operator new` interceptor: assert `alloc_calls == 0`.  
  Verify internal arena fallback works when `backing == nullptr`.

### V1.4 `terminated_` / `truncated_` & Vectorized Auto-Reset
Run a controlled deterministic world fixture with `env_count = 4`, `max_episode_steps = 5`:

- **Truncation case:** Drive env 0 to step 5 without hitting a terminal state.  
  Assert `truncated_[0] == 1` and `terminated_[0] == 0`.  
  Assert `final_observations_[0]` equals the exact pre-reset terminal state observation.  
  Assert `observations_[0]` equals the fresh post-reset initial observation.  
  Assert sibling envs 1–3 were not reset or stalled.  
- **Absorbing terminal case:** Drive env 1 into a true terminal state at step 2.  
  Assert `terminated_[1] == 1` and `truncated_[1] == 0`.  
  Assert `final_observations_[1]` holds the pre-reset terminal observation and `observations_[1]` holds the reset initial observation.

### V1.5 Typed Action Views
- Verify `DiscreteActions()` and `ContinuousActions()` return the exact same address as `slab + layout.action_offset`.  
- Run a discrete world via `DiscreteActions()` and `BodyWorld`/`Bando2D` via `ContinuousActions()` inside the same test binary and verify state updates match expected action magnitudes.  
- Verify `DiscreteActions()` / `ContinuousActions()` are non-virtual (compile-time check / zero vtable dispatch in inner step loop).

### V1.6 `SyncSeams` & Lints
- Run `Hatch/SyncSeams.py` twice: assert second run produces zero diff.  
- **Falsification 1:** Manually alter one `#define _iGeek...` seam number in `_Seams.cpp`; run `SyncSeams.py` and verify it restores canonical numbering from `_Seams.yaml`.  
- **Falsification 2:** Inject `>=` into a test copy of a `_Seams.hxx` dispatcher; verify lint fails non-zero.  
- **Falsification 3:** Add a mock world violating the 2D/3D naming rule; verify `SyncSeams.py` rejects it.  
- **Falsification 4:** Place a hardcoded observation/action numeric literal in a probe/tool fixture; verify manifest-literal lint flags file and line.

---

## V2 — Hardened Determinism Gate & BodyWorld/BandoWorld Parity (M2)

**Target:** Determinism gate, batch-invariance, BodyWorld coverage.

### V2.1 Seeded-World Registry & Replay Gate
- Enumerate every registered Gym world with `manifest.determinism == Seeded`.  
- Verify every Seeded world appears in the release rollup determinism table.  
- For each world, run two fresh instances (`seed = 23`) for `NSteps` (`max_episode_steps`) under an identical externally seeded action schedule and assert bit-identical state.  
- **Falsification:** Remove one Seeded world from the rollup table → suite exits non-zero. Flip 1 LSB in one env’s state at step `NSteps - 1` → suite exits non-zero.

### V2.2 Padding-Safety & Per-Env PRNG Isolation
- Enforce `static_assert(__is_trivially_copyable(State))` for every Seeded world state struct.  
- **Slab-poisoning test:** Fill backing memory of env A with `0xA5` and backing memory of env B with `0x5A` prior to construction/`ResetSeed(23)`. Step both identically for `NSteps` and run raw byte comparison (`memcmp`) over their state slices. Any uninitialized struct padding byte fails immediately.  
- Verify no global/static RNG state symbols exist in world compilation units (symbol scan via `nm` / source lint).

### V2.3 Batch-Invariance & 64-Env Chunk-Boundary Check
- Pick indices straddling the 64-env thread partition boundaries: `k` in `{0, 1, 63, 64, 65, 511, 1023}`.  
- Run `env_count = 1024` with `base_seed = 23` for `NSteps` using fixed schedule `FixedAction(step, k)`.  
- For each target `k`, run standalone `env_count = 1` initialized with the exact same derived per-env seed `S_k` and identical action schedule.  
- Assert bit-identical `world_state`, `observations`, `rewards`, `terminated`, `truncated`, and `final_observations` at every step (or final step + running hash of all steps).  
- **Multi-thread equivalence:** Run the `env_count = 1024` batch with `threads = 1` vs `threads = 8` (64-env chunks). Assert bit-identical final slab bytes across all 1024 environments.

### V2.4 BodyWorld & BandoWorld Parity
- **BodyWorld dynamics seams:** Pass forward kinematics, free-fall gravity integration, ground contact impulse/penetration bounds, center-of-mass invariance, energy conservation/dissipation bounds under zero torque, and full V2.1–V2.3 determinism checks. Verify BodyWorld’s seam assertion count is no longer the lowest among physical worlds.  
- **BandoWorld:** Confirm naming resolution (`Bando2D` / `DroneWorld2D` / `Bando` `ViewerDemo` classification) matches `_Seams.yaml`, `EnvironmentManifest`, and `SyncSeams`.

---

## V3 — Zero-Copy C ABI, DLPack Bridge & `python -m igeek` CLI (M3)

**Target:** C ABI, DLPack, CLI.

### V3.1 C ABI Contract (`GymAbi`)
Exercise every function against a C/ctypes/C++ harness:

- `igeek_gym_slab_bytes("nonexistent_world", 8)` returns 0 and sets non-empty `igeek_last_error()`.  
- `igeek_gym_open_slab`:  
  - Unknown world → `IGK_ERR_WORLD`.  
  - Backing buffer 1 byte too small → `IGK_ERR_BUFFER`.  
  - Backing buffer offset by +8 bytes (misaligned to 64B) → `IGK_ERR_BUFFER`.  
  - Valid 64B-aligned backing → `IGK_OK`, non-null `out`.  
- Pointer bounds: all non-null getters return addresses strictly inside `[backing, backing + slab_bytes)`.  
- In-place action write: write actions directly into `igeek_gym_actions(gym)` and call `igeek_gym_step(gym)`; assert state transitions reflect written actions without copying.  
- `igeek_gym_manifest_json(gym)` returns valid JSON whose fields match `EnvironmentManifestPrintJson`.  
- Lifecycle/borrow guard: operations attempted in an invalid borrowed state return `IGK_ERR_BORROWED`; `igeek_gym_close(gym)` leaves caller-owned backing intact (no free on caller memory).

### V3.2 DLPack Zero-Copy & Double-Buffer Proof
- Wrap `igeek_gym_observations`, `igeek_gym_actions`, `igeek_gym_rewards`, `igeek_gym_terminated`, `igeek_gym_truncated` via DLPack into PyTorch (and JAX if installed):  
  - Assert `obs_tensor.data_ptr() == int(raw_obs_ptr)` (proves zero copy).  
  - Assert `obs_tensor.is_contiguous()` and shape/dtype match `igeek_gym_manifest_json`.  
  - Mutate actions via `act_tensor[...] = ...`, call `igeek_gym_step`, and assert `obs_tensor` reflects new observations immediately without re-wrapping.  
- If CUDA/pinned host memory is available: allocate two pinned slabs (`cudaHostAlloc`), bind two `GymAbi*` instances (or swap buffers), verify `obs_tensor.is_pinned()` and async H2D transfer with CUDA-event fence completes without data race.

### V3.3 `python -m igeek` CLI & Viewer Streaming
- `python -m igeek list`: output matches manifest-discovered worlds only; adding/hiding a world updates `list` without editing Python source.  
- `python -m igeek eval car2d --policy random --seeds 23 47 89`: exits 0, emits JSON receipt containing all required keys.  
- Determinism check: re-running the exact same `eval` command produces identical `protocol_sha256` and `replay_diff`.  
- Schema falsification: drop any single required key → receipt validator exits non-zero.  
- `python -m igeek bench <world>`: emits single-thread and multi-thread SPS at `env_count` in `{1, 64, 1024, 4096}`, Python/DLPack SPS, `bytes_per_env`, total slab bytes vs cache budget, and hardware fingerprint. Two consecutive bench runs on an idle machine agree within 1% on single-thread SPS (or flag noisy host if exceeded).  
- `python -m igeek serve arm`:  
  - HTTP index returns 200.  
  - WebSocket client connects and receives decimated snapshots at 30–60 Hz while headless sim ticks faster (decoupled frame rate verified by snapshot `step_count` advancing multiple steps per frame).  
  - SSE fallback endpoint streams valid state updates when WebSocket is unavailable.

---

## V4 — PPO Spec Completion, Public Example Agent & `RolloutCompare` (M4)

**Target:** PPO bootstrap, example agent, statistical table.

### V4.1 Exact PPO GAE Bootstrap & Hyperparameter Enforcement
**Analytical GAE unit test:** Construct a synthetic 4-step trajectory with known rewards `[r0, r1, r2, r3]`, values `[v0, v1, v2, v3]`, `v_final`, `gamma = 0.99`, `lambda = 0.95`:

- Case A (`terminated = [0, 0, 0, 1]`, `truncated = [0, 0, 0, 0]`): terminal delta must equal `r3 + 0 - v3`. Assert PPO computed advantages match hand formula within `1e-6`.  
- Case B (`terminated = [0, 0, 0, 0]`, `truncated = [0, 0, 0, 1]`): terminal delta must equal `r3 + gamma * v_final - v3`. Assert PPO computed advantages match hand formula within `1e-6`.  

**New PPO fields:**  
- `minibatch_size`: rollout of `horizon * env_count` partitions cleanly into minibatches of `minibatch_size`.  
- `max_grad_norm = 0.5`: feed artificially large gradients; assert post-clip L2 norm is at most `0.5 + 1e-5`.  
- `target_kl = 0.015`: feed a policy update whose approximate KL exceeds `0.015`; assert update epoch loop terminates early before `epochs == 4`.

### V4.2 Public Example Agent & Continuous v1.0 Cutline
- Run `python -m igeek eval car2d --policy example --seeds 23 47 89`.  
- Assert exit 0, valid receipt, and non-random action distribution (differs from uniform random baseline).  
- Confirm `ExamplePolicyAgent` links only against public `TransformerPolicy` / `PolicyNet.hxx` and uses the official PPO defaults (`gamma=0.99`, `lambda=0.95`, `clip_eps=0.2`, `vf_clip_eps=0.2`, `entropy_coef=0.01`, `value_coef=0.5`, `lr=3e-4`, `epochs=4`, `horizon=128`, `minibatch_size=64`, `max_grad_norm=0.5`, `target_kl=0.015`).  
- Confirm `ContinuousBox` worlds (`BodyWorld`, `Bando2D`) execute end-to-end under `RandomPolicyAgent`, classical/PD controller, and PyTorch DLPack bridge.

### V4.3 `RolloutCompare` Statistical Calibration
- **Null calibration** (Policy A vs Policy A, identical seeds, 200 episodes):  
  `per_episode_wins.a == 0`, `per_episode_wins.b == 0`, `ties == 200`.  
  `discordant_pairs == {a_wins: 0, b_wins: 0}`.  
  `mcnemar_exact_p == 1.0`, `mean_return.ci_95` contains `0.0`, `low_power_warning == true`.  
- **Known-effect calibration** (Policy B clearly beats Policy A on 200 paired seeds):  
  `mcnemar_exact_p` strictly below `0.05`.  
  `mean_return.ci_95` strictly excludes `0.0` (both bounds positive).  
  `low_power_warning == false`.  
- **Low-power boundary:** Synthetic dataset with discordant pairs below the configured power floor (e.g., `a_wins = 1, b_wins = 4`) must set `low_power_warning == true`.  
- **Denominator honesty:** 500 evaluation episodes rolled out from 1 trained policy checkpoint must emit `denominators.policy_seeds == 1` and `denominators.eval_episodes == 500`.

---

## V5 — Clean-Clone Packaging & `v1.0.0` Release Gate (M5)

**Target:** README quickstart, packaging, CI rollup.

- **Required root files check:** Verify `README.md`, `LICENSE`, `CONTRIBUTING.md`, `.gitignore`, and `pyproject.toml` exist and are tracked (while `Docs/` and `_Agent/` are absent from `git ls-files`).  
- **Offline fresh-clone test:** Clone into `/tmp/igeek-release-check` (with pinned `ASCIICrabs` / `CrabsTK` submodules or sibling checkouts, network disabled for C++ build).  
- **README verbatim quickstart:** Execute the exact three blocks from the public README:  
  ```
  cmake -S _Seams -B build -DCMAKE_BUILD_TYPE=Release
  cmake --build build -j8
  ./build/iGeek
  python -m igeek eval car2d --policy example --seeds 23 47 89
  python -m igeek serve arm
  ```  
  Confirm `./build/iGeek` ends with `Unit tests completed successfully! (:-)+=<`.  
- **Toolchain matrix:** Verify build + seam suite pass on `g++ 14+` (and `clang++ 18+` if installed on the build host) under Linux x86_64 and Python 3.11+.  
- **Final CI rollup (fail-fast release script):**  
  ```bash
  set -euo pipefail
  python3 Hatch/SyncSeams.py --check
  python3 Tools/lint_manifest_literals.py
  python3 Tools/lint_seams_dispatch.py
  cmake -S _Seams -B build -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_CXX_FLAGS="-fno-fast-math -ffp-contract=off"
  cmake --build build -j8
  ./build/iGeek
  pytest -q tests/
  python3 -m igeek list
  python3 -m igeek eval car2d --policy example --seeds 23 47 89 --verify-receipt
  python3 -m igeek bench car2d --verify-receipt
  python3 Tools/ip_sweep.py --tokens "$IGEEK_TOKENS" --allow "$IGEEK_ALLOW" .
  ```  
  All commands exit 0 → cut `v1.0.0`.