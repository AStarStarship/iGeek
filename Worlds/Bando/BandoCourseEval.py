#!/usr/bin/env python3
"""BandoCourseEval — headless scoring of BandoWorld autopilot test courses.

Two pilots fly the same verified BandoCourseGen course on the authoritative
physics plant, scored by rules identical to the cockpit frontend:

  * cockpit  — Python mirror of the frontend WaypointAutopilot control law
               (Website/Static/DroneWorld/DroneHitl.js) driving
               DroneWorldSim (quad_physics, dt=0.01, sticks,
               AltHold).  This is the law a human actually flies with in the
               /droneWorld cockpit, so its receipts measure the shipped
               autopilot against the course.
  * tracker  — governed pure-pursuit reference (quad_physics.Tracker +
               qp.Sim, TraceGen pattern) as a strong upper-bound baseline.

Gate scoring mirrors GateProgress.Update exactly: sequential gate order,
forward plane crossing within the +-0.05 m sign band, clean pass inside the
aperture with the 0.08 m margin, frame contact inside the +0.22 m band.
Crossing offsets (lateral/vertical metres) are recorded per gate for
diagnostics.  Episodes end on all-gates-clean (completed), plant crash,
goal reach or the step cap.

Receipts: one JSON object per run + summary aggregates, written under
BandoCourseRuns/<UTC stamp>/.  Deterministic per (seed, archetype, preset).
"""
import argparse
import datetime
import json
import math
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
for _p in (HERE, os.path.join(HERE, "bandos")):
    if _p not in sys.path:
        sys.path.insert(0, _p)

import DroneWorldSim as bws        # noqa: E402
import BandoSceneGen as bsg        # noqa: E402
import BandoCourseGen as bcg       # noqa: E402
import quad_physics as qp          # noqa: E402

# --- frontend constants (BandoHitl.js WaypointAutopilot / BandoMath.js) ----
WAYPOINT_ADVANCE_M = 1.15
SPEED_MAX = 2.5
SPEED_BASE = 0.65
SPEED_GAIN = 0.75
POS_GAIN = 0.62
VEL_GAIN = 0.95
THR_Z_GAIN = 0.20
THR_VZ_GAIN = 0.095
THR_LO, THR_HI = 0.18, 0.82
YAW_GAIN = 1.25
YAW_RATE_GAIN = 0.24
YAW_STICK_LIMIT = 0.65
TILT_SCALE = 1.0 / 9.81
STICK_LIMIT = 0.48
FINAL_DIST_M = 0.85
HEADING_MIN_DIST = 0.25
# --- frontend GateProgress constants (BandoHitl.js) -------------------------
SIGN_BAND = 0.05
CLEAN_MARGIN = 0.08
FRAME_MARGIN = 0.22


def quat_to_R_mirror(q):
    """BandoMath.js QuatToR (wxyz, body-to-world)."""
    w, x, y, z = (float(v) for v in q)
    return np.array([
        [1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)],
        [2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)],
        [2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)],
    ])


def angle_wrap(a):
    while a > math.pi:
        a -= 2 * math.pi
    while a < -math.pi:
        a += 2 * math.pi
    return a


def _clamp(v, lo, hi):
    return lo if v < lo else (hi if v > hi else v)


class CockpitAutopilot:
    """Line-for-line mirror of WaypointAutopilot.Control (BandoHitl.js)."""

    def __init__(self, path):
        self.path = np.asarray(path, dtype=np.float64)   # (N,3)
        self.index = 0
        self.completed = False

    def reset_nearest(self, pos):
        pos = np.asarray(pos, dtype=np.float64)
        d = np.hypot(self.path[:, 0] - pos[0], self.path[:, 1] - pos[1])
        self.index = int(np.argmin(d))
        self.index = min(self.index, len(self.path) - 1)
        self.completed = False

    def control(self, pos, vel, quat, omega):
        pos = np.asarray(pos, dtype=np.float64)
        vel = np.asarray(vel, dtype=np.float64)
        omega = np.asarray(omega, dtype=np.float64)
        P = self.path
        n = len(P)
        while self.index < n - 1:
            d = math.hypot(P[self.index + 1][0] - pos[0],
                           P[self.index + 1][1] - pos[1])
            if d > WAYPOINT_ADVANCE_M:
                break
            self.index += 1
        target = P[min(self.index + 2, n - 1)]
        delta = target - pos
        distance = math.hypot(delta[0], delta[1])
        final = P[-1]
        final_distance = math.hypot(final[0] - pos[0], final[1] - pos[1])
        if final_distance < FINAL_DIST_M and self.index >= n - 2:
            self.completed = True
        speed = 0.0 if self.completed else min(SPEED_MAX,
                                               SPEED_BASE + distance * SPEED_GAIN)
        if distance > 0.001:
            dx, dy = delta[0] / distance * speed, delta[1] / distance * speed
        else:
            dx = dy = 0.0
        ax = delta[0] * POS_GAIN + (dx - vel[0]) * VEL_GAIN
        ay = delta[1] * POS_GAIN + (dy - vel[1]) * VEL_GAIN
        R = quat_to_R_mirror(quat)
        yaw = math.atan2(R[1][0], R[0][0])
        co, si = math.cos(yaw), math.sin(yaw)
        bodyX = co * ax + si * ay
        bodyY = -si * ax + co * ay
        heading = (math.atan2(delta[1], delta[0])
                   if distance > HEADING_MIN_DIST else yaw)
        yaw_err = angle_wrap(heading - yaw)
        return {
            "throttle": _clamp(0.5 + (target[2] - pos[2]) * THR_Z_GAIN
                               - vel[2] * THR_VZ_GAIN, THR_LO, THR_HI),
            "yaw": _clamp(yaw_err * YAW_GAIN - omega[2] * YAW_RATE_GAIN,
                          -YAW_STICK_LIMIT, YAW_STICK_LIMIT),
            "roll": _clamp(-bodyY * TILT_SCALE, -STICK_LIMIT, STICK_LIMIT),
            "pitch": _clamp(bodyX * TILT_SCALE, -STICK_LIMIT, STICK_LIMIT),
            "mode": "AltHold",
        }


class GateScorer:
    """Mirror of GateProgress.Update (BandoHitl.js): sequential gates,
    forward crossing in the sign band, clean inside margin, frame band."""

    def __init__(self, gates):
        self.gates = list(gates)
        self.next = 0
        self.completed = False
        self.results = [None] * len(self.gates)
        self.events = []

    def update(self, prev, pos):
        if self.completed or self.next >= len(self.gates):
            return None
        g = self.gates[self.next]
        yaw = float(g["yaw"])
        c = np.asarray(g["center"], dtype=np.float64)
        n = np.array([math.cos(yaw), math.sin(yaw), 0.0])
        prev = np.asarray(prev, dtype=np.float64)
        pos = np.asarray(pos, dtype=np.float64)
        before = float(np.dot(prev - c, n))
        after = float(np.dot(pos - c, n))
        if before > SIGN_BAND or after < -SIGN_BAND or abs(after - before) < 1e-8:
            return None
        t = _clamp((0.0 - before) / (after - before), 0.0, 1.0)
        p = prev + t * (pos - prev)
        d = p - c
        lateral = -n[1] * d[0] + n[0] * d[1]
        vertical = float(d[2])
        inside = (abs(lateral) < g["width"] / 2 - CLEAN_MARGIN
                  and abs(vertical) < g["height"] / 2 - CLEAN_MARGIN)
        near = (abs(lateral) < g["width"] / 2 + FRAME_MARGIN
                and abs(vertical) < g["height"] / 2 + FRAME_MARGIN)
        if not inside and not near:
            return None
        clean = bool(inside)
        self.results[self.next] = {
            "gate_id": g["gate_id"], "type": g["type"],
            "result": "clean" if clean else "frame",
            "lateral_m": round(float(lateral), 3),
            "vertical_m": round(vertical, 3),
        }
        self.events.append({"gate": self.next, "clean": clean,
                            "lateral_m": round(float(lateral), 3)})
        if clean:
            self.next += 1
            if self.next >= len(self.gates):
                self.completed = True
        return {"gate": self.next - 1 if clean else self.next, "clean": clean}

    def per_gate(self):
        out = []
        for i, g in enumerate(self.gates):
            r = self.results[i]
            out.append(r if r else {"gate_id": g["gate_id"], "type": g["type"],
                                    "result": "not_crossed"})
        return out


def _receipt_base(seed, archetype, preset, pilot, sim_stack, course):
    return {
        "run_id": "%s_%s_%d_%s" % (pilot, archetype.replace("bando_", ""),
                                   seed, preset),
        "seed": seed, "archetype": archetype, "preset": preset,
        "pilot": pilot, "sim_stack": sim_stack,
        "course_id": course.get("course_id") if course else None,
        "course_schema": bcg.COURSE_SCHEMA,
        "path_mode": ((course.get("path") or {}).get("mode")
                      if course else None),
        "path_len_m": course.get("path_len_m") if course else None,
    }


def run_cockpit(seed, archetype, preset, max_steps=12000):
    """Fly the course with the mirrored cockpit autopilot on DroneWorldSim."""
    sim = bws.DroneWorldSim(seed=seed, archetype=archetype, course=preset)
    scene = sim.scene
    gates = scene["gates"]
    z = float(scene["flight_z"])
    ref = np.asarray(scene["ground_reference"], dtype=np.float64)
    path3 = np.column_stack([ref[:, 0], ref[:, 1], np.full(len(ref), z)])
    ap = CockpitAutopilot(path3)
    start = np.array([float(scene["start"][0]), float(scene["start"][1]), z])
    ap.reset_nearest(start)
    scorer = GateScorer(gates)
    prev = start.copy()
    min_cl = float("inf")
    max_tilt = 0.0
    max_speed = 0.0
    outcome = "timeout"
    steps = 0
    for k in range(int(max_steps)):
        st = sim.state()
        action = ap.control(st["pos"], st["vel"], st["quat"], st["omega"])
        st = sim.step(action)
        steps = k + 1
        scorer.update(prev, st["pos"])
        prev = np.asarray(st["pos"], dtype=np.float64)
        min_cl = min(min_cl, float(st["clearance_m"]))
        max_tilt = max(max_tilt, float(st["tilt_deg"]))
        max_speed = max(max_speed, float(np.linalg.norm(st["vel"])))
        if sim.crashed:
            outcome = "crashed"
            break
        if scorer.completed:
            outcome = "completed"
            break
    rec = _receipt_base(seed, archetype, preset, "cockpit",
                        "DroneWorldSim/quad_physics dt=0.01 sticks AltHold",
                        scene.get("course"))
    rec.update({
        "outcome": outcome,
        "t_s": round(float(sim.t), 2), "steps": steps,
        "waypoint_autopilot_reached_goal": bool(ap.completed),
        "gates_passed": scorer.next, "gates_total": len(gates),
        "gate_clean": sum(1 for r in scorer.per_gate() if r["result"] == "clean"),
        "per_gate": scorer.per_gate(),
        "min_clearance_m": round(min_cl, 3) if min_cl < float("inf") else None,
        "max_tilt_deg": round(max_tilt, 1),
        "max_speed_mps": round(max_speed, 2),
        "crash": sim.crash,
        "crashed": bool(sim.crashed),
    })
    return rec


def _nearest_collider_info(scene, p):
    best, best_d = None, 1e9
    for c in scene["colliders"]:
        d = bws._collider_distance(c, p)
        if d < best_d:
            best, best_d = c, d
    if best is None:
        return None
    out = {"type": best.get("type"), "kind": best.get("kind")}
    for k in ("model_id", "part", "role", "gate_id"):
        if best.get(k) is not None:
            out[k] = best[k]
    out["distance_m"] = round(float(best_d), 3)
    return out


def run_tracker(seed, archetype, preset, v_max=2.2, max_steps=15000):
    """Governed reference pilot: quad_physics Tracker + Sim (TraceGen pattern)."""
    scene = bsg.generate_scene(seed, archetype=archetype)
    course = bcg.build(scene, preset=preset)
    gates = scene["gates"]
    z = float(scene["flight_z"])
    ref = np.asarray(scene["ground_reference"], dtype=np.float64)
    ref3 = np.column_stack([ref[:, 0], ref[:, 1], np.full(len(ref), z)])
    world = qp.CollisionWorld(scene["colliders"], scene["grid"], ground=0.0)
    simq = qp.Sim(world, qp.QuadParams())
    path = qp.Path(ref3)
    trk = qp.Tracker(path, v_max=v_max, z=z, corner_slow=True)
    start = np.array([path.P[0][0], path.P[0][1], z])
    d = path.P[1] - path.P[0]
    yaw0 = math.atan2(d[1], d[0])
    q0 = np.array([math.cos(yaw0 / 2), 0.0, 0.0, math.sin(yaw0 / 2)])
    x = np.concatenate([start, np.zeros(3), q0, np.zeros(3),
                        np.full(4, simq.p.w_hover)])
    goal = np.array([path.P[-1][0], path.P[-1][1], z])
    scorer = GateScorer(gates)
    prev = x[0:3].copy()
    min_cl = float("inf")
    max_tilt = 0.0
    s_prev = 0.0
    crash = None
    outcome = "timeout"
    steps = 0
    max_speed = 0.0
    for k in range(int(max_steps)):
        p_d, v_d, yaw_d, s_prev, _cross, _v = trk.target(
            x[0:3], s_prev, float(np.linalg.norm(x[3:6])))
        wcmd = simq.ctrl.command(x, p_d, v_d, yaw_d)
        x = simq.rk4(x, wcmd, 0.01)
        x[0:3], x[3:6], hit = world.resolve(x[0:3], x[3:6], simq.p.r_body)
        if hit and crash is None:
            crash = _nearest_collider_info(scene, x[0:3])
        cl = float(world.clearance(x[0:3])) - simq.p.r_body
        min_cl = min(min_cl, cl)
        max_speed = max(max_speed, float(np.linalg.norm(x[3:6])))
        R = qp.quat_to_R(x[6:10])
        tilt = math.degrees(math.acos(_clamp(float(R[2, 2]), -1.0, 1.0)))
        max_tilt = max(max_tilt, tilt)
        scorer.update(prev, x[0:3])
        prev = x[0:3].copy()
        steps = k + 1
        if crash is not None:
            outcome = "crashed"
            break
        if scorer.completed:
            outcome = "completed"
            break
        if (np.linalg.norm(x[0:3] - goal) < 0.8
                and np.linalg.norm(x[3:6]) < 0.35 and k > 100):
            outcome = "completed" if scorer.completed else "reached_goal"
            break
    rec = _receipt_base(seed, archetype, preset, "tracker",
                        "quad_physics Sim+Tracker dt=0.01 v_max=%.1f corner_slow" % v_max,
                        course)
    rec.update({
        "outcome": outcome,
        "t_s": round(steps * 0.01, 2), "steps": steps,
        "gates_passed": scorer.next, "gates_total": len(gates),
        "gate_clean": sum(1 for r in scorer.per_gate() if r["result"] == "clean"),
        "per_gate": scorer.per_gate(),
        "min_clearance_m": round(min_cl, 3) if min_cl < float("inf") else None,
        "max_tilt_deg": round(max_tilt, 1),
        "max_speed_mps": round(max_speed, 2),
        "crash": crash,
        "crashed": crash is not None,
    })
    return rec


def summarize(receipts):
    agg = {}
    for r in receipts:
        if "error" in r:
            key = (r.get("preset"), r.get("pilot"))
            a = agg.setdefault(key, {"runs": 0, "errors": 0})
            a["errors"] += 1
            a["runs"] += 1
            continue
        key = (r["preset"], r["pilot"])
        a = agg.setdefault(key, {"runs": 0, "completed": 0, "crashed": 0,
                                 "timeout": 0, "reached_goal": 0,
                                 "gates_passed": [], "gate_rate": [],
                                 "min_clearance": [], "t_s": []})
        a["runs"] += 1
        a[r["outcome"]] = a.get(r["outcome"], 0) + 1
        a["gates_passed"].append(r["gates_passed"])
        a["gate_rate"].append(r["gates_passed"] / max(1, r["gates_total"]))
        if r.get("min_clearance_m") is not None:
            a["min_clearance"].append(r["min_clearance_m"])
        a["t_s"].append(r["t_s"])
    out = {}
    for key, a in sorted(agg.items(), key=lambda kv: str(kv[0])):
        entry = {"preset": key[0], "pilot": key[1], "runs": a["runs"]}
        for f in ("completed", "crashed", "timeout", "reached_goal", "errors"):
            if a.get(f):
                entry[f] = a[f]
        if a.get("gate_rate"):
            entry["gate_rate_mean"] = round(float(np.mean(a["gate_rate"])), 3)
            entry["gates_passed_mean"] = round(float(np.mean(a["gates_passed"])), 2)
        if a.get("min_clearance"):
            entry["min_clearance_worst"] = round(float(np.min(a["min_clearance"])), 3)
        if a.get("t_s"):
            entry["t_s_mean"] = round(float(np.mean(a["t_s"])), 1)
        out["%s|%s" % (key[0], key[1])] = entry
    return out


def main():
    ap = argparse.ArgumentParser(description="BandoWorld course eval battery")
    ap.add_argument("--seeds", default="91001,91003")
    ap.add_argument("--archetypes", default="bando_chimney,bando_mixed")
    ap.add_argument("--presets", default="standard,precision")
    ap.add_argument("--pilots", default="cockpit,tracker")
    ap.add_argument("--max-steps", type=int, default=12000)
    ap.add_argument("--out", default=None)
    args = ap.parse_args()

    seeds = [int(s) for s in args.seeds.split(",") if s.strip()]
    archs = [a.strip() for a in args.archetypes.split(",") if a.strip()]
    presets = [p.strip() for p in args.presets.split(",") if p.strip()]
    pilots = [p.strip() for p in args.pilots.split(",") if p.strip()]

    stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    outdir = args.out or os.path.join(HERE, "BandoCourseRuns", stamp)
    os.makedirs(outdir, exist_ok=True)

    receipts = []
    for seed in seeds:
        for arch in archs:
            for preset in presets:
                for pilot in pilots:
                    t0 = datetime.datetime.now(datetime.timezone.utc)
                    try:
                        if pilot == "cockpit":
                            rec = run_cockpit(seed, arch, preset,
                                              max_steps=args.max_steps)
                        elif pilot == "tracker":
                            rec = run_tracker(seed, arch, preset,
                                              max_steps=args.max_steps)
                        else:
                            raise ValueError("unknown pilot %r" % pilot)
                    except Exception as exc:
                        rec = {"run_id": "%s_%s_%d_%s" % (pilot, arch, seed, preset),
                               "seed": seed, "archetype": arch,
                               "preset": preset, "pilot": pilot,
                               "error": "%s: %s" % (type(exc).__name__, exc)}
                    rec["wall_s"] = round(
                        (datetime.datetime.now(datetime.timezone.utc) - t0).total_seconds(), 1)
                    receipts.append(rec)
                    print("%-46s %-10s gates %d/%d clean %d cl=%s t=%ss" % (
                        rec["run_id"], rec.get("outcome", "error"),
                        rec.get("gates_passed", -1), rec.get("gates_total", -1),
                        rec.get("gate_clean", -1),
                        rec.get("min_clearance_m"), rec.get("t_s")),
                        flush=True)

    summary = {"generated_at": stamp, "n_runs": len(receipts),
               "scoring": {"sign_band_m": SIGN_BAND,
                           "clean_margin_m": CLEAN_MARGIN,
                           "frame_margin_m": FRAME_MARGIN},
               "aggregate": summarize(receipts)}
    with open(os.path.join(outdir, "receipts.json"), "w") as f:
        json.dump(receipts, f, indent=1)
    with open(os.path.join(outdir, "summary.json"), "w") as f:
        json.dump(summary, f, indent=1)
    print("\n=== SUMMARY ===")
    print(json.dumps(summary["aggregate"], indent=1))
    print("receipts: %s" % os.path.join(outdir, "receipts.json"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
