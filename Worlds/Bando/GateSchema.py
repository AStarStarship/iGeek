"""GateSchema: racing gates as physical colliders + oriented plane-crossing.

A gate is a rectangular frame whose 4 beams are REAL OBB colliders (so LiDAR
and depth see the frame -- material_id = gate_frame), while the inner aperture
is EMPTY and acts as an oriented trigger plane: a crossing is counted only when
the signed distance along the gate normal flips negative->positive (flying
forward through the gate) AND the crossing point is inside the aperture bounds.
Flying backward through a gate never counts.

Gates are vertical frames (normal in the XY plane, up = +Z) to match the
collider schema's yaw-only OBB boxes. All geometry in metres.
"""
import math

import numpy as np

from RayCast import MATERIAL


def _box(center, half, yaw, material_id, **tags):
    return {"type": "box", "kind": "gate",
            "center": [float(v) for v in center],
            "half": [float(v) for v in half],
            "yaw": float(yaw),
            "z0": float(center[2] - half[2]),
            "z1": float(center[2] + half[2]),
            "material_id": int(material_id), **tags}


class Gate:
    def __init__(self, center, yaw, half_w, half_h, thickness=0.15, gate_id=0):
        self.center = np.asarray(center, dtype=np.float64)
        self.yaw = float(yaw)
        self.normal = np.array([math.cos(yaw), math.sin(yaw), 0.0])   # forward
        self.u = np.array([-math.sin(yaw), math.cos(yaw), 0.0])       # right
        self.v = np.array([0.0, 0.0, 1.0])                            # up
        self.half_w = float(half_w)      # horizontal half-width (along u)
        self.half_h = float(half_h)      # vertical half-height (along z)
        self.t = float(thickness)        # beam thickness
        self.gate_id = int(gate_id)

    # -- signed distance along the gate normal (negative = before the gate) --
    def signed(self, p):
        return float(np.dot(np.asarray(p, dtype=np.float64) - self.center,
                            self.normal))

    def crossed(self, p_prev, p_curr):
        """True iff the segment (p_prev -> p_curr) passes the plane forward
        through the aperture."""
        s0 = self.signed(p_prev)
        s1 = self.signed(p_curr)
        if not (s0 < 0.0 and s1 >= 0.0):
            return False
        # exact crossing point on the plane
        frac = s0 / (s0 - s1)
        q = np.asarray(p_prev, dtype=np.float64) + frac * \
            (np.asarray(p_curr, dtype=np.float64) - np.asarray(p_prev, dtype=np.float64))
        du = float(np.dot(q - self.center, self.u))
        dz = float(q[2] - self.center[2])
        return abs(du) <= self.half_w and abs(dz) <= self.half_h

    def frame_colliders(self):
        """4 OBB beams (2 posts + 2 lintels) tagged gate_frame."""
        c, n, u, t = self.center, self.normal, self.u, self.t
        w, h = self.half_w, self.half_h
        cols = []
        for sgn, part in ((-1.0, "post_left"), (1.0, "post_right")):
            center = c + sgn * w * u
            cols.append(_box(center, [t * 0.5, t * 0.5, h], self.yaw,
                             MATERIAL["gate_frame"], role="gate_frame",
                             part=part, gate_id=self.gate_id))
        for sgn, part in ((-1.0, "beam_bottom"), (1.0, "beam_top")):
            center = c + sgn * h * self.v
            cols.append(_box(center, [t * 0.5, w, t * 0.5], self.yaw,
                             MATERIAL["gate_frame"], role="gate_frame",
                             part=part, gate_id=self.gate_id))
        return cols

    def metadata(self):
        return {"gate_id": self.gate_id,
                "center": [float(v) for v in self.center],
                "yaw": self.yaw,
                "normal": [float(v) for v in self.normal],
                "half_w": self.half_w, "half_h": self.half_h,
                "thickness": self.t,
                "aperture_w": 2.0 * self.half_w,
                "aperture_h": 2.0 * self.half_h}


def gates_along_path(path_pts, n_gates, z, half_w=2.0, half_h=2.0,
                     thickness=0.15, start_gate_id=0):
    """Place n_gates at even arc-length intervals along a 2D path, each facing
    the local path direction. Returns a list[Gate]."""
    P = np.asarray(path_pts, dtype=np.float64)[:, :2]
    seg = np.linalg.norm(np.diff(P, axis=0), axis=1)
    cum = np.concatenate([[0.0], np.cumsum(seg)])
    total = float(cum[-1])
    if total <= 1e-6 or n_gates <= 0:
        return []
    gates = []
    for k in range(1, n_gates + 1):
        s = total * k / (n_gates + 1)
        i = int(np.searchsorted(cum, s, side="right") - 1)
        i = min(max(i, 0), len(seg) - 1)
        tt = (s - cum[i]) / max(seg[i], 1e-9)
        pt = P[i] + (P[i + 1] - P[i]) * tt
        heading = math.atan2(P[i + 1][1] - P[i][1], P[i + 1][0] - P[i][0])
        gates.append(Gate([pt[0], pt[1], z], heading, half_w, half_h,
                          thickness, start_gate_id + k - 1))
    return gates


def place_gates(scene, gates, rasterize_occ=True):
    """Append gate frame colliders to scene['colliders'], record scene['gates'],
    and (optionally) conservatively mark post cells occupied in scene['occ'].
    Returns the scene (mutated in place)."""
    cols = []
    for g in gates:
        cols.extend(g.frame_colliders())
    scene["colliders"] = list(scene["colliders"]) + cols
    scene["gates"] = [g.metadata() for g in gates]
    scene["n_gates"] = len(gates)
    scene["n_colliders"] = len(scene["colliders"])
    if rasterize_occ and cols:
        G = int(scene["grid"])
        occ = np.asarray(scene["occ"], dtype=np.float32).copy()
        for g in gates:
            _rasterize_gate_into(occ, g, G)
        scene["occ"] = occ
    return scene


def _rasterize_gate_into(occ, gate, G):
    """Conservative: mark cells whose centre is within a post footprint at the
    flight plane. (The two vertical posts are what the flight plane sees.)"""
    c = gate.center; u = gate.u; n = gate.normal; t = gate.t
    w = gate.half_w
    yy, xx = np.mgrid[0:G, 0:G].astype(np.float64)
    du = (xx - c[0]) * u[0] + (yy - c[1]) * u[1]
    dn = (xx - c[0]) * n[0] + (yy - c[1]) * n[1]
    near_post = np.abs(np.abs(du) - w) <= (0.5 * t + 0.5)
    within_n = np.abs(dn) <= (0.5 * t + 0.5)
    occ[np.logical_and(near_post, within_n)] = 1.0
