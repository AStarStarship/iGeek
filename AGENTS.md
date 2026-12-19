# iGeek

Headless, contiguous, data-driven RL gym and game engine for building,
measuring and learning agents on parallel systems. Written in C++23 on CrabsTK
and the ASCIICrabs C++ API; no C++ standard library in the core. The same
package doubles as a portable robotics/simulation engine for games and
scientific computing.

## Dependencies — in-house, C++ only

**Hard rule: C++, ASCIICrabs, CrabsTK, SubsecondDb and iGeek only.** No exception for
convenience, for a compelling demo, for a library "everyone uses", or for a
dependency something else already pulls in. Third-party code is admitted only
when 100% required by hardware or toolchain, with the Captain's sign-off, and
isolated so it can be swapped.

- No package managers (pip, npm, cargo, vcpkg, Conan, FetchContent), no vendored
  copies, no header-only libraries. The C++ build must compile with no network.
- Gym and world code take no C++ standard library containers or strings; use the
  Crabs containers and width-coded types.
- Missing capability: implement it in ASCIICrabs (base), CrabsTK (API layer) or
  the owning iGeek module and expose it through `Gym`/`Policy` — never import it.

**Named carve-out, so it cannot spread:** the browser viewers under
`Worlds/<World>/<world>_server.py` are Python/Flask **development tooling** for
watching a world on the LAN. They are not part of the simulation core, no gym or
world code may depend on them, and they are ported to the native stack before
being treated as product. One shared password lives in `~/igeek.env`
(`SINGLE_USER_PASSWORD=...`); servers bind `0.0.0.0` on ports 6000+ in
alphabetical world order.

### Cross-repo references — the open-source set (Captain's rule, 2026-12-19)

This repo is open-source. Cross-repo references are allowed only along these
edges, and only for the four projects named:

| Repo | May reference |
|---|---|
| iGeek | SubsecondDb, CrabsTK, ASCIICrabs |
| CrabsTK | SubsecondDb, ASCIICrabs |
| ASCIICrabs | nothing — self-contained |
| SubsecondDb | iGeek, CrabsTK, ASCIICrabs |

Everything outside that table is closed-source. No closed-source project may be
named or referenced here — not the product, research programme, model or
checkpoint name, patent material, internal plan, internal host, IP or port — in
code, comments, docs, fixtures, traces, screenshots, target or test names,
branch names or commit messages. Default is deny: if a name is not one of the
four repos above, it does not belong in this tree. Where a planning document
says otherwise, this rule wins; report the conflict instead of following it.

## Kanban board

This project belongs to the **AStarship** organisation; its board slug is
`astarship` (see `~/AStarStarship/AGENTS.md`). Always target `astarship`
explicitly (`--board astarship`). Never rely on the current-board pointer. If a
task's assigned board differs, report the mismatch before acting.

## Build and verify

Toolchain (verified 2026-12-12): `g++ 14.2.0`, `cmake 3.31.6`, 80 logical / 40
physical cores.

```
cmake -S _Seams -B <build-dir> -DCMAKE_BUILD_TYPE=Release
cmake --build <build-dir> -j8
<build-dir>/iGeek
```

- `iGeek` is the seam-suite rollup. A green run prints one `PASS ...` line per
  check (305 on 2026-12-13) and ends with
  `Unit tests completed successfully! (:-)+=<`, exit 0.
- Also verified building: `ArmHeadless`, `BoatWorldChecks`.
- **Known-stale targets** (path drift after the `Worlds/` rename — the targets
  reference the old directory names):

  | Target | Missing include | World is now |
  |---|---|---|
  | `ArmPhysicsChecks` | `_Seams/ArmWorld2D/PhysicsChecks.cpp` | `_Seams/Arm2D/` |
  | `BoatHeadless` | `Worlds/BoatWorld/BoatHeadless.cpp` | `Worlds/Boat/` |

  Fix the paths in `_Seams/CMakeLists.txt` and the wrapper files when you touch
  them; do not delete a target to get a green build.

## Worlds

`Arm`, `Arm2D`, `Bando`, `Bando2D`, `Bike`, `Boat`, `BodyWorld`, `Car`, `Car2D`,
`Cards`, `ExoArena`, `Maze2D`, `Pac`, `Polygon`, `Prisoner`, `Space`, `Sudoku`,
`Terminal`, `Tile`, `Typing` (20 worlds on disk, verified 2026-12-12). Each is a
self-contained benchmark environment with a frozen judge; treat a world's scoring
function as a public contract.

## Agent API surface

Drive a `Gym` (`Gym.h`) or implement a trainable `Policy` (`Policy.h`) for the
PPO loop (`PPO.h`). The canonical example is `RandomPolicyAgent.h` / `.hxx` —
copy it and replace the sampling.

```
gym.ResetBatch();
while (!done) {
  // read gym.Observations() and gym.ActionMask()
  gym.Actions()[env] = ...;   // one action per parallel environment
  gym.StepBatch();
  // read gym.Rewards() and gym.Terminals()
}
```

- The environment contract is `EnvironmentManifest.h`, read via `Gym::Manifest()`
  (observation/action sizes, reward range, determinism).
- `Environment.h` / `Environment.hxx` define the world interface; `Agent.h` and
  `AgentSlot.h` hold agent state.
- New agents ship with a seam test under `_Seams/Gym/` — see
  `05.RandomPolicyAgent.hxx`, which checks the loop, action-mask respect and
  seed determinism. Existing seams: `01.Core`, `02.JobQueue`,
  `03.RolloutCompare`, `04.Release`, `05.RandomPolicyAgent`.

## Code Style — Chimera+ (AStarship Standard)

All code and filenames follow the style guide
(`~/AStarStarship/ASCIICrabs/__ChimeraPlus.md`).

### Core Rule: immutable vs mutable

- **Immutable** -> **CamelCase**
- **Mutable** -> **lower_snake_case**

### Naming Summary

| Element | Convention | Example |
|---|---|---|
| Type aliases | 3-letter CAPS codes | `CHA`, `ISC`, `IUD`, `BOL`, `FPC`, `FPD` |
| Structs / classes | CamelCase + T/A prefix | `TArray`, `AMap`, `Gym` |
| Mutable members | lower_snake_case | `socket_bytes` |
| Immutable members | CamelCase | `ColumnWidth` |
| Functions | CamelCase, type-prefixed | `_NilP`, `TArrayBytes` |
| Function suffixes | `_NC`, `C`, `T`, `A` | `TArrayInsert_NC` |
| Locals | lower_snake_case | `read_cursor` |
| Macros | `_UpperCamelCase` | `_NilP`, `_iGeekBodyWorld` |
| Private/protected members | trailing underscore | `aobj_` |
| Namespaces | `namespace iGeek` | — |
| Filenames (client contract) | CamelCase | `Gym.h` |

### Header Boilerplate

```
// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeek<NAME><H|HPP>
#define _iGeek<NAME><H|HPP>
#include "..."
#if SEAM >= _iGeek<NAME>
// ... body ...
#endif
#endif
```

### Formatting

2-space indent; braces attached for functions/control, next line for
structs/classes; `_DAssert()`, `_DROut()`, `_DReturnT(type, val)`; `_NilP` for
null; `alignas(ACPUCacheLineSize)` on hot structs; Doxygen `@param @return @pre
@link @see @code`.

### The One-Sentence Version

**Immutable -> CamelCase, mutable -> lower_snake_case; macros `_UpperCamelCase`;
private/protected get a trailing `_`; types are short CAPS width-codes; structs
are CamelCase with a T/A prefix; functions are CamelCase with kind prefixes;
locals are snake_case; everything lives in `namespace iGeek`; every file starts
with the AStarship copyright, `#pragma once`, an `_iGeek*` guard and seam
gating.**

## Git Protocol

- **Do NOT undelete files from git.** Deleted or renamed files were removed on
  purpose. No `git checkout --`, `git restore`, `git show <ref>:<path>` written
  back to disk, or `git revert`.
- **Only `master-agent` and the Captain may modify git.** No commits, adds,
  pushes, resets, rebases, merges, `git rm`, branch creation, force-pushes or PR
  changes. Read-only inspection is open to anyone.

## Release

Publishing is event-driven, never routine. A push happens only when the Captain
authorizes a release of iGeek, or when a critical bug fix in CrabsTK or ASCIICrabs
must reach the public repos.

### Pre-flight gate (blocking — before every push)

Publishing is allowlist-driven. An absence of evidence that a path is private
is not evidence that it is safe to publish.

**Never write a private programme, research or product name into this repo** —
not in `AGENT_PLAN.md`, a design doc, a comment, a target name, a test name or a
commit message. Describe the behaviour in its own terms and never by the name of
the internal project it came from: a name in a public file is the disclosure. The
authoritative term list is outside the tree at
`~/.config/igeek-ipsweep/tokens.txt`; never copy it into a repository, an issue
or a transcript. If a private name is already committed, removing it later does
not unpublish it — report it to the Captain instead of scrubbing it quietly.
The open-source set and the closed-source silence rule in Dependencies
§Cross-repo references bind every file, fixture and message in this repo.

1. **Publish from an allowlist, never a denylist.** The release carries only
   paths named in `_Spec/PUBLISH_ALLOW.txt` (public design docs, templates, the
   README and the build wrappers). Anything not named is refused, including a
   directory added since the last release. A denylist fails the day someone
   creates a folder nobody thought to add to it — that is how the last leak
   happened: the ignore file guarded one directory and the private source moved
   into another.
2. **Check the refs being pushed, not the working tree.** For every ref in the
   push: `git ls-tree -r --name-only origin/<branch>` and compare against the
   allowlist. `git status` and the editor's file list prove nothing — a file
   deleted in a later commit is still published, and a branch you did not mean
   to push can still be reachable.
3. **Sweep history, not HEAD.** Run the IP sweep over every commit and every
   ref in the push:

   ```
   python3 Tools/ip_sweep.py --tokens ~/.config/igeek-ipsweep/tokens.txt \
       --allow ~/.config/igeek-ipsweep/allow.txt <repo> --history
   ```

   The token and allowlist files live outside the tree
   (`~/.config/igeek-ipsweep/`) and never enter a repository. Private research
   content is never published, whatever the reason.
4. Build and test green: `cmake -S _Seams -B <build-dir> -DCMAKE_BUILD_TYPE=Release`,
   `cmake --build <build-dir> -j8`, `<build-dir>/iGeek` — see Definition of done.
5. `_Spec/PUBLISH_CHECKLIST.md` ticked through the build gate.
6. Captain reviews the diff and authorizes; only `master-agent` or the Captain
   executes commits, pushes and sync PRs (see Git Protocol).
7. **Verify from outside.** After the push, clone the public URL to a scratch
   directory and run the allowlist check against *that* clone. The only tree
   that matters is the one a stranger can fetch.

### If something private is published anyway

A push is a disclosure, not a mistake you can take back. Assume every clone,
fork, mirror, archive and API response already has a copy.

1. Record the fact and the date in `_Agent/` — the date matters to counsel, and
   it is the only part of the incident that cannot be reconstructed later.
2. Make the repository or branch private, delete forks through the host's fork
   network, and request removal of cached archives. None of this is a rollback.
3. Prefer rotation over history rewriting: create a clean repository, push only
   the allowlisted tree, and archive the old one private. A force-push does not
   delete objects — unreferenced objects remain fetchable by SHA until the host
   garbage-collects, so treat a rewritten branch as still published.
4. Notify counsel before making any patent, licensing or takedown decision. Do
   not reason about novelty or filing windows from a wiki page, and do not
   assume a grace period that exists in one jurisdiction exists in another.


### Repo sync PRs

Publish iGeek first. Open a CrabsTK or ASCIICrabs sync PR **only** when:

- iGeek is being updated and the release carries changes in the corresponding
  tree, or
- a critical bug is fixed in CrabsTK or ASCIICrabs.

Do not open sync PRs on a routine or periodic basis.

## Definition of done

`<build-dir>/iGeek` builds and prints `Unit tests completed successfully!
(:-)+=<` with exit 0, and any world you touched still passes its own checks
binary (`BoatWorldChecks`, `ArmPhysicsChecks`, ...). Report the exact commands and
exit codes.
