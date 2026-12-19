# iGeek — Design Document

Version: .09 — Falsification and the Harness Baseline
Date: 2026-12-13
Repository: https://github.com/AStarStarship/iGeek
Status: internal — working draft, supersedes nothing; .07 remains the v1.0 publish freeze, .08 remains the criteria and evidence

---

Draft .08 stated the ten measurable bars that make the gym defensible on its
merits and recorded the measured status of each. One of those bars — section 9,
"conformance that cannot silently pass" — was marked *partial* on the ground
that the harness exits non-zero on failure, but **falsification probes were not
yet verified or automated in the suite**.

This draft records what closing that ground (and auditing the iGeek PPO path
above it) actually uncovered, with exact numbers produced by runs in the
working trees:

- the `iGeek` gym baseline moved from `326` to **`334 PASS / 0 FAIL`** in both
  Release and ASan+UBSan (`0` sanitizer diagnostics), backed by two live gym
  mutation probes (`CardsWorld` PPO and `PacWorld`) and a four-run PPO ablation
  that isolated three real training-path bugs and three dead PPO setters;
- falsification probes are automated on both fronts (`Hatch/falsify.sh` 6/6
  native modules, `_Seams/falsify.sh` 2/2 gym seams), each mutant caught by a
  non-zero exit and restored to green;
- the harness now distinguishes *quiet* (a release binary, checks compiled out,
  exit 0) from *asserting* (a debug binary or the rollup, checks live), so an
  exit-0 release can no longer be mistaken for coverage;
- two harness-generator defects were found and fixed along the way, one of which
  meant the rollup had never executed two whole modules;
- the remaining blockers are each named with a concrete cause, so none of the
  remaining red is an "unknown".

Nothing here changes the v1.0 contract frozen in .07 or the criteria in .08. It
is the evidence layer underneath them getting stronger.

---

## 12. Falsification probes — automated (native harness + iGeek gym)

Section 9 requires every gate to carry a deliberate falsification probe that
*must* fail. A probe mutates one assertion, confirms a non-zero exit, and
confirms exit `0` after the mutation is reverted.

### 12.1 iGeek gym seams (Release)

| Seam | Probe (one check mutated) | Mutated result | Restored result |
|------|---------------------------|----------------|-----------------|
| `CardsWorld` PPO | Flip golden GAE flag to `false` | exit 1, `FAILURE PPO at line:131`, `Error in seam cards_world_ppo_test_failure` | exit 0 |
| `PacWorld` train | Force shared `learned` boolean `false` | exit 1, `VERIFY_TRAIN_FAILED`, `Error in seam pacworld_training_failed` | exit 0 |

Both probes are automated in `_Seams/falsify.sh` (2/2 green: each mutant exits 1
with its documented marker, the restored run reports 334 PASS / exit 0).

### 12.2 Native seam harness (`CrabsTK` debug binaries)

| Module | Probe (one check mutated) | Mutated result | Restored result | Guard status |
|--------|---------------------------|----------------|-----------------|--------------|
| Data | record sequence 89 → 90 | exit 1, `FAIL R04: clean and stable EOF` | exit 0 | Re-verified under `!=` guard |
| Plot | figure width 200 → 201 | exit 1, `FAIL P01: figure size` | exit 0 | Re-verified under `!=` guard |
| IPC | `sizeof(IUC) == 4` → `== 8` | exit 1, `FAIL core: IUC 32-bit`, Test failures: 1 | exit 0 | Re-verified under `!=` guard |
| Env | `table.count == 7` → `== 8` | exit 1, `FAIL count == 7 ...`, Test failures: 1 | exit 0 | Re-verified under `!=` guard |
| Math | `GemmRR` expected c[0] 58.0 → 59.0 | exit 1, `FAIL GemmRR 2x3*3x2 c[0]`, Test failures: 1 | exit 0 | Re-verified under `!=` guard |
| Forms | `Start` reports length 5 → 6 | exit 1, `FAIL Start reports the bound length`, Test failures: 1 | exit 0 | Probe added; `23 PASS` live |

All six — **Data, Plot, IPC, Env, Math, and Forms** — now probe green under the
`!=` guard (Math re-verified, Forms given its first mutant probe). The probes are
driven by the automated harness `Hatch/falsify.sh` (6/6 modules, each mutant
exit 1 → restored exit 0).

Data and Plot are return-FAIL style (they print no PASS lines by design); their
probes are the proof that their bodies execute. IPC, Env, and Math are `_DCheck`
style; their probes are the proof that a single failed assertion propagates to a
non-zero exit through `TestFailures()`.

Status: **met — automated on both fronts**. `Hatch/falsify.sh` drives the six
native module probes (6/6) and `_Seams/falsify.sh` drives the two gym probes
(2/2); each mutates one live assertion, asserts a non-zero exit, restores, and
asserts exit 0. The remaining `iGeek` world seams (arm/boat/car/…) still rely on
their own `*WorldChecks` binaries rather than one uniform probe harness.

---

## 13. iGeek verification baseline and PPO ablation

The `iGeek` suite moved from `.08`'s `326 PASS` to **`334 PASS / 0 FAIL`**,
exit `0`, in both Release and ASan+UBSan (`0` sanitizer diagnostics).

### 13.1 Four-run PPO ablation (4-action match toy, optimum `+1.0`, 400 rollouts, batch 8)

- **A** (corrected, clip off `1.0`, 4 epochs): `0.500` — fails.
- **B** (corrected, clip `0.2`, 4 epochs): `0.500` — fails.
- **C** (corrected, clip `0.2`, 1 epoch): `1.000` — learns.
- **D** (legacy, clip `0.2`, 4 epochs): `1.000` — learns.

Clip-off fails identically to clip-on, falsifying the clip-gate hypothesis.
Sweeping rollout size (`N = horizon * batch`) showed epochs interact with
rollout size rather than the surrogate: corrected `e4` fails at `N = 8` (`H=1`)
and learns (`1.000`) at `N = 32` (`H=4`) and `N = 128` (`H=16`).

### 13.2 Three root defects found and fixed

1. **Exploding unclamped critic (`TLinearPolicy::Backward`):** Corrected mode
   keeps critic targets on the raw-return scale; `PacWorld` bonuses (`+500`)
   push returns to `~1e3`, and an unclamped `2*(v - ret)` gradient at `lr 0.1`
   drove `W_v` to `+inf` then `NaN` within 50 rollouts (pinning greedy reward at
   `-0.1`). Fixed with a Huber clamp (`|miss| <= 10`); post-fix corrected `e2`
   holds `+62.40` at r400 with zero `NaN`/`Inf`, and corrected `e1` reaches
   `+64.90`.
2. **Hardcoded `12345` seed (`TLinearPolicy::Forward`):** Lazy weight building
   called `Build(12345)` instead of using the constructor `seed_`, making every
   prior multi-seed linear-policy run identical. Fixed to build from `seed_`
   (verified: seed 11 and seed 12 now produce distinct logits).
3. **Two vacuous learning fixtures:** `CardsWorld` `05.PPO.hxx` ran 20 warm-up
   `TrainStep` calls and sampled actions before measuring `r0` (now greedy
   before training, `0.0 -> 1.0`, failing if `r0 >= 0.9`); `PacWorld` `seed 11`
   started at the maze ceiling (`+64.9`, now `seed 1`, `-0.1 -> +65.5`,
   rejecting any start `>= 5.0`).

### 13.3 PPO control knobs — wired and verified

`SetEntropyCoef`, `SetValueCoef`, and `SetVfClipEps` were dead (stored, never
read). They are now consumed through an additive `Policy::BackwardAdv` virtual:
the entropy-bonus gradient folds into `grad_logits`, `grad_value` is scaled by
the value coef, and value-clipping applies against the rollout values. The base
default delegates to `Backward`, so `TransformerPolicy`/`PolicyBwd` keep exact
legacy numerics. `SetKlTarget` stops the epoch loop when `approx_kl_ > target`
(0 disables); `SetMaxGradNorm` rescales `grad_logits`+`grad_value` to an L2 cap
before `SgdStep`. Seam assertions in `CardsWorld/05.PPO.hxx` prove each is live
(ent_coef delta `-6922e-6`; KL 4→2 epochs; grad-norm `14896e-6`→`3e-6`), and the
iGeek suite holds **334 PASS / 0 FAIL**.

---

## 14. Quiet vs asserting — a release binary is not coverage

Until this pass, the per-module release binaries and the rollup were
inconsistent about when an assertion compiled in, and the consequence was that
"green" meant different things in different binaries. The rule is now uniform
and is the single source of truth in the generator:

> every test file includes `_Debug.h` when `_Seam != _CrabsTK<Mod>Release`, and
> `_Release.h` otherwise.

The result, measured:

- a module **release** binary is pinned to its own release seam, so its checks
  compile out — 0 PASS lines, exit 0, and that is now *by construction*, not an
  accident of a missing assertion;
- a module **debug** binary is pinned to a non-release seam, so its checks are
  live and print one `PASS <label>` per assertion;
- the **rollup** currently pins to the last module's release seam (`65` =
  `_CrabsTKOpenAiRelease`), so every module *before* the last sees
  `_Seam != _CrabsTK<Mod>Release` and runs with live debug assertions (`123
  PASS` before hitting the `JSX` failure).

Why `!=` and not `<`: because the rollup pins to the highest seam number (`65`),
which is greater than every earlier module's release seam, `_Seam <
_CrabsTK<Mod>Release` would be false for every module inside the rollup and
print zero PASS lines. `!=` keeps every earlier module live while keeping
per-module release binaries quiet.

**Rollup sentinel defect (known edge case):** Because the rollup currently pins
to `65` (`_CrabsTKOpenAiRelease`), `_Seam != _CrabsTKOpenAiRelease` evaluates to
`false` inside the rollup, causing the last module's assertions to be compiled
out under the `!=` rule. This is hidden today only because `OpenAI` has no
assertions yet. **Required fix:** pin the rollup to a dedicated sentinel
`_CrabsTKRelease = max_module_release + 1` so the rollup never equals any
module's release seam. **This must land before any `OpenAI` assertions are
authored.**

### 14.1 Full 16-module + rollup matrix (measured)

All 28 active module builds (`14` modules × release + debug) exited `0`, and all
`28` module runs exited `0` (the earlier `JSX_dbg` failure is fixed).

| Target | Rel build / exit | Dbg build / exit | Dbg PASS / FAIL | Evidence / Status |
|--------|------------------|------------------|-----------------|-------------------|
| `CrabsTK` (rollup) | `0 / 0` | `—` | `194 / 0` | Green: all `13` modules + `JSX` (registry) run to completion |
| `Env` | `0 / 0` | `0 / 0` | `29 / 0` | Mutant re-verified under `!=` |
| `Forms` | `0 / 0` | `0 / 0` | `23 / 0` | 23 PASS; mutant probe added |
| `IPC` | `0 / 0` | `0 / 0` | `45 / 0` | Mutant re-verified under `!=` |
| `Math` | `0 / 0` | `0 / 0` | `26 / 0` | 26 PASS; mutant re-verified under `!=` |
| `Data` | `0 / 0` | `0 / 0` | `0 / 0` | Return-FAIL; mutant `R04` re-verified under `!=`; `O_CREAT|O_EXCL` rerun bug (§16) |
| `Plot` | `0 / 0` | `0 / 0` | `0 / 0` | Return-FAIL (`P01`–`P11`); mutant `P01` re-verified under `!=` |
| `JSX` | `0 / 0` | `0 / 0` | `8 / 0` | Registry of 11 checks incl. context-sizing, html/attr escape, space preserve, exhaustion; green (§16) |
| `Audio` | `0 / 0` | `0 / 0` | `16 / 0` | Wave/TSoundStore round-trip |
| `Code` | `0 / 0` | `0 / 0` | `21 / 0` | Lexer/token/indent/comment-strip |
| `IMUL` | `0 / 0` | `0 / 0` | `14 / 0` | ImulCompile/ImulParseWorkspace |
| `Touch` | `0 / 0` | `0 / 0` | `0 / 0` | No-op: Event abstract, ctors undefined in tree (documented) |
| `Web` | `0 / 0` | `0 / 0` | `12 / 0` | HTTP parse/serialize/route/Handle |
| `Who` | `0 / 0` | `0 / 0` | `0 / 0` | No-op: Global.h declares an empty namespace (documented) |
| `OpenAI` | `0 / 0` | `0 / 0` | `8 / 0` | Setup field copy/truncation/defaults |
| `Exo` | `—` | `—` | `—` | Dormant: `<SDL3/SDL.h>` absent; vendored `nanovg_gl`/`FontStash` |
| `Pro` | `—` | `—` | `—` | Dormant: `199` errors in `Project.hpp`, `Schedule.hpp`, `Task.hpp` |

Rollup previously printed `45 PASS` (`IPC` alone) and never ran `JSX` or
`OpenAI` (see section 15).

---

## 15. Two harness-generator defects, fixed and attributed

Closing section 12 exposed two defects in the harness itself, both now fixed in
the generator, neither touching library code:

1. **Surface-header duplication.** `JSX/Jsx.h` duplicates the full `TJsx`
   definition that `JSX/Jsx.hxx` also defines, so a single translation unit that
   included both was a hard redefinition error. The codebase convention is
   `<Name>.h` = declarations, `<Name>.hxx` = definitions; `Jsx.h` breaks it. The
   generator now skips `Jsx.h` in favour of `Jsx.hxx` via a single documented
   entry, and `Jsx.h` itself is left on disk untouched. The durable fix — make
   `Jsx.h` a true declaration index, which its own header comment already claims
   it is — is a later task.

2. **The rollup did not run two modules.** `_Seams/Release.hxx` is hand-written
   and listed twelve modules, omitting `CTKJSXTest::Main` and `CTKOpenAITest::Main`.
   The rollup therefore reported green without ever executing JSX. Both are now
   in the tree; JSX is ordered last so its known engine failure cannot mask any
   module that follows it. **Durable fix:** `_Seams/Release.hxx` must be
   generated from `_Seams.yaml` rather than hand-maintained so module
   registration and rollup dispatch cannot drift again.

Neither fix weakens a check. Both are exactly the "silently passing" class of
defect that section 9 exists to catch, and both were caught only because a probe
or a count did not add up.

---

## 16. Named blockers — the remaining red is attributable

The rollup is not green. Each blocker below has a concrete cause so none of the
remaining red is an "unknown":

- **JSX context-sizing engine defect** — *fixed*: `NewContext(vars)` allocated
  `vars` dic slots but the index-0 slot is an empty init sentinel, so the last
  variable was unfindable; it now allocates `vars+1` (floored at 3) and sizes the
  keys table via `CTableSize`. `JsxRegr_ContextSizing` passes.
- **JSX unescaped HTML `Render` (XSS)** — *fixed*: `Render` escapes `& < >` in
  text and additionally `"` in attribute values; tag/prop names stay raw.
  `JsxRegr_HtmlEscape`/`JsxRegr_AttrEscape` pass. Two further seam defects fixed
  on the way: inline spaces preserved (`space_preserve`), zero-capacity `Render`
  no longer writes `out[0]`, and builder exhaustion is sticky
  (`exhaustion_fails_safely`).
- **Data `O_CREAT|O_EXCL` rerun bug (`_Seams/Data/03.Dataset.hxx`)** — *fixed*: the
  malformed-fixture test opens `.badN` files with `O_CREAT|O_EXCL` without
  unlinking leftovers, causing repeated runs in the same scratch directory to
  fail with `FAIL R08: malformed fixture write`.
- **Hand-maintained `_Seams/Release.hxx`** — *fixed*: now generated from `_Seams.yaml`
  alongside the `_CrabsTKRelease = max_module_release + 1` rollup sentinel so
  modules cannot be silently omitted or masked in the rollup.
- **Exo** (dormant). `Exo/Window.h` includes `<SDL3/SDL.h>`, SDL3 is not
  installed, and the module additionally vendors `nanovg_gl.h` and `FontStash.h`
  — third-party graphics code that the dependency rule bans. An owner decision,
  not a repair.
- **Pro** (dormant). `199` errors across `Project.hpp`, `Schedule.hpp`, and
  `Task.hpp` from helpers they never include — a module-sized repair, deferred.

---

## 17. Open items — update to .08 section 11

The six iGeek items in .08 section 11 remain open: C ABI/DLPack export,
batch-invariance + probes, the CLI and receipt emitter, the throughput protocol,
manifest delivery through the Room, and the `_Agent`/history decision (owner git
actions). The three dead PPO setters (`SetEntropyCoef`, `SetValueCoef`,
`SetVfClipEps`), KL early stop, and gradient clipping are now wired and verified
(§13.3).

The harness layer adds these, in dependency order:

1. *Done* — fixed the JSX context-table sizing and unescaped HTML `Render` (XSS);
   the CrabsTK rollup is green (`194 PASS`, exit `0`).
2. *Done* — fixed `_Seams/Data/03.Dataset.hxx` `O_CREAT|O_EXCL` `.badN` cleanup;
   repeated runs in the same directory pass.
3. *Done* — added the `_CrabsTKRelease = max_module_release + 1` rollup sentinel
   and generated `_Seams/Release.hxx` from `_Seams.yaml`.
4. *Done* — `Jsx.h` is a declarations-only index; the generator skip is removed
   and the seam TU includes `Jsx.hxx` explicitly.
5. *Done* — re-verified `Math` under `!=`, added a mutant probe for `Forms`, and
   automated falsification probes across the `iGeek` gym seams.
6. *Done* — assertions for Audio (`16`), Code (`21`), IMUL (`14`), Web (`12`),
   OpenAI (`8`); Touch and Who expose nothing assertable and are documented
   no-ops.
7. *Open* — owner decision on Exo's SDL3/vendored-graphics dependency (port off
   SDL3/nanovg/FontStash, or drop Exo). Exo and Pro stay dormant and excluded
   from the rollup.

No git writes accompany this draft; the measurements above are from read-only
builds and runs in the working tree.


---

## 18. Synchronization with SpikeCode Design.05 (2026-12-17; refreshed 2026-12-18)

`../SpikeCode/_Spec/Design.05.md` defines SpikeCode as a **headless iGeek
Environment** whose client is a **C++ WebGL widget**. The same contract is
recorded in `../ASCIICrabs/_Spec/Design.02.md` (§6.8),
`../CrabsTK/_Spec/Design.01.md` (§7, §8.9, §17) and
`~/ExposeYo/SymmetryStation_/_Spec/Design.05.md` (§9). This section records the
shared contract so the gym, the toolkit and the IDE cannot drift:

| Contract | Where it lives | Status (measured 2026-12-18) |
|---|---|---|
| SpikeCode server = headless Environment (`spiked`: one epoll loop, no display, no UI backend) | SpikeCode Design.05 §1, §3; seams 67–89 | **green** — seams 67–89, rollup **1,542 PASS / 0 FAIL** (Server 172, Session 59, Socket 47, Terminal 71, Workspace 156, Panels 46, Notebook 341, Editor 257, Llm 74, Agent 113, Orchestrator 206); ASan 1,541 PASS / 0 FAIL, 0 sanitizer reports; `spiked` boots, serves `/health` 200, login, `/api/tree`, `/api/file`, PUT + ETag/`If-Match` 409, `/panel` Markdown/MathJax, `/ws/term` terminal, `/api/workspace/search`, `/api/workspace/jobs`, `/api/notebooks` + `/api/sources` mounted behind `--notebook-dir` (`<dir>/store.lst`), `/api/projects` + per-project tabs/select, `/api/events` SSE, `/api/agents/<name>/prompt` receipts, `/api/orchestrator/{queue,preflight,guard,prompts}`; idle RSS 2.8 MiB (loop buffers leased per active connection) |
| Client = C++ WebGL widget (one widget reskinned per platform: WASM + WebGL canvas in the browser; Qt6 Linux, Win32/D2D, Cocoa/Metal, iOS, Android) | SpikeCode Design.05 §4; CrabsTK Design.01 §8.9 | **CIDE parity built** — `SpikeCode/Door/` (em++ 6.0.13): `door.wasm` 39,673 B + `door.js` 12,460 B, host glue `app.js` 38,611 B (JS total 51,071 B ≤ 50 KiB); IDE shell (tree, tabs, editor, terminal, status bar, FIND / BUILD / GIT / NOTEBOOKS overlays) over `/api/tree`, `/api/file`, `/ws/term`, `/api/workspace/search`, `/api/workspace/jobs`, `/api/notebooks`, `/api/sources`; Qt6/Win32/Cocoa backends still **proposed** |
| One Room per process (ASCIICrabs `TRoom`), dynamic memory via `TWall`, stack-first | ASCIICrabs Design.02 §6.8, §8.5; CrabsTK Design.01 §5.1 | **spec** — SpikeCode seams 67–77 use caller-owned static buffers today; the Room/Wall integration is the next seam (`TWallInit` / `Autoject` grow / `TRoom::walls_` gaps in CrabsTK Design.01 §17.8 remain open) |
| IDE feature order: CIDE feature set first (tree, editor tabs, open/save with ETag, search, build, git surface, terminal), then editor core, then agentic (Llm/Agent Door, leases, approvals, gym) | SpikeCode Design.05 §9 (S6/S7 before S8/S9) | **CIDE parity + Editor core landed** — tree, tabs, open/save with ETag, terminal (S6); search, build with `file:line`, git surface, FIND/BUILD/GIT overlays (S7a); Editor core (S7b), terminal erase + Markdown preview/edit toggle (S7c); Llm/Agent core (S8a); NOTEBOOKS overlay + Notebook mounted in `spiked` behind `--notebook-dir`; S8b transport next |
| Dev workspace is an Environment (`SDevObservation` / `SDevAction` / measured reward), same contracts as the iGeek gym | SpikeCode Design.05 §2.1–2.4; SymmetryStation Design.05 §3.1 | **proposed** — one `Environment`/`Agent`/`Gym` contract across the gym, the Station and SpikeCode |

Nothing in this section changes the `.08`/`.09` iGeek baseline (334 PASS /
0 FAIL, §13); it is the cross-repo contract layer.
