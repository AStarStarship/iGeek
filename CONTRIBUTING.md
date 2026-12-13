# Contributing to iGeek

iGeek is a headless, contiguous, data-driven RL gym and educational kit written
in header-only C++23 with **no C++ Standard Library**, built on ASCIICrabs and
CrabsTK. Contributions are welcome under the project license (see `LICENSE`).

## Ground rules

- **C++, ASCIICrabs, CrabsTK, and iGeek only.** No third-party libraries, package
  managers, vendored code, or header-only external dependencies. Missing
  functionality is implemented in-house and exposed through `Gym` / `Policy`.
- **No C++ Standard Library** in the gym and world code. Use the Crabs containers
  and width-coded types (`CHA`, `ISC`, `IUD`, `BOL`, `FPC`, `ISZ`).
- **Chimera+ naming.** Immutable → `CamelCase`; mutable → `lower_snake_case`;
  types are short CAPS width-codes; structs `CamelCase` with `T`/`A` prefixes;
  functions `CamelCase` with `_NC`/`C` markers; locals `snake_case`. See
  `ASCIICrabs/__ChimeraPlus.md`.
- **Every world declares a valid `EnvironmentManifest`** and ships a seam test.
- **Determinism.** A `Seeded` world must give bit-identical state for the same
  seed and action sequence. Build determinism checks with
  `-fno-fast-math -ffp-contract=off`.

## Build and test

```
cmake -S _Seams -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j8
./build/iGeek
```

A green run prints one `PASS` line per check and ends with
`Unit tests completed successfully! (:-)+=<`, exit 0. Do not merge a change that
turns the suite red.

## Adding a world

1. Subclass `Environment`; fill an `EnvironmentManifest` (observation/action
   sizes, reward range, determinism, max episode steps, seam number).
2. Add a `_Seams/<Module>/` seam module with `01.Core.hxx` and `02.Release.hxx`
   using the `const CHA*` convention (`_NilP` on pass, error string on fail),
   including a determinism check when the world is `Seeded`.
3. Register the module in `_Seams.cpp` and `_Seams.yaml`.
4. Optionally add a Flask viewer under `Worlds/<World>/<world>_server.py`.

## Adding an agent

Copy `RandomPolicyAgent.h/.hxx` and replace the sampling, or implement the
`Policy` interface (`Policy.h`) and drive it with `PPO`. Read shapes from the
`EnvironmentManifest` — never hard-code observation or action sizes.

## Submitting

- Open an Issue describing the change.
- Keep the seam suite green and add a check for any new contract.
- Per the License, contribute fixes and derived intellectual property back to
  the Repo as an Issue ticket ("Donated Ideas") so they become part of the
  Writings and Discoveries.
- Do not commit, push, or rewrite history without maintainer coordination.
