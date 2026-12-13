# BoatWorld

A native iGeek benchmark world for comparing autopilots, robots and other
agents on a common marine task: pilot a low-poly boat across a wave sea to a
goal, without crashing ashore or getting trapped in an island's lagoon bay.

BoatWorld is an *environment only*. It contains a boat, an ocean, an island and
a reward signal — no autopilot, no route planner, no hidden controller. An agent
joins the Room and drives every frame through the discrete action interface (or
the raw continuous `StepControl` for learned policies and physics tests).

## The world

- Ocean: four directional deep-water waves (sum of sines, exact and replayable),
  with shallow-water attenuation by local depth.
- Island: a single analytic seabed function — a low-poly island crest ~22 m with
  two silhouette ridges, a lagoon bay (floor -6 m) with an entrance channel, and
  a sill across the channel mouth raised to 1 m of water.
- Boat: a 6.5 m planing skiff. 3-DOF planar manoeuvring model (surge/sway/yaw)
  with added mass, quadratic drag, rudder side force, wave drift, and
  shallow-water drag. Draft lifts on plane (1.35 m at rest -> 0.55 m fast).

## The trap

The sill has 1 m of water. A boat at rest drafts 1.35 m, so it cannot cross the
sill slowly; it must build speed and cross on plane. A boat that loses speed
inside the bay is stuck (grounded, terminal `trapped`). This is the trapping
mechanism — physics, not a scripted wall.

## Interface

Discrete actions are `throttle (astern/idle/ahead) x rudder (port/midships/
starboard)` = 9 actions. `StepControl(TBoatControl)` exposes the continuous
throttle/rudder fractions. The observation (24 floats) carries surge/sway/yaw
rate, heading, wave slope, five depth probes, goal bearing/distance, and
grounding/bay flags.

Terminal states: `goal`, `collision`, `beached`, `trapped`, `timeout`, `invalid`.
Crashing into the shore at speed is `collision`; losing way and grounding
inshore is `beached` (or `trapped` inside the bay / on the sill).

## Build / test

The world is wired into the seam rollup (`_Seams/BoatWorld/`). A standalone
headless harness builds as the `BoatHeadless` target in `_Seams/CMakeLists.txt`
and runs the scenario sweep plus a throughput benchmark. The seam suite
(`_Seams/BoatWorld/Tests.hxx`) is run by the main `iGeek` test binary.
