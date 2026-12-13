# ArmWorld

Status: **experimental** — generic 6-DOF (UR5e-class) arm world. Procedural
scene, solvable (start, goal) joint pair, 200 Hz rigid-body plant with a PD
executor, collision and tip-speed telemetry. Model-free: the world exposes
the plant and a goal; any planner or policy drives it from outside.

Build from the iGeek root:

    cmake -S _Seams -B build/arm -DCMAKE_BUILD_TYPE=Release
    cmake --build build/arm --target ArmPhysicsChecks ArmHeadless -j 4
    ctest --test-dir build/arm --output-on-failure

Viewer (single-user password, port 6000):

    python3 Worlds/Arm/ArmWorldServer.py

## Units

    ArmConfig.h            joint count, capsule sample count, limits
    ArmWorld.h/.hxx        AArmWorldEnv: scene + start/goal pair + metrics
    ArmWorldKinematics.hxx FK, analytic Jacobian, capsule samples, DH matrices
    ArmWorldPlant.hxx      mass matrix, Coriolis, gravity, PD step (FP64)
    ArmWorldScene.hxx      procedural archetypes, occupancy, exact SDF, EDT
    ArmWorldCollision.hxx  capsule-vs-solid tests, self-collision
    ArmWorldDraft.hxx      draft/scratch task variant
    ArmPhysicsDraft.hxx    draft dynamics checks

## Contract

Joints are absolute angles in radians, clamped to the UR5e datasheet limits
(150 N m shoulder, 28 N m wrist, ~3.15 rad/s). Link `i` spans joint `i` to
joint `i+1`; its COM sits at the segment midpoint and `inertia[i]` is the
scalar COM spin inertia, so `M[i][i]` is never auto-derived from a uniform
rod. Plant integration is FP64 with fixed 5 ms steps.

The world is model-free: `AArmWorldEnv::Metrics()` is the whole telemetry surface
(frames, tracking RMS, tip speed, collisions, collision-free frames).
