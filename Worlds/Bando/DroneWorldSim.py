#!/usr/bin/env python3
"""DroneWorldSim — live RC flight layer over the verified quad_physics plant.

CPU-only, numpy only, deterministic, importable headless (no torch).  One
6-DoF quad from quad_physics.py (rigid body, 4 rotors with first-order lag,
thrust saturation, quadratic drag, analytic primitive collisions) is stepped
at a fixed dt = 0.01 s from stick commands.  BandoSceneGen.py supplies the
64x64 BANDO scene and its analytic colliders; this module only adds the
missing pilot interface.

Modes
-----
Acro     rate command: roll/pitch/yaw sticks -> deg/s, throttle -> collective.
Angle    attitude command: roll/pitch sticks -> deg, yaw stick -> yaw rate,
         throttle -> collective.
AltHold  attitude command + altitude hold: the throttle stick is centred
         (0.5 = hold); off-centre it moves a target altitude at up to
         1.5 m/s and a PD vertical loop (quad_physics cascade gains) tracks
         it.  This is ArduPilot-style AltHold, not a spring-loaded stick.

Body convention (quad_physics): x forward, y left, z up, R = Rz Ry Rx.
Positive pitch is nose-down (forward flight), positive roll is right-wing
down, positive body-z rate turns the nose left.  A mode-2 RadioMaster maps to
right stick right = roll right, right stick up = nose-down pitch, left stick
right = yaw right, left stick up = throttle up.

Stick dict: {throttle 0..1, roll -1..1, pitch -1..1, yaw -1..1, mode}.
The throttle->collective curve is quadratic (T = tmax * throttle^2), matching
a real ESC whose rotor speed, and therefore thrust, rises with stick travel.
"""
import argparse
import json
import math
import os
import sys

import numpy as np

_HERE = os.path.dirname(os.path.abspath(__file__))
for _p in (_HERE, os.path.join(_HERE, "bandos")):
    if _p not in sys.path:
        sys.path.insert(0, _p)

import quad_physics as qp          # noqa: E402  (single physics source of truth)
import BandoSceneGen as bsg        # noqa: E402  (bando scene generator + models)
import BandoCourseGen as bcg       # noqa: E402  (typed gate test courses)

GRAV = qp.GRAV
DT = 0.01
GROUND_PAD_M = 0.30                # crash if the airframe drops below this
MODES = ("Acro", "Angle", "AltHold")


def _clip(v, lo, hi):
    return lo if v < lo else (hi if v > hi else v)


def _mode_name(mode):
    """Accept 'Angle' / 'angle' / 'AltHold' / 'alt_hold' / 1..3 (1-based)."""
    if isinstance(mode, (int, np.integer)):
        i = int(mode)
        return MODES[i - 1] if 1 <= i <= len(MODES) else None
    s = str(mode).strip().lower().replace("_", "").replace("-", "").replace(" ", "")
    return {"acro": "Acro", "rate": "Acro",
            "angle": "Angle", "attitude": "Angle", "stabilize": "Angle",
            "althold": "AltHold", "alt": "AltHold"}.get(s)


def _R_from_euler(roll, pitch, yaw):
    """R = Rz(yaw) Ry(pitch) Rx(roll), the convention of quad_physics."""
    cr, sr = math.cos(roll), math.sin(roll)
    cp, sp = math.cos(pitch), math.sin(pitch)
    cy, sy = math.cos(yaw), math.sin(yaw)
    return np.array([
        [cy * cp, cy * sp * sr - sy * cr, cy * sp * cr + sy * sr],
        [sy * cp, sy * sp * sr + cy * cr, sy * sp * cr - cy * sr],
        [-sp, cp * sr, cp * cr],
    ])


def _collider_distance(c, p):
    """Signed distance to one analytic box/cylinder (negative = inside)."""
    d = np.asarray(p, dtype=np.float64) - np.asarray(c["center"], dtype=np.float64)
    if c["type"] == "box":
        a = float(c.get("yaw", 0.0))
        co, si = math.cos(a), math.sin(a)
        local = np.array([co * d[0] + si * d[1], -si * d[0] + co * d[1], d[2]])
        q = np.abs(local) - np.asarray(c["half"], dtype=np.float64)
        return float(np.linalg.norm(np.maximum(q, 0.0)) + min(float(q.max()), 0.0))
    dr = math.hypot(d[0], d[1]) - float(c["radius"])
    dz = abs(d[2]) - 0.5 * float(c["height"])
    return float(math.hypot(max(dr, 0.0), max(dz, 0.0)) + min(max(dr, dz), 0.0))


def _rounded(o, nd=4):
    """Recursively round floats / unwrap numpy scalars for compact JSON."""
    if isinstance(o, dict):
        return {str(k): _rounded(v, nd) for k, v in o.items()}
    if isinstance(o, (list, tuple)):
        return [_rounded(v, nd) for v in o]
    if isinstance(o, (bool, np.bool_)):
        return bool(o)
    if isinstance(o, (int, np.integer)):
        return int(o)
    if isinstance(o, (float, np.floating)):
        return round(float(o), nd)
    return o


_OBJ_KEYS = ("kind", "primitive", "center", "size", "dims", "yaw", "pitch",
             "color", "segments", "hollow", "inner_radius", "bore_diameter_m",
             "model_id", "canopy_r", "trunk_r", "height", "canopy_base")


class DroneWorldSim:
    """One shared, deterministic free-flight session over a BANDO scene."""

    def __init__(self, seed=None, archetype="bando_chimney", model_ids=None,
                 params=None, max_tilt_deg=35.0, rate_max_deg_s=280.0,
                 yaw_rate_max_deg_s=160.0, vz_max=1.5,
                 alt_min=0.40, alt_max=12.0, course=None):
        self.params = params or qp.QuadParams()
        self.max_tilt_deg = float(max_tilt_deg)
        self.rate_max_deg_s = float(rate_max_deg_s)
        self.yaw_rate_max_deg_s = float(yaw_rate_max_deg_s)
        self.vz_max = float(vz_max)
        self.alt_min = float(alt_min)
        self.alt_max = float(alt_max)
        # Inner-loop gains copied from quad_physics.Controller (rate loop is
        # the acro addition; Angle/AltHold reuse the verified attitude gains).
        self.kp_rate = 9.0          # 1/s on body-rate error
        self.kp_att = 42.0          # 1/s^2 on attitude error (Controller)
        self.kd_att = 9.5           # 1/s on body-rate error (Controller)
        self.kp_z = 2.4             # 1/s^2 vertical position (Controller kp_p)
        self.kd_z = 2.8             # 1/s vertical velocity (Controller kd_v)
        self.mode = "AltHold"    # hands-off stable default; stick still centres
        self.scene = None
        self.world = None
        self.sim = None
        self.x = None
        self.scene_version = 0
        self.course_preset = None
        self.course_manifest = None
        if seed is not None:
            self.reset(seed, model_ids=model_ids, archetype=archetype,
                       course=course)

    # -- scene -----------------------------------------------------------
    def _generate_scene(self, seed, archetype, model_ids):
        """BandoSceneGen has no model-list argument; constrain its model table
        for the duration of the call (module global, guarded by the caller's
        lock) instead of duplicating the placement logic."""
        if not model_ids:
            return bsg.generate_scene(seed, archetype=archetype)
        library = bsg.load_models()
        ids = [str(m) for m in model_ids]
        bad = [m for m in ids if m not in library]
        if bad:
            raise ValueError("unknown model id(s) %s; available: %s"
                             % (", ".join(bad), ", ".join(library)))
        if len(set(ids)) != len(ids):
            raise ValueError("duplicate model id in list")
        arch = "bando_mixed" if archetype in (None, "mixed", "bando_mixed") else archetype
        if arch == "bando_chimney" and "AbandonedFactory" not in ids:
            raise ValueError("bando_chimney requires the AbandonedFactory model")
        chosen = {k: library[k] for k in ids}
        original = bsg.load_models
        bsg.load_models = lambda path=bsg.MODEL_PATH: chosen
        try:
            return bsg.generate_scene(seed, archetype=arch)
        finally:
            bsg.load_models = original

    def reset(self, seed, model_ids=None, archetype=None, grid=64, course=None):
        """Build a scene, spawn at its start pose, zero the state.

        course: None/False -> legacy free-flight scene (no gates); True or a
        preset name ("cruise"/"standard"/"precision") -> attach a typed,
        verified gate course (BandoCourseGen) before the collision world is
        built, so gate frame colliders are physical from step zero.
        """
        if int(grid) != 64:
            raise ValueError("BandoSceneGen scenes are fixed at 64x64 "
                             "(requested grid=%r)" % (grid,))
        arch = archetype or "bando_chimney"
        scene = self._generate_scene(int(seed), arch, model_ids)
        self.course_preset = None
        self.course_manifest = None
        if course:
            preset = "standard" if course is True else str(course)
            self.course_manifest = bcg.build(scene, preset=preset)
            self.course_preset = preset
        self.scene = scene
        self.seed = int(seed)
        self.archetype = scene["archetype"]
        self.map_id = scene["map_id"]
        self.model_ids = [m["model_id"] for m in scene["bando_models"]]
        self.world = qp.CollisionWorld(scene["colliders"], scene["grid"], ground=0.0)
        self.sim = qp.Sim(self.world, self.params)
        self.chimney = self._find_chimney(scene)
        self.start = np.array([float(scene["start"][0]), float(scene["start"][1]),
                               float(scene["flight_z"])], dtype=np.float64)
        self.x = np.concatenate([self.start, np.zeros(3),
                                 np.array([1.0, 0.0, 0.0, 0.0]),
                                 np.zeros(3),
                                 np.full(4, self.params.w_hover)])
        self.t = 0.0
        self.steps = 0
        self.crashed = False
        self.crash = None
        self.alt_target = float(self.start[2])
        self.scene_version += 1
        return self.scene_public()

    @staticmethod
    def _find_chimney(scene):
        best = None
        for o in scene["objects"]:
            tags = o.get("tags") or {}
            if not tags.get("hollow"):
                continue
            d = o.get("dims") or {}
            inner = float(o.get("inner_radius") or d.get("inner_r") or 0.0)
            h = float(d.get("h") or o.get("size", [0, 0, 0])[2])
            c = o["center"]
            rec = {"model_id": o.get("model_id"), "xy": [float(c[0]), float(c[1])],
                   "z0": float(c[2] - 0.5 * h), "z1": float(c[2] + 0.5 * h),
                   "inner_radius": inner, "bore_diameter_m": 2.0 * inner,
                   "height_m": h}
            if best is None or inner > best["inner_radius"]:
                best = rec
        return best

    def scene_public(self):
        """JSON-safe scene for the page (render objects + spawn + chimney)."""
        sc = self.scene
        if sc is None:
            raise RuntimeError("reset() first")
        objects = []
        for o in sc["objects"]:
            objects.append(_rounded({k: o[k] for k in _OBJ_KEYS if k in o}))
        g = int(sc["grid"])
        chimney = dict(self.chimney) if self.chimney else None
        p = self.params
        out = {
            "seed": int(self.seed), "map_id": sc["map_id"],
            "scene_id": "%s:%d" % (sc["map_id"], self.scene_version),
            "archetype": sc["archetype"], "grid": g,
            "arena": [g, g, 16], "flight_z": float(sc["flight_z"]),
            "start": [float(sc["start"][0]), float(sc["start"][1]),
                      float(sc["flight_z"])],
            "goal": [float(sc["goal"][0]), float(sc["goal"][1]),
                     float(sc["flight_z"])],
            "objects": objects,
            "bando_models": [{"model_id": m["model_id"],
                              "center": [float(v) for v in m["center"]],
                              "yaw_deg": float(m["yaw_deg"]),
                              "footprint": [float(v) for v in m["footprint"]],
                              "height": float(m["height"]),
                              "primitive_count": int(m["primitive_count"])}
                             for m in sc["bando_models"]],
            "chimney": chimney,
            "vertical_flight_line": _rounded(sc["vertical_flight_line"]),
            "verification": _rounded(sc["verification"]),
            "drone": {"r_body": float(p.r_body), "r_ground": float(p.r_ground),
                      "mass_kg": float(p.m), "arm_m": float(p.arm),
                      "tmax_n": round(float(p.tmax), 3),
                      "tw_ratio": round(float(p.tmax / (p.m * GRAV)), 3),
                      "w_hover_rad_s": round(float(p.w_hover), 2)},
            "modes": list(MODES), "dt": DT, "ground_pad_m": GROUND_PAD_M,
            "bounds": {"alt_min": self.alt_min, "alt_max": self.alt_max,
                       "vz_max": self.vz_max},
        }
        if sc.get("course"):
            out["course"] = _rounded(sc["course"])
        return out

    # -- mode ------------------------------------------------------------
    def set_mode(self, mode):
        name = _mode_name(mode)
        if name is None:
            raise ValueError("mode must be one of %s (got %r)"
                             % (", ".join(MODES), mode))
        if name != self.mode:
            self.mode = name
            if name == "AltHold" and self.x is not None:
                self.alt_target = float(self.x[2])
        return self.mode

    # -- state -----------------------------------------------------------
    def state(self):
        x = self.x
        p = self.params
        R = qp.quat_to_R(x[6:10])
        roll, pitch, yaw = qp.R_to_euler(R)
        pos, vel = x[0:3], x[3:6]
        clearance = float(self.world.clearance(pos)) - p.r_body
        out = {
            "t": round(self.t, 3), "steps": int(self.steps), "mode": self.mode,
            "pos": [round(float(v), 3) for v in pos],
            "vel": [round(float(v), 3) for v in vel],
            "quat": [round(float(v), 5) for v in x[6:10]],
            "omega": [round(float(v), 3) for v in x[10:13]],
            "tilt_deg": round(math.degrees(math.acos(
                _clip(float(R[2, 2]), -1.0, 1.0))), 1),
            "rotors": [round(float(v), 1) for v in x[13:17]],
            "roll_deg": round(math.degrees(roll), 1),
            "pitch_deg": round(math.degrees(pitch), 1),
            "yaw_deg": round(math.degrees(yaw), 1),
            "airspeed": round(float(np.linalg.norm(vel)), 3),
            "height_agl": round(float(pos[2]), 3),
            "clearance_m": round(clearance, 3),
            "alt_target": round(float(self.alt_target), 3),
            "crashed": bool(self.crashed),
            "crash": self.crash,
        }
        if self.chimney:
            c = self.chimney
            dxy = math.hypot(float(pos[0]) - c["xy"][0],
                             float(pos[1]) - c["xy"][1])
            inside = (dxy < c["inner_radius"] and
                      c["z0"] - 1e-9 <= float(pos[2]) <= c["z1"] + 1e-9)
            out["bore"] = {"d_xy": round(dxy, 3),
                           "inner_r": round(c["inner_radius"], 3),
                           "inside": bool(inside),
                           "gap_m": round(c["inner_radius"] - dxy, 3)}
        return out

    # -- flight ----------------------------------------------------------
    def _wcmd(self, thr, roll, pitch, yaw, dt):
        p = self.params
        I = p.I
        q = self.x[6:10]
        om = self.x[10:13]
        R = qp.quat_to_R(q)
        if self.mode == "Acro":
            rate = np.radians(np.array([
                roll * self.rate_max_deg_s,
                pitch * self.rate_max_deg_s,
                -yaw * self.yaw_rate_max_deg_s]))
            tau = I * (self.kp_rate * (rate - om)) + np.cross(om, I * om)
            return p.mix(thr * thr * p.tmax, tau)

        # Angle / AltHold: shared geometric attitude loop (quad_physics gains)
        roll_d = math.radians(roll * self.max_tilt_deg)
        pitch_d = math.radians(pitch * self.max_tilt_deg)
        yaw_now = qp.R_to_euler(R)[2]
        R_des = _R_from_euler(roll_d, pitch_d, yaw_now)
        eR = qp.vee(0.5 * (R_des.T @ R - R.T @ R_des))
        w_des = np.array([0.0, 0.0,
                          -yaw * math.radians(self.yaw_rate_max_deg_s)])
        tau = I * (-self.kp_att * eR + self.kd_att * (w_des - om)) \
            + np.cross(om, I * om)

        if self.mode == "Angle":
            thrust = thr * thr * p.tmax
        else:
            z, vz = float(self.x[2]), float(self.x[5])
            rate = 0.0
            if abs(thr - 0.5) > 0.05:
                rate = _clip((thr - 0.5) / 0.45, -1.0, 1.0) * self.vz_max
            self.alt_target = float(np.clip(self.alt_target + rate * dt,
                                            self.alt_min, self.alt_max))
            az = self.kp_z * (self.alt_target - z) + self.kd_z * (0.0 - vz)
            az = _clip(az, -2.6, 2.6)
            # collective along body z; divide by cos(tilt) so a banked quad
            # still holds altitude (f_world = R [0,0,T]).
            thrust = p.m * (GRAV + az) / max(0.35, float(R[2, 2]))
            thrust = _clip(thrust, 0.0, p.tmax)
        return p.mix(thrust, tau)

    def step(self, sticks=None, dt=DT):
        """Advance exactly one fixed-dt physics step from a stick dict."""
        if self.x is None:
            raise RuntimeError("reset() first")
        dt = float(dt)
        if not (0.0 < dt <= 0.02):
            raise ValueError("dt must be in (0, 0.02] s (fixed-step plant)")
        if self.crashed:
            return self.state()
        s = sticks or {}
        if not isinstance(s, dict):
            raise ValueError("sticks must be a dict")
        if s.get("mode") is not None:
            self.set_mode(s["mode"])
        try:
            thr = float(s.get("throttle", 0.5))
            roll = float(s.get("roll", 0.0))
            pitch = float(s.get("pitch", 0.0))
            yaw = float(s.get("yaw", 0.0))
        except (TypeError, ValueError):
            raise ValueError("sticks must be numeric")
        for name, v in (("throttle", thr), ("roll", roll),
                        ("pitch", pitch), ("yaw", yaw)):
            if not math.isfinite(v):
                raise ValueError("%s must be finite" % name)
        thr = _clip(thr, 0.0, 1.0)
        roll = _clip(roll, -1.0, 1.0)
        pitch = _clip(pitch, -1.0, 1.0)
        yaw = _clip(yaw, -1.0, 1.0)

        wcmd = self._wcmd(thr, roll, pitch, yaw, dt)
        xn = self.sim.rk4(self.x, wcmd, dt)
        pre_clear = float(self.world.clearance(xn[0:3]))
        pn, vn, _wall = self.world.resolve(xn[0:3], xn[3:6], self.params.r_body)
        xn[0:3], xn[3:6] = pn, vn
        self.x = xn
        self.t += dt
        self.steps += 1

        if float(xn[2]) <= GROUND_PAD_M:
            self._crash("ground")
        elif pre_clear <= self.params.r_body + 1e-9:
            self._crash("collision", self._nearest_collider(xn[0:3]))
        return self.state()

    def run(self, n, sticks=None, dt=DT):
        """Headless helper: n fixed steps, returns the list of states."""
        return [self.step(sticks, dt) for _ in range(int(n))]

    def _crash(self, reason, nearest=None):
        self.crashed = True
        rec = {"reason": reason}
        if nearest:
            rec.update(nearest)
        self.crash = rec

    def _nearest_collider(self, p):
        best, best_d = None, 1e9
        for c in self.scene["colliders"]:
            d = _collider_distance(c, p)
            if d < best_d:
                best, best_d = c, d
        if best is None:
            return None
        out = {"type": best.get("type"), "kind": best.get("kind")}
        for k in ("model_id", "primitive_index", "part", "role"):
            if best.get(k) is not None:
                out[k] = best[k]
        out["distance_m"] = round(float(best_d), 3)
        return out


def _main():
    ap = argparse.ArgumentParser(description="headless BandoWorld flight smoke")
    ap.add_argument("--seed", type=int, default=91001)
    ap.add_argument("--archetype", default="bando_chimney")
    ap.add_argument("--steps", type=int, default=300)
    ap.add_argument("--mode", default="AltHold")
    ap.add_argument("--roll", type=float, default=0.0)
    args = ap.parse_args()
    sim = DroneWorldSim(seed=args.seed, archetype=args.archetype)
    sim.set_mode(args.mode)
    st = None
    for i in range(args.steps):
        roll = args.roll if i >= args.steps // 2 else 0.0
        st = sim.step({"throttle": 0.5 if args.mode == "AltHold" else 0.30,
                       "roll": roll, "pitch": 0.0, "yaw": 0.0})
    print(json.dumps(st, indent=2))


if __name__ == "__main__":
    _main()
