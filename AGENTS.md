# iGeek

Headless, contiguous, data-driven RL gym and game engine for building,
measuring and learning agents on parallel systems. Written in C++23 on CrabsTK
and the ASCIICrabs C++ API; no C++ standard library in the core. The same
package doubles as a portable robotics/simulation engine for games and
scientific computing.

## Dependencies — in-house, C++ only

**Hard rule: C++, ASCIICrabs, CrabsTK and iGeek only.** No exception for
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
  check (269 on 2026-12-12) and ends with
  `Unit tests completed successfully! (:-)+=<`, exit 0.
- Also verified building: `ArmHeadless`, `BoatWorldChecks`.
- **Known-stale targets** (path drift after the `Worlds/` rename — the targets
  reference the old directory names):

  | Target | Missing include | World is now |
  |---|---|---|
  | `ArmPhysicsChecks` | `_Seams/ArmWorld2D/PhysicsChecks.cpp` | `_Seams/Arm2D/` |
  | `BoatHeadless` | `Worlds/BoatWorld/BoatHeadless.cpp` | `Worlds/Boat/` |
  | `PsiArmWorldChecks` | `Worlds/Arm/PsiArmWorld.hxx` | `Worlds/Arm/` |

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

## Definition of done

`<build-dir>/iGeek` builds and prints `Unit tests completed successfully!
(:-)+=<` with exit 0, and any world you touched still passes its own checks
binary (`BoatWorldChecks`, `ArmPhysicsChecks`, ...). Report the exact commands and
exit codes.
