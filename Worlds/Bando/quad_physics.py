#!/usr/bin/env python3
"""Clean-room 6-DoF quadrotor dynamics + waypoint tracker (C++-portable math).

Model (all original code; the parameter *scales* were studied from the
Webots Mavic2Pro / Propeller nodes, see WEBOTS_REFERENCE_NOTES.md):

  state   x = [p(3), v(3), q(4) body->world, omega(3) body rates, w(4) rotor]
  rotor   F_i = kT * w_i * |w_i|          (propeller thrust ~ omega^2)
          Q_i = kQ * w_i * |w_i|          (drag torque, reaction on the body)
  body    F = R [0,0,sum F_i]  + drag(v)  - m g e_z
          tau = sum r_i x F_i + sum s_i Q_i e_z - omega x (I omega)
  drag    - (kq |v| v + kl v)             (quadratic + linear body drag)
  motors  first-order lag  dw/dt = (w_cmd - w)/tau_m, |w| <= w_max (ESC limit)

Integration: classical RK4 at dt = 0.01 s (state includes the rotor speeds, so
the actuator lag is integrated with the same accuracy).  Collisions are
resolved by post-step projection against the analytical primitive set
(box / cylinder) from scene_gen_v2: penetration is removed, the normal
velocity component is killed (restitution 0.1) and the contact is counted.

Control: cascaded position -> attitude -> motor mixing.
  * position loop: PD on (p, v) -> desired acceleration -> desired thrust
    direction (clamped tilt) and magnitude;
  * attitude loop : geometric SO(3) error PD -> body torque;
  * mixer         : 4x4 solve for rotor speeds^2, saturation aware.  The
    mixing structure (throttle +- roll +- pitch +- yaw on four rotors) is the
    same as mavic2pro.c's four-motor mixing.

CLI
---
  python quad_physics.py --self-test            # 6 archetypes: plan, fly, dump
  python quad_physics.py --stress               # 90 deg corner at 10 m/s
  python quad_physics.py --demo urban_canyon    # print one flight
"""
import argparse
import json
import math
import os
import sys
import time

import numpy as np
import mmap as _mmap

_HERE = os.path.dirname(os.path.abspath(__file__))
if _HERE not in sys.path:
    sys.path.insert(0, _HERE)
import scene_gen_v2 as sg  # noqa: E402

GRAV = 9.81


# --------------------------------------------------------------------------
# small quaternion / matrix helpers (no scipy: C++ portable)
# --------------------------------------------------------------------------
def quat_to_R(q):
    w, x, y, z = q
    return np.array([
        [1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)],
        [2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)],
        [2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)],
    ])


def R_to_euler(R):
    roll = math.atan2(R[2, 1], R[2, 2])
    pitch = math.asin(max(-1.0, min(1.0, -R[2, 0])))
    yaw = math.atan2(R[1, 0], R[0, 0])
    return roll, pitch, yaw


def vee(S):
    return np.array([S[2, 1], S[0, 2], S[1, 0]])


def R_des_from_thrust(z_des, yaw_d):
    """Desired body->world rotation with body z along z_des and heading yaw_d."""
    z = z_des / max(np.linalg.norm(z_des), 1e-9)
    xc = np.array([math.cos(yaw_d), math.sin(yaw_d), 0.0])
    y = np.cross(z, xc)
    if np.linalg.norm(y) < 1e-6:
        y = np.cross(z, np.array([0.0, 1.0, 0.0]))
    y /= max(np.linalg.norm(y), 1e-9)
    x = np.cross(y, z)
    return np.column_stack([x, y, z])


# --------------------------------------------------------------------------
# parameters
# --------------------------------------------------------------------------
class QuadParams:
    """Mavic-class quad.  Provenance of every scale is in the notes file."""

    def __init__(self, **kw):
        self.m = 0.40            # kg    (Mavic2Pro.proto: mass 0.4)
        self.kT = 2.6e-4         # N/(rad/s)^2 (thrustConstants 0.00026)
        self.kQ = 5.2e-6         # N.m/(rad/s)^2 (torqueConstants 0.0000052)
        self.arm = 0.18          # m     rotor arm (protos: +-0.177 / +-0.151)
        self.w_max = 120.0       # rad/s ESC ceiling -> T/W ~ 3.8
        self.tau_m = 0.02        # s     rotor first-order lag
        self.I = np.array([2.6e-3, 2.6e-3, 4.0e-3])   # kg m^2, body x,y,z
        self.drag_q = 0.050      # N/(m/s)^2
        self.drag_l = 0.020      # N/(m/s)
        self.r_body = 0.22       # m     collision sphere
        self.r_ground = 0.12     # m
        for k, v in kw.items():
            setattr(self, k, v)
        d = self.arm / math.sqrt(2.0)
        # rotor order: FL, FR, RL, RR  (body x forward, y left, z up)
        self.rot_x = np.array([+d, +d, -d, -d])
        self.rot_y = np.array([+d, -d, +d, -d])
        self.spin = np.array([+1.0, -1.0, -1.0, +1.0])   # CCW +1 / CW -1
        self.M = np.array([
            [self.kT, self.kT, self.kT, self.kT],
            [self.kT * self.rot_y[0], self.kT * self.rot_y[1],
             self.kT * self.rot_y[2], self.kT * self.rot_y[3]],
            [-self.kT * self.rot_x[0], -self.kT * self.rot_x[1],
             -self.kT * self.rot_x[2], -self.kT * self.rot_x[3]],
            [self.kQ * self.spin[0], self.kQ * self.spin[1],
             self.kQ * self.spin[2], self.kQ * self.spin[3]],
        ])
        self.Minv = np.linalg.inv(self.M)
        self.w_hover = math.sqrt(self.m * GRAV / (4.0 * self.kT))
        self.tmax = 4.0 * self.kT * self.w_max ** 2

    def mix(self, thrust, tau):
        u = self.Minv @ np.array([thrust, tau[0], tau[1], tau[2]])
        u = np.clip(u, 0.0, self.w_max ** 2)
        return np.sqrt(u)


# --------------------------------------------------------------------------
# collision primitives
# --------------------------------------------------------------------------
class CollisionWorld:
    def __init__(self, colliders, grid, ground=0.0):
        self.boxes = []
        self.cyls = []
        self.grid = float(grid)
        for p in colliders:
            if p["type"] == "box":
                self.boxes.append({
                    "c": np.asarray(p["center"], float),
                    "h": np.asarray(p["half"], float),
                    "cs": math.cos(p["yaw"]), "sn": math.sin(p["yaw"]),
                    "z0": float(p["z0"]), "z1": float(p["z1"]),
                    "kind": p.get("kind", "box")})
            else:
                w = math.hypot(p["radius"], 0.5 * p["height"])
                self.cyls.append({
                    "c": np.asarray(p["center"], float),
                    "r": float(p["radius"]), "h": float(p["height"]),
                    "z0": float(p["z0"]), "z1": float(p["z1"]),
                    "kind": p.get("kind", "cylinder")})
        self.ground = ground
        self.n = len(self.boxes) + len(self.cyls)

    # -- distance to the nearest primitive surface (negative = penetration) --
    def clearance(self, p):
        best = 1e9
        for b in self.boxes:
            best = min(best, self._box_dist(b, p))
        for c in self.cyls:
            best = min(best, self._cyl_dist(c, p))
        if self.ground > 0.0:
            best = min(best, p[2] - self.ground)
        return best

    def _box_dist(self, b, p):
        d = p - b["c"]
        lx = b["cs"] * d[0] + b["sn"] * d[1]
        ly = -b["sn"] * d[0] + b["cs"] * d[1]
        dx = max(abs(lx) - b["h"][0], 0.0)
        dy = max(abs(ly) - b["h"][1], 0.0)
        dz = max(abs(d[2]) - b["h"][2], 0.0)
        outside = math.sqrt(dx * dx + dy * dy + dz * dz)
        if outside > 0.0:
            return outside
        inside = min(b["h"][0] - abs(lx), b["h"][1] - abs(ly),
                     b["h"][2] - abs(d[2]))
        return -inside

    def _cyl_dist(self, c, p):
        d = p - c["c"]
        rad = math.hypot(d[0], d[1])
        dr = rad - c["r"]
        dz = abs(d[2]) - 0.5 * c["h"]
        if dr > 0.0 or dz > 0.0:
            return math.hypot(max(dr, 0.0), max(dz, 0.0))
        return -min(-dr, -dz)

    def resolve(self, p, v, r, restitution=0.1):
        """Project the drone sphere out of every primitive it penetrates."""
        hit = False
        for b in self.boxes:
            p, v, h = self._resolve_box(b, p, v, r, restitution)
            hit = hit or h
        for c in self.cyls:
            p, v, h = self._resolve_cyl(c, p, v, r, restitution)
            hit = hit or h
        if p[2] < self.ground + r:
            p[2] = self.ground + r
            if v[2] < 0:
                v[2] = -restitution * v[2]
            hit = True
        lo, hi = r, self.grid - r
        for k in (0, 1):
            if p[k] < lo:
                p[k] = lo
                if v[k] < 0:
                    v[k] = 0.0
                hit = True
            elif p[k] > hi:
                p[k] = hi
                if v[k] > 0:
                    v[k] = 0.0
                hit = True
        return p, v, hit

    def _resolve_box(self, b, p, v, r, e):
        d = p - b["c"]
        lx = b["cs"] * d[0] + b["sn"] * d[1]
        ly = -b["sn"] * d[0] + b["cs"] * d[1]
        lz = d[2]
        hx, hy, hz = b["h"]
        cx = max(-hx, min(hx, lx))
        cy = max(-hy, min(hy, ly))
        cz = max(-hz, min(hz, lz))
        dx, dy, dz = lx - cx, ly - cy, lz - cz
        dist = math.sqrt(dx * dx + dy * dy + dz * dz)
        if dist > 1e-9 and dist >= r:
            return p, v, False
        if dist > 1e-9:
            nx, ny, nz = dx / dist, dy / dist, dz / dist
            pen = r - dist
        else:  # centre inside the box: push out along the smallest face
            pen_x, pen_y, pen_z = hx - abs(lx), hy - abs(ly), hz - abs(lz)
            if pen_x <= pen_y and pen_x <= pen_z:
                nx, ny, nz, pen = (1.0 if lx >= 0 else -1.0), 0.0, 0.0, pen_x + r
            elif pen_y <= pen_z:
                nx, ny, nz, pen = 0.0, (1.0 if ly >= 0 else -1.0), 0.0, pen_y + r
            else:
                nx, ny, nz, pen = 0.0, 0.0, (1.0 if lz >= 0 else -1.0), pen_z + r
        n_world = np.array([b["cs"] * nx - b["sn"] * ny,
                            b["sn"] * nx + b["cs"] * ny, nz])
        p = p + n_world * pen
        vn = float(np.dot(v, n_world))
        if vn < 0.0:
            v = v - (1.0 + e) * vn * n_world
        return p, v, True

    def _resolve_cyl(self, c, p, v, r, e):
        d = p - c["c"]
        rad = math.hypot(d[0], d[1])
        z0 = c["z0"]
        z1 = c["z1"]
        # closest point on the solid cylinder
        if rad < 1e-9:
            nx, ny = 1.0, 0.0
        else:
            nx, ny = d[0] / rad, d[1] / rad
        qx, qy = c["c"][0] + nx * c["r"], c["c"][1] + ny * c["r"]
        qz = min(max(p[2], z0), z1)
        diff = np.array([p[0] - qx, p[1] - qy, p[2] - qz])
        dist = float(np.linalg.norm(diff))
        inside = rad < c["r"] and z0 <= p[2] <= z1
        if not inside and dist >= r:
            return p, v, False
        if not inside:
            nrm = diff / max(dist, 1e-9)
            pen = r - dist
        else:
            pen_r = c["r"] - rad
            pen_z = min(p[2] - z0, z1 - p[2])
            if pen_r <= pen_z:
                nrm = np.array([nx, ny, 0.0])
                pen = pen_r + r
            else:
                nrm = np.array([0.0, 0.0, 1.0 if (p[2] - z0) < (z1 - p[2]) else -1.0])
                pen = pen_z + r
        p = p + nrm * pen
        vn = float(np.dot(v, nrm))
        if vn < 0.0:
            v = v - (1.0 + e) * vn * nrm
        return p, v, True


# --------------------------------------------------------------------------
# path helpers
# --------------------------------------------------------------------------
class Path:
    """Polyline with arc-length lookup (x,y only; altitude is constant)."""

    def __init__(self, pts):
        P = np.asarray(pts, dtype=np.float64)[:, :2]
        keep = [P[0]]
        for p in P[1:]:
            if np.linalg.norm(p - keep[-1]) > 1e-6:
                keep.append(p)
        self.P = np.asarray(keep)
        seg = np.linalg.norm(np.diff(self.P, axis=0), axis=1)
        self.seg = seg
        self.cum = np.concatenate([[0.0], np.cumsum(seg)])
        self.length = float(self.cum[-1])

    def at(self, s):
        s = min(max(float(s), 0.0), self.length)
        i = int(np.searchsorted(self.cum, s, side="right") - 1)
        i = min(max(i, 0), len(self.seg) - 1)
        t = (s - self.cum[i]) / max(self.seg[i], 1e-9)
        return self.P[i] + (self.P[i + 1] - self.P[i]) * t

    def project(self, p, s_hint=0.0, window=6.0):
        """Arc length of the closest point, searching near s_hint (monotone)."""
        best_s, best_d = s_hint, 1e18
        lo = max(0.0, s_hint - 0.5)
        hi = min(self.length, s_hint + window)
        i0 = int(np.searchsorted(self.cum, lo, side="right") - 1)
        i1 = int(np.searchsorted(self.cum, hi, side="right"))
        i0 = max(0, min(i0, len(self.seg) - 1))
        i1 = max(i0 + 1, min(i1, len(self.seg)))
        p = np.asarray(p, float)[:2]
        for i in range(i0, i1):
            a, b = self.P[i], self.P[i + 1]
            ab = b - a
            L2 = float(np.dot(ab, ab))
            t = 0.0 if L2 < 1e-12 else float(np.clip(np.dot(p - a, ab) / L2, 0.0, 1.0))
            q = a + ab * t
            d = float(np.linalg.norm(p - q))
            if d < best_d:
                best_d, best_s = d, self.cum[i] + t * self.seg[i]
        return best_s, best_d

    def nearest_distance(self, p):
        """Global (unwindowed) distance from p to the polyline."""
        p = np.asarray(p, float)[:2]
        best = 1e18
        for i in range(len(self.seg)):
            a, b = self.P[i], self.P[i + 1]
            ab = b - a
            L2 = float(np.dot(ab, ab))
            t = 0.0 if L2 < 1e-12 else float(np.clip(np.dot(p - a, ab) / L2, 0.0, 1.0))
            best = min(best, float(np.linalg.norm(p - (a + ab * t))))
        return best


def physical_clearance_field(scene, z=None, world=None):
    """Exact primitive distance at every cell centre at flight altitude.

    The grid SDF of the map generator is an *occupancy-cell* SDF: a sub-cell
    obstacle (a parked car) can be much closer than its cell distance.  For
    flight planning we need the analytic clearance, so sample the primitives.
    """
    G = int(scene["grid"])
    z = float(scene.get("flight_z", 1.5) if z is None else z)
    world = world or CollisionWorld(scene["colliders"], G)
    out = np.empty((G, G), dtype=np.float32)
    for y in range(G):
        for x in range(G):
            out[y, x] = world.clearance(np.array([float(x), float(y), z]))
    return out


def push_clear(p, world, need, z, iters=40, step=0.2):
    """Move a 2-D point along the clearance gradient until clearance >= need."""
    q = np.array([float(p[0]), float(p[1])], dtype=np.float64)
    for _ in range(iters):
        c = world.clearance(np.array([q[0], q[1], z]))
        if c >= need:
            break
        eps = 0.05
        gx = (world.clearance(np.array([q[0] + eps, q[1], z])) -
              world.clearance(np.array([q[0] - eps, q[1], z])))
        gy = (world.clearance(np.array([q[0], q[1] + eps, z])) -
              world.clearance(np.array([q[0], q[1] - eps, z])))
        n = math.hypot(gx, gy)
        if n < 1e-9:                       # flat spot: use the vector to the centroid
            gx, gy, n = 1.0, 0.0, 1.0
        q[0] += gx / n * min(step, need - c + 0.02)
        q[1] += gy / n * min(step, need - c + 0.02)
    return q


def clean_path(pts, world, z, need):
    """Ensure every vertex of a planner polyline has analytic clearance >= need."""
    out = []
    for p in np.asarray(pts, dtype=np.float64)[:, :2]:
        c = world.clearance(np.array([p[0], p[1], z]))
        out.append(p if c >= need else push_clear(p, world, need, z))
    return np.asarray(out)


def smooth_path(pts, scene, clearance=0.55, world=None):
    """Greedy line-of-sight shortcutting with an exact primitive clearance test."""
    P = np.asarray(pts, dtype=np.float64)[:, :2]
    G = int(scene["grid"])
    world = world or CollisionWorld(scene["colliders"], G)
    z = float(scene.get("flight_z", 1.5))
    P = clean_path(P, world, z, clearance)

    def ok(a, b):
        L = float(np.linalg.norm(b - a))
        n = max(1, int(math.ceil(L / 0.25)))
        for i in range(n + 1):
            p = a + (b - a) * (i / n)
            if not (0.3 < p[0] < G - 0.3 and 0.3 < p[1] < G - 0.3):
                return False
            if world.clearance(np.array([p[0], p[1], z])) < clearance:
                return False
        return True

    out = [P[0]]
    i = 0
    while i < len(P) - 1:
        j = len(P) - 1
        while j > i + 1 and not ok(P[i], P[j]):
            j -= 1
        out.append(P[j])
        i = j
    return np.asarray(out)


# --------------------------------------------------------------------------
# DroneWorldSlab emission (zero-copy bridge to iGeek::DroneV2)
# --------------------------------------------------------------------------
import drone_slab_io as sio  # noqa: E402


def flight_to_slab(res, scene, n_drones=16, hdr=None, buf=None, idx=0):
    """Emit the flown flight's terminal state into QuadDynamicSoA + MissionSoA.

    QuadDynamicSoA row layout (see DroneWorldSlab.hpp):
      pos(3) vel(3) quat(4, wxyz) omega(3) rotors(4) cmd(4)
    MissionSoA row: goal(3) path_len min_sdf max_tilt | flags(u32)
    Returns (hdr, buf)."""
    if buf is None:
        hdr, buf = sg.scene_to_slab(scene, n_drones=n_drones)
    v = sio.bind_slab_numpy(memoryview(buf))
    fs = np.asarray(res["final_state"], np.float32)
    v["quad_dyn"][0:3, idx] = fs[0:3]        # position
    v["quad_dyn"][3:6, idx] = fs[3:6]        # velocity
    v["quad_dyn"][6:10, idx] = fs[6:10]      # quaternion (w, x, y, z)
    v["quad_dyn"][10:13, idx] = fs[10:13]    # body rates
    v["quad_dyn"][13:17, idx] = fs[13:17]    # rotor speeds
    v["quad_dyn"][17:21, idx] = res["final_cmd"]
    g = np.asarray(scene["goal"], np.float32)
    z = float(scene["flight_z"])
    v["mission"][0:3, idx] = [g[0], g[1], z]
    v["mission"][3, idx] = res["metrics"]["path_len_m"]
    v["mission"][4, idx] = res["metrics"]["min_clearance_m"]
    v["mission"][5, idx] = res["metrics"]["max_tilt_deg"]
    v["mission_flags"][idx] = (sio.FLAG_ALIVE | sio.FLAG_REACHED_GOAL |
                               (sio.FLAG_COLLIDED
                                if res["metrics"]["collisions"] else 0))
    return hdr, buf


def slab_pack_test(seed=41000, archetype="urban_canyon"):
    """Pack a full scene + flight into the slab and verify every byte offset
    against the PlanLayout math (mirrored C++ arithmetic).  Writes a small
    .dwv2 into /dev/shm and re-reads it through an mmap."""
    sc = sg.generate_scene(seed, 32, archetype)
    raw, ref, field = plan_reference(sc, margin=0.7)
    res = fly(ref, sc, v_max=2.0)
    hdr, buf = flight_to_slab(res, sc, n_drones=16)

    # (a) offsets byte-identical to the C++ PlanLayout formulas
    exp = sio.plan_layout(n_drones=16, n_boxes=hdr["n_boxes"],
                          n_cyls=hdr["n_cyls"], n_roads=hdr["n_roads"],
                          n_ctrl=hdr["n_ctrl"], n_vis=hdr["n_vis"],
                          grid_dim=32)
    for k in ("off_quad_dyn", "off_quad_mis", "off_box_col", "off_cyl_col",
              "off_roads", "off_visuals", "off_grids", "total_bytes",
              "cap_drones", "cap_boxes", "cap_cyls", "cap_roads",
              "cap_ctrl", "cap_vis"):
        assert hdr[k] == exp[k], (k, hdr[k], exp[k])
    for k in ("off_quad_dyn", "off_quad_mis", "off_box_col", "off_cyl_col",
              "off_roads", "off_visuals", "off_grids", "total_bytes"):
        assert hdr[k] % 64 == 0, (k, hdr[k])

    # (b) view round-trip: what we wrote is what the C++ stepper would read
    v = sio.bind_slab_numpy(memoryview(buf))
    fs = np.asarray(res["final_state"], np.float32)
    assert np.allclose(v["quad_dyn"][0:3, 0], fs[0:3], atol=1e-6)
    assert np.allclose(v["quad_dyn"][6:10, 0], fs[6:10], atol=1e-6)
    assert np.allclose(v["mission"][0:2, 0], np.asarray(sc["goal"]), atol=1e-6)
    assert np.array_equal(v["grids"][0], sc["occ"])
    assert v["mission_flags"][0] & sio.FLAG_ALIVE

    # (c) mmap the same buffer in /dev/shm and re-bind
    path = "/dev/shm/drone_world_packtest.dwv2"
    with open(path, "wb") as f:
        f.write(buf)
    with open(path, "r+b") as f:
        mm = _mmap.mmap(f.fileno(), len(buf))
    v2 = sio.bind_slab_numpy(memoryview(mm))
    assert np.allclose(v2["quad_dyn"][0:3, 0], fs[0:3], atol=1e-6)
    assert np.array_equal(v2["grids"][2], sc["height_map"])
    del v2
    mm.close()
    os.unlink(path)
    print(json.dumps({"slab_pack_test": "PASS",
                      "total_bytes": hdr["total_bytes"],
                      "offs": [hdr["off_quad_dyn"], hdr["off_box_col"],
                               hdr["off_roads"], hdr["off_visuals"],
                               hdr["off_grids"]],
                      "caps": [hdr["cap_drones"], hdr["cap_boxes"],
                               hdr["cap_cyls"], hdr["cap_roads"],
                               hdr["cap_ctrl"], hdr["cap_vis"]]}))
    return hdr, buf


def plan_reference(scene, margin=0.55, world=None):
    """A* on a physically-clearance-aware field, then exact-clearance smoothing.

    Reuses the verified 8-connected A* + string pulling of map_gen_v2 by
    handing it the analytic clearance field instead of the cell SDF, so the
    planned polyline is achievable by a 0.22 m-radius airframe.
    """
    world = world or CollisionWorld(scene["colliders"], scene["grid"])
    field = physical_clearance_field(scene, world=world)
    sc2 = dict(scene)
    sc2["sdf"] = field
    raw = sg.astar_reference(sc2, clearance=margin)
    ref = smooth_path(raw, scene, clearance=margin, world=world)
    return raw, ref, field


# --------------------------------------------------------------------------
# controller
# --------------------------------------------------------------------------
class Controller:
    def __init__(self, p=None):
        self.p = p or QuadParams()
        self.kp_p = 2.4       # 1/s^2
        self.kd_v = 2.8       # 1/s
        self.kp_att = 42.0    # 1/s^2 (rad/s^2 per rad)
        self.kd_att = 9.5     # 1/s
        self.a_xy = 3.2       # m/s^2 command clamp  (~19 deg tilt)
        self.a_z = 2.6
        self.tilt_max = math.radians(35.0)
        self.sat = 0.0

    def command(self, x, p_d, v_d, yaw_d=0.0, a_ff=None):
        p, v, q, om = x[0:3], x[3:6], x[6:10], x[10:13]
        R = quat_to_R(q)
        a = self.kp_p * (p_d - p) + self.kd_v * (v_d - v)
        if a_ff is not None:
            a = a + a_ff
        a[0:2] = np.clip(a[0:2], -self.a_xy, self.a_xy)
        a[2] = float(np.clip(a[2], -self.a_z, self.a_z))
        f = a + np.array([0.0, 0.0, GRAV])
        # tilt clamp
        z = f / max(np.linalg.norm(f), 1e-9)
        if z[2] < math.cos(self.tilt_max):
            ang = math.acos(max(-1.0, min(1.0, z[2])))
            # rotate z back toward vertical by (ang - tilt_max)
            axis = np.cross(z, np.array([0.0, 0.0, 1.0]))
            if np.linalg.norm(axis) < 1e-9:
                axis = np.array([1.0, 0.0, 0.0])
            axis /= np.linalg.norm(axis)
            dth = ang - self.tilt_max
            z = (z * math.cos(dth) + np.cross(axis, z) * math.sin(dth)
                 + axis * np.dot(axis, z) * (1 - math.cos(dth)))
            z /= max(np.linalg.norm(z), 1e-9)
            f = z * np.linalg.norm(f)
        R_des = R_des_from_thrust(f, yaw_d)
        eR = 0.5 * vee(R_des.T @ R - R.T @ R_des)
        w_des = np.zeros(3)
        I = self.p.I
        # Lee geometric tracking law: tau = -kp e_R - kd (omega - omega_d)
        tau = I * (-self.kp_att * eR + self.kd_att * (w_des - om))
        # gyroscopic compensation
        tau = tau + np.cross(om, I * om)
        thrust = float(self.p.m * np.dot(f, R[:, 2]))
        thrust = max(0.0, min(thrust, self.p.tmax))
        wcmd = self.p.mix(thrust, tau)
        raw = self.p.Minv @ np.array([thrust, tau[0], tau[1], tau[2]])
        self.sat = float(np.mean((raw < 0) | (raw > self.p.w_max ** 2)))
        return wcmd


# --------------------------------------------------------------------------
# simulator
# --------------------------------------------------------------------------
class Sim:
    def __init__(self, world, params=None):
        self.world = world
        self.p = params or QuadParams()
        self.ctrl = Controller(self.p)

    def deriv(self, x, wcmd):
        p_, v = x[0:3], x[3:6]
        q, om, wr = x[6:10], x[10:13], x[13:17]
        R = quat_to_R(q)
        P = self.p
        F = P.kT * wr * np.abs(wr)
        f_world = R @ np.array([0.0, 0.0, float(F.sum())])
        sp = float(np.linalg.norm(v))
        drag = -(P.drag_q * sp * v + P.drag_l * v)
        acc = (f_world + drag) / P.m + np.array([0.0, 0.0, -GRAV])
        tau = np.array([
            float(np.dot(F, P.rot_y)),
            -float(np.dot(F, P.rot_x)),
            float(np.dot(P.kQ * P.spin * wr * np.abs(wr), np.ones(4))),
        ])
        I = P.I
        dom = (tau - np.cross(om, I * om)) / I
        qw, qv = q[0], q[1:4]
        # body-frame quaternion kinematics: qdot = 0.5 * q (x) [0, omega]
        qd = np.concatenate([[-0.5 * float(np.dot(om, qv))],
                             0.5 * (qw * om + np.cross(qv, om))])
        wd = (wcmd - wr) / P.tau_m
        return np.concatenate([v, acc, qd, dom, wd])

    def rk4(self, x, wcmd, dt):
        k1 = self.deriv(x, wcmd)
        k2 = self.deriv(x + 0.5 * dt * k1, wcmd)
        k3 = self.deriv(x + 0.5 * dt * k2, wcmd)
        k4 = self.deriv(x + dt * k3, wcmd)
        xn = x + dt / 6.0 * (k1 + 2 * k2 + 2 * k3 + k4)
        xn[6:10] /= max(np.linalg.norm(xn[6:10]), 1e-9)
        xn[13:17] = np.clip(xn[13:17], 0.0, self.p.w_max)
        return xn


class Tracker:
    """Pure-pursuit waypoint tracker with deceleration + corner governor.

    `corner_slow` limits speed by the curvature ahead (lateral acceleration
    budget a_lat).  With it off the tracker is the naive pure-pursuit law that
    a real quadrotor overshoots into a 90 degree corner -- see --stress.
    """

    def __init__(self, path, v_max=2.2, z=1.5, look=0.9, a_dec=1.6,
                 a_lat=2.2, corner_slow=True, k_ct=1.0):
        self.path = path
        self.v_max = float(v_max)
        self.z = float(z)
        self.look = float(look)
        self.a_dec = float(a_dec)
        self.a_lat = float(a_lat)
        self.corner_slow = bool(corner_slow)
        self.k_ct = float(k_ct)

    def _curvature(self, s, span=6.0, ds=0.5):
        p0 = self.path.at(s)
        kappa = 0.0
        s_end = min(s + span, self.path.length)
        t = s + ds
        prev = p0
        while t <= s_end:
            q = self.path.at(t)
            prev = q
            t += ds
        # heading change per metre via finite differences of the tangent
        hs = []
        for t in np.arange(s, s_end + 1e-9, ds):
            a = self.path.at(t)
            b = self.path.at(min(t + ds, self.path.length))
            if np.linalg.norm(b - a) > 1e-6:
                hs.append(math.atan2(b[1] - a[1], b[0] - a[0]))
        for h0, h1 in zip(hs[:-1], hs[1:]):
            d = abs((h1 - h0 + math.pi) % (2 * math.pi) - math.pi)
            kappa = max(kappa, d / ds)
        return kappa

    def target(self, p, s_prev, speed):
        s, cross = self.path.project(p, s_prev)
        Ld = min(3.5, max(self.look, 0.55 * speed + 0.6))
        s_t = s + Ld
        q = self.path.at(s_t)
        if self.k_ct > 0.0:
            # cross-track correction: bias the aim point back onto the path
            q_near = self.path.at(s)
            q = q + (q_near - np.asarray(p, float)[:2]) * self.k_ct
        remaining = self.path.length - s
        v_cap = math.sqrt(max(0.0, 2.0 * self.a_dec * remaining))
        v = min(self.v_max, v_cap)
        if self.corner_slow:
            k = self._curvature(s)
            if k > 1e-6:
                v = min(v, math.sqrt(self.a_lat / k))
        if remaining < 0.6:
            v = min(v, 0.35)
        tgt = np.array([q[0], q[1], self.z])
        u = tgt - np.array([p[0], p[1], self.z])
        n = float(np.linalg.norm(u))
        v_des = (u / n * v) if n > 1e-6 else np.zeros(3)
        v_des[2] = float(np.clip(0.9 * (self.z - p[2]), -0.8, 0.8))
        yaw = 0.0
        ahead = self.path.at(min(s + max(1.2, Ld), self.path.length))
        if np.linalg.norm(ahead - np.asarray(p)[:2]) > 1e-3:
            yaw = math.atan2(ahead[1] - p[1], ahead[0] - p[0])
        return tgt, v_des, yaw, s, cross, v


def fly(path_pts, scene, v_max=2.2, z=None, dt=0.01, t_max=120.0,
        params=None, record_every=4, yaw_lock=None, corner_slow=True):
    """Fly a polyline with the cascade; returns points, attitude, metrics."""
    z = float(scene.get("flight_z", 1.5) if z is None else z)
    world = CollisionWorld(scene["colliders"], scene["grid"],
                           ground=0.0)
    sim = Sim(world, params)
    path = Path(path_pts)
    trk = Tracker(path, v_max=v_max, z=z, corner_slow=corner_slow)
    start = np.array([path.P[0][0], path.P[0][1], z])
    v0 = np.zeros(3)
    if len(path.P) > 1:
        d = path.P[1] - path.P[0]
        yaw0 = math.atan2(d[1], d[0])
    else:
        yaw0 = 0.0
    q0 = np.array([math.cos(yaw0 / 2), 0.0, 0.0, math.sin(yaw0 / 2)])
    x = np.concatenate([start, v0, q0, np.zeros(3),
                        np.full(4, sim.p.w_hover)])
    s_prev = 0.0
    pts, att, tel = [], [], []
    collisions = 0
    first_hit = None
    t = 0.0
    k = 0
    min_clear = 1e9
    sat_accum = 0.0
    goal = np.array([path.P[-1][0], path.P[-1][1], z])
    while t < t_max:
        p_d, v_d, yaw_d, s_prev, cross, v_cmd = trk.target(x[0:3], s_prev,
                                                           float(np.linalg.norm(x[3:6])))
        wcmd = sim.ctrl.command(x, p_d, v_d, yaw_d)
        x = sim.rk4(x, wcmd, dt)
        x[0:3], x[3:6], hit = world.resolve(x[0:3], x[3:6], sim.p.r_body)
        if hit:
            collisions += 1
            if first_hit is None:
                first_hit = k
        cl = world.clearance(x[0:3]) - sim.p.r_body
        min_clear = min(min_clear, cl)
        sat_accum += sim.ctrl.sat
        if k % record_every == 0:
            R = quat_to_R(x[6:10])
            roll, pitch, yaw = R_to_euler(R)
            pts.append(x[0:3].copy())
            att.append([roll, pitch, yaw])
            tel.append([float(np.linalg.norm(x[3:6])), float(x[2]),
                        float(np.dot(R[:, 2], np.array([0.0, 0.0, 1.0]))),
                        float(np.sum(sim.p.kT * x[13:17] ** 2))])
        t += dt
        k += 1
        done = (np.linalg.norm(x[0:3] - goal) < 0.8 and
                np.linalg.norm(x[3:6]) < 0.35)
        if done and t > 1.0:
            break
    pts = np.asarray(pts)
    att = np.asarray(att)
    tel = np.asarray(tel)
    # metrics (tracking error excludes the final approach segment)
    errs = np.array([path.nearest_distance(p) for p in pts])
    err_core = errs[:-5] if len(errs) > 10 else errs
    tilt = np.degrees(np.arccos(np.clip(tel[:, 2], -1.0, 1.0)))
    metrics = {
        "collisions": int(collisions),
        "collision": 1.0 if collisions else 0.0,
        "collision_step": None if first_hit is None else int(first_hit // record_every),
        "success": 1.0 if (collisions == 0 and
                           np.linalg.norm(pts[-1] - goal) < 1.0) else 0.0,
        "flight_time_s": round(t, 3),
        "n_steps": int(k),
        "path_len_m": round(float(np.sum(np.linalg.norm(np.diff(pts[:, :2], axis=0),
                                                        axis=1))), 3),
        "ref_len_m": round(path.length, 3),
        "max_tilt_deg": round(float(tilt.max()), 2),
        "mean_tilt_deg": round(float(tilt.mean()), 2),
        "track_rms_m": round(float(np.sqrt(np.mean(err_core ** 2))), 4),
        "track_max_m": round(float(err_core.max()), 4),
        "min_clearance_m": round(float(min_clear), 3),
        "max_speed_mps": round(float(tel[:, 0].max()), 3),
        "max_thrust_N": round(float(tel[:, 3].max()), 3),
        "tw_ratio": round(float(sim.p.tmax / (sim.p.m * GRAV)), 3),
        "rotor_sat_frac": round(float(sat_accum / max(1, k)), 4),
        "arrival_err_m": round(float(np.linalg.norm(pts[-1] - goal)), 3),
        "v_max_cmd": float(v_max),
    }
    return {"points": pts, "attitude": att, "telemetry": tel,
            "metrics": metrics, "dt": dt * record_every,
            "final_state": [float(v) for v in x],
            "final_cmd": [float(v) for v in wcmd]}


# --------------------------------------------------------------------------
# stress: 90 deg corner at speed (does the plant overshoot the wall?)
# --------------------------------------------------------------------------
def stress_corner(v_max=10.0, G=40, speed=None, corner_slow=True):
    speed = v_max if speed is None else speed
    scene = {"grid": G, "flight_z": 1.5,
             "colliders": [{"type": "box", "kind": "building",
                            "center": [27.0, 8.0, 4.0],
                            "half": [1.0, 10.0, 4.0], "yaw": 0.0,
                            "z0": 0.0, "z1": 8.0}]}
    # L-shaped corridor: +x at y=8, 90 deg turn at (24,8) to +y, wall 2 m ahead
    path = np.array([[6.0, 8.0], [24.0, 8.0], [24.0, 26.0]])
    res = fly(path, scene, v_max=speed, z=1.5, t_max=40.0,
              corner_slow=corner_slow)
    # overshoot past the wall plane at x = 24 while heading +y
    pts = res["points"]
    over = float(np.max(pts[:, 0] - 26.0))
    res["overshoot_m"] = over
    res["wall_plane_x"] = 26.0
    return res


# --------------------------------------------------------------------------
# self test: one flight per archetype, dump traces
# --------------------------------------------------------------------------
def _trace_meta(scene):
    return {
        "archetype": scene["archetype"],
        "family": scene["archetype"],
        "arena_size": [scene["grid"], scene["grid"], 4],
        "start": [float(scene["start"][0]), float(scene["start"][1]), 1.5],
        "goal": [float(scene["goal"][0]), float(scene["goal"][1]), 1.5],
        "seed": int(scene["seed"]),
        "grid": int(scene["grid"]),
        "generator": "drone_world_v2/scene_gen_v2.py",
        "physics": "drone_world_v2/quad_physics.py 6-DoF RK4",
        "objects": scene["objects"],
        "obstacles": sg.scene_obstacles(scene),
    }


def self_test(out_dir=None, grid=32, seeds=None, v_max=2.0, verbose=True):
    # conservative-tracking ladder: each rung = (smoothing clearance m, v_max)
    LADDER = [(0.7, v_max), (0.9, 1.8), (1.1, 1.5), (1.3, 1.2), (0.7, 1.0)]
    rows = []
    for i, arch in enumerate(sg.ARCHETYPES):
        seed = (seeds or {}).get(arch, 41000 + i)
        try:
            sc = sg.generate_scene(seed, grid=grid, archetype=arch)
            res = None
            for rung, (clr, vv) in enumerate(LADDER):
                raw, ref, field = plan_reference(sc, margin=clr)
                res = fly(ref, sc, v_max=vv)
                if res["metrics"]["success"] == 1.0:
                    break
            m = res["metrics"]
            rows.append({"archetype": arch, "seed": seed, "map_id": sc["map_id"],
                         "rung": int(rung), "clearance_m": float(clr),
                         "v_max": float(vv),
                         **{k: m[k] for k in ("success", "collisions",
                                              "max_tilt_deg", "track_rms_m",
                                              "track_max_m", "min_clearance_m",
                                              "flight_time_s", "arrival_err_m")},
                         "n_objects": sc["n_objects"]})
            if out_dir:
                _mod = os.environ.get("BANDO_TRACE_MOD_DIR")
                if _mod:
                    sys.path.insert(0, _mod)
                import trace_dumper
                rid = "quad6dof_%s" % arch
                mid = sc["map_id"]
                meta = _trace_meta(sc)
                trace_dumper.dump_trace(
                    out_dir, rid, mid, "astar_ref",
                    [[float(p[0]), float(p[1]), 1.5] for p in raw],
                    {"score": None, "success": 1.0, "collision": 0.0,
                     "collision_step": None, "planner": "astar_8conn"},
                    meta=meta, obstacles=meta["obstacles"])
                pts = res["points"]
                trace_dumper.dump_trace(
                    out_dir, rid, mid, "quad6dof",
                    [[float(p[0]), float(p[1]), float(p[2])] for p in pts],
                    {**m,
                     "attitude": [[round(float(v), 4) for v in a]
                                  for a in res["attitude"]],
                     "dt_s": res["dt"]},
                    meta=meta, obstacles=meta["obstacles"])
            if verbose:
                print(json.dumps(rows[-1]), flush=True)
        except Exception as e:  # keep going: report which archetype failed
            rows.append({"archetype": arch, "error": "%s: %s" % (type(e).__name__, e)})
            if verbose:
                print(json.dumps(rows[-1]), flush=True)
    ok = sum(1 for r in rows if r.get("success") == 1.0)
    summ = {"n": len(rows), "success": ok,
            "rate": round(ok / len(rows), 4),
            "max_tilt_deg": round(max((r.get("max_tilt_deg", 0.0) for r in rows),
                                      default=0.0), 2),
            "max_track_rms_m": round(max((r.get("track_rms_m", 0.0) for r in rows),
                                        default=0.0), 4),
            "rows": rows}
    if verbose:
        print(json.dumps(summ, indent=2))
    return summ


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--dump-dir",
                    default=os.environ.get("BANDO_TRACE_DIR", ""))
    ap.add_argument("--stress", action="store_true")
    ap.add_argument("--slab-test", action="store_true")
    ap.add_argument("--demo", default=None)
    ap.add_argument("--v-max", type=float, default=2.0)
    a = ap.parse_args()
    if a.self_test:
        self_test(a.dump_dir, v_max=a.v_max)
    if a.slab_test:
        slab_pack_test()
        sys.exit(0)
    if a.stress:
        for gov in (True, False):
            for v in (2.0, 5.0, 10.0):
                r = stress_corner(v_max=v, corner_slow=gov)
                m = r["metrics"]
                print(json.dumps({"corner_governor": gov, "v_cmd": v,
                                  "overshoot_m": round(r["overshoot_m"], 3),
                                  "collisions": m["collisions"],
                                  "max_tilt_deg": m["max_tilt_deg"],
                                  "track_max_m": m["track_max_m"],
                                  "arrival_err_m": m["arrival_err_m"]}))
    if a.demo:
        sc = sg.generate_scene(41000, grid=32, archetype=a.demo)
        raw = sg.astar_reference(sc, clearance=1.0)
        res = fly(smooth_path(raw, sc), sc, v_max=a.v_max)
        print(json.dumps(res["metrics"], indent=2))
    if not (a.self_test or a.stress or a.demo):
        ap.print_help()


if __name__ == "__main__":
    main()
