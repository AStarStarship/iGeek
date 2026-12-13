# Presentation evidence: CarWorld classical control

Copyright AStarship <https://astarship.net>.

## Native car simulation and classical control — newly measured

AStarship's in-house iGeek/TileWorld/ASCII Crabs stack runs a deterministic,
headless, continuous 2D car plant with four friction-limited tire contacts.
It does not rely on a model server or external physics engine.

- **900/900 goal stops**, 100 initial-pose seeds on each of nine fixed fixtures:
  straight, curves, obstacle detour, gravel, ice, uphill, downhill, launch and
  ice-plus-curves. Worst final goal error 0.9554 m; final speeds below 0.1 m/s.
- **75,109.8 control frames/s**, median of three one-thread CPU runs: about
  **1,502x simulated real time**. Each frame has four FP64 RK4 substeps.
  Includes fixture setup/planning and driver/physics/observations, excludes
  process startup and CSV/trace logging. This is NOT neural training throughput.
- **Physics-sensitive negative controls:** from 10 m/s, two seconds of full
  braking yields approximately 0 m/s on asphalt versus 7.875 m/s on ice;
  unequal left/right grip causes yaw. Fixed-throttle obstacle driving crashes;
  the reference driver detours or stops for an unexpected wall.
- Both classical speed-command and raw-actuator Gym interfaces perform finite
  native PPO updates. **No learned car autopilot has been demonstrated.**
- Release and sanitizer builds pass four CTest entries; the frozen source
  archive rebuilds and passes independently. BikeWorld/PacWorld regressions pass.

The successful drives use a CLASSICAL controller. The fixed-fixture sample
is not random-road coverage, a deployment guarantee, calibrated real-car
validation, precision parking or a GPU benchmark.

Executable: `CarWorld/build/carworld` (built via CMake, see below).

Run from the iGeek root:

```sh
cmake -S CarWorld -B CarWorld/build -DCMAKE_BUILD_TYPE=Release
cmake --build CarWorld/build -j
CarWorld/build/carworld --scenario all --episodes 100 --seed 7
```

Evidence artifacts (per-ride CSV, verification summary, frozen build inputs)
are written under `CarWorld/build/verified_*/` by the verification run.

Model equations, assumptions, build commands and limits: `Headless.md`.

## Next evidence needed

1. Train a raw-action driving policy over complete episodes; address native
   PPO's per-rollout reset/horizon limitation explicitly, without conflating
   short interface smoke with full-route learning.
2. Predeclare held-out layouts, low-grip corners, obstruction cases, seeds,
   vehicle-parameter distributions and sensor errors. Compare learned policies
   with the classical driver under matched budgets.
3. For 3D, add calibrated contact normals, suspension/load transfer and 6-DOF
   chassis dynamics, preserving this planar archive as the regression baseline.

All current driving evidence is CPU-only.
