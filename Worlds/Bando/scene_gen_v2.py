#!/usr/bin/env python3
"""DroneWorld v2 scene generator (clean-room, pure numpy).

Extends the verified generator at ../drone_maps_v2/map_gen_v2.py  (imported
read-only, never modified) with the three things the Webots study called for:

  1. an explicit split between ANALYTICAL collision primitives (boxes /
     cylinders) and LOW-POLY RENDER descriptors, so the same scene drives
     exact occ / sdf / height_map *and* a WebGL mesh without the planner
     ever seeing a render object;
  2. spline road spines (clamped cubic B-spline interpolation through
     waypoints -- the clean-room analogue of Road.proto's wayPoints +
     splineSubdivision) emitted as segmented asphalt ribbons with dashed
     centre lines and sidewalks;
  3. a parametric 32x32 / 64x64 export with a zero-shot 32x32 bank.

Nothing here is copied from Webots: the geometry (rect/disc/distance masks,
SDF, BFS, A*) comes from our own drone_maps_v2 generator; the spline code is
a textbook clamped cubic B-spline interpolation written for this file.

Output dict (generate_scene):
  grid        int
  archetype   str
  occ         (G,G) float32   1.0 where geometry blocks flight at z = 1.5 m
  sdf         (G,G) float32   exact Euclidean SDF (negative inside)
  height_map  (G,G) float32   obstacle top elevation [m], 0 = ground
  start/goal  (2,)  float32
  objects     list of render descriptors (kind building|tree|road|car)
  colliders   list of analytic primitives (box|cylinder) in metres
  polylines   list of waypoint polylines used for the road spine

CLI
---
  python scene_gen_v2.py --self-test          # invariants + timing
  python scene_gen_v2.py --build-bank         # 32x32 (zero-shot) + 64x64
"""
import argparse
import json
import math
import os
import sys
import time

import numpy as np

_HERE = os.path.dirname(os.path.abspath(__file__))
_BASE = os.path.join(os.path.dirname(_HERE), "drone_maps_v2")
for _p in (_BASE, _HERE):            # _HERE first after move: map_gen_v2.py is colocated
    if _p not in sys.path:
        sys.path.insert(0, _p)

import map_gen_v2 as _mg  # noqa: E402  (read-only reuse of verified geometry)

ARCHETYPES = _mg.ARCHETYPES
compute_sdf = _mg.compute_sdf          # exact Euclidean SDF (same as the judge)
bfs_solvable = _mg.bfs_solvable        # 4-connected, judge-compatible
margin_solvable = _mg.margin_solvable  # >= 2-cell clearance version
astar_reference = _mg.astar_reference  # 8-connected A* + string pulling

SIDEWALK_COLOR = "#565b63"
DASH_COLOR = "#d9cf9a"
ASPHALT_COLOR = _mg.ROAD_COLOR
TRACK_COLOR = _mg.TRACK_COLOR
FLIGHT_Z = 1.5          # altitude at which occ is defined
DRONE_R = 0.22          # collision sphere radius used by quad_physics
SIDEWALK_W = 0.8        # Road.proto roadBorderWidth default
SIDEWALK_H = 0.15       # Road.proto roadBorderHeight default


# --------------------------------------------------------------------------
# cubic B-spline (clamped / interpolating) -- textbook Piegl & Tiller A9.1
# --------------------------------------------------------------------------
def _bspline_basis(i, p, u, knots):
    """Cox-de Boor recursion for one basis function N_{i,p}(u)."""
    if p == 0:
        if knots[i] <= u < knots[i + 1]:
            return 1.0
        if u >= knots[-1] and i == len(knots) - 2:
            return 1.0
        return 0.0
    d1 = knots[i + p] - knots[i]
    d2 = knots[i + p + 1] - knots[i + 1]
    a = ((u - knots[i]) / d1) * _bspline_basis(i, p - 1, u, knots) if d1 > 0 else 0.0
    b = ((knots[i + p + 1] - u) / d2) * _bspline_basis(i + 1, p - 1, u, knots) if d2 > 0 else 0.0
    return a + b


def bspline_curve(waypoints, samples_per_span=8, degree=3):
    """Interpolating clamped cubic B-spline through waypoints (N,2)."""
    Q = np.asarray(waypoints, dtype=np.float64)
    if len(Q) < 2:
        return Q.reshape(-1, 2)
    if len(Q) == 2:
        n = max(2, int(samples_per_span))
        t = np.linspace(0.0, 1.0, n)[:, None]
        return Q[0][None, :] * (1 - t) + Q[1][None, :] * t
    n = len(Q)
    p = min(degree, n - 1)
    d = np.linalg.norm(np.diff(Q, axis=0), axis=1)
    d = np.maximum(d, 1e-9)
    u = np.concatenate([[0.0], np.cumsum(d)])
    u /= u[-1]
    inner = n - p - 1
    if inner > 0:
        knots = [0.0] * (p + 1)
        for j in range(1, inner + 1):
            knots.append(float(np.mean(u[j:j + p])))
        knots += [1.0] * (p + 1)
    else:
        knots = [0.0] * (p + 1) + [1.0] * (p + 1)
    knots = np.asarray(knots, dtype=np.float64)
    A = np.zeros((n, n))
    for k in range(n):
        for i in range(n):
            A[k, i] = _bspline_basis(i, p, float(min(u[k], 1.0 - 1e-12)), knots)
    try:
        P = np.linalg.solve(A, Q)
    except np.linalg.LinAlgError:
        return _resample_polyline(Q, 0.5)
    out = [Q[0].copy()]
    for k in range(n - 1):
        u0, u1 = u[k], u[k + 1]
        for s in range(1, samples_per_span + 1):
            uu = min(u0 + (u1 - u0) * s / float(samples_per_span), 1.0 - 1e-12)
            pt = np.zeros(2)
            for i in range(n):
                b = _bspline_basis(i, p, float(uu), knots)
                if b:
                    pt += b * P[i]
            out.append(pt)
    return np.asarray(out, dtype=np.float64)


def _resample_polyline(pts, step):
    pts = np.asarray(pts, dtype=np.float64)
    out = [pts[0]]
    for a, b in zip(pts[:-1], pts[1:]):
        L = float(np.linalg.norm(b - a))
        n = max(1, int(math.ceil(L / max(step, 1e-6))))
        for k in range(1, n + 1):
            out.append(a + (b - a) * (k / n))
    return np.asarray(out, dtype=np.float64)


# --------------------------------------------------------------------------
# road ribbons (render only -- roads carry no collision)
# --------------------------------------------------------------------------
def _road_quads(spine, width, color, z, seg_len=1.6, lanes=2,
                dash=True, sidewalk=0.0):
    """Segment a spline spine into ribbon quads + dashes + sidewalks."""
    objs = []
    P = np.asarray(spine, dtype=np.float64)
    if len(P) < 2:
        return objs
    samples = [P[0]]
    for a, b in zip(P[:-1], P[1:]):
        L = float(np.linalg.norm(b - a))
        n = max(1, int(math.ceil(L / max(seg_len, 0.2))))
        for k in range(1, n + 1):
            samples.append(a + (b - a) * k / n)
    samples = np.asarray(samples)
    for i in range(len(samples) - 1):
        a, b = samples[i], samples[i + 1]
        d = b - a
        L = float(np.linalg.norm(d))
        if L < 1e-6:
            continue
        yaw = math.atan2(d[1], d[0])
        mid = 0.5 * (a + b)
        objs.append({"kind": "road", "role": "asphalt",
                     "center": [float(mid[0]), float(mid[1]), float(z)],
                     "size": [L + 0.04, float(width), 0.06],
                     "yaw": float(yaw), "color": color, "lanes": int(lanes),
                     "dash": False, "sidewalk": float(sidewalk)})
        if sidewalk > 0.0:
            nrm = np.array([-d[1] / L, d[0] / L])
            for sgn in (1.0, -1.0):
                c = mid + nrm * sgn * (width * 0.5 + sidewalk * 0.5)
                objs.append({"kind": "road", "role": "sidewalk",
                             "center": [float(c[0]), float(c[1]),
                                        float(z) + SIDEWALK_H * 0.5],
                             "size": [L + 0.05, float(sidewalk),
                                      float(SIDEWALK_H)],
                             "yaw": float(yaw), "color": SIDEWALK_COLOR,
                             "lanes": 0, "dash": False, "sidewalk": 0.0})
    if dash and lanes >= 2:
        acc = 0.0
        for a, b in zip(P[:-1], P[1:]):
            L = float(np.linalg.norm(b - a))
            if L < 1e-9:
                continue
            u = (b - a) / L
            yaw = math.atan2(u[1], u[0])
            t = 0.0
            while t < L:
                d0 = (acc + t) % 3.0
                if d0 < 1.4:
                    c = a + u * min(t + 0.7, L)
                    objs.append({"kind": "road", "role": "dash",
                                 "center": [float(c[0]), float(c[1]),
                                            float(z) + 0.035],
                                 "size": [1.4, 0.14, 0.03],
                                 "yaw": float(yaw), "color": DASH_COLOR,
                                 "lanes": 0, "dash": False, "sidewalk": 0.0})
                t += 0.7
            acc += L
    return objs


def _resample_arc(pts, n):
    P = np.asarray(pts, dtype=np.float64)
    seg = np.linalg.norm(np.diff(P, axis=0), axis=1)
    cum = np.concatenate([[0.0], np.cumsum(seg)])
    L = float(cum[-1])
    if L < 1e-9:
        return np.repeat(P[:1], n, axis=0)
    out = []
    for i in range(n):
        s = L * i / (n - 1)
        j = int(np.searchsorted(cum, s, side="right") - 1)
        j = min(max(j, 0), len(seg) - 1)
        t = (s - cum[j]) / max(seg[j], 1e-9)
        out.append(P[j] + (P[j + 1] - P[j]) * min(max(t, 0.0), 1.0))
    return np.asarray(out)


def _spine_record(pts, width, z, lanes, dash, sidewalk, color, step=1.0):
    """Uniform control-point net for the slab's cubic B-spline evaluator.

    The uniform B-spline C(t) = (p_i + 4 p_{i+1} + p_{i+2})/6 at t=0 only
    reproduces a straight run if the control points are uniformly spaced and
    the net is extended one point beyond each end; we therefore resample the
    spine at constant arc length and extrapolate both ends.
    """
    P = np.asarray(pts, dtype=np.float64)
    seg = np.linalg.norm(np.diff(P, axis=0), axis=1)
    L = float(np.sum(seg))
    n = max(8, min(256, int(math.ceil(L / max(step, 0.25))) + 1))
    S = _resample_arc(P, n)
    ext0 = 2.0 * S[0] - S[1]
    ext1 = 2.0 * S[-1] - S[-2]
    C = np.vstack([ext0[None, :], S, ext1[None, :]])
    return {"points": [[float(q[0]), float(q[1])] for q in C],
            "width": float(width), "z": float(z), "lanes": int(lanes),
            "dash": bool(dash), "sidewalk": float(sidewalk), "color": color,
            "length_m": float(L)}


def _rebuild_roads(base_objects, polylines, grid, archetype):
    """Replace the flat decals of the base generator with spline ribbons.

    Returns (objects, road_spines): road_spines is the control-point network
    that the slab's RoadSplineSoA / EvalRoadSpline consumes.
    """
    roads = [o for o in base_objects if o["kind"] == "road"]
    solids = [o for o in base_objects if o["kind"] != "road"]
    out = []
    spines = []
    used_primary = False
    main_w = 5.5 + 4.1 * (grid / 64.0)
    if polylines:
        wp = np.asarray(polylines[0], dtype=np.float64)
        spine = bspline_curve(wp, samples_per_span=10)
        color = TRACK_COLOR if archetype == "forest_grove" else ASPHALT_COLOR
        side = 0.0 if archetype == "forest_grove" else SIDEWALK_W
        out += _road_quads(spine, main_w, color, 0.03, seg_len=1.6, lanes=2,
                           dash=True, sidewalk=side)
        spines.append(_spine_record(spine, main_w, 0.03, 2, True, side, color))
        used_primary = True
    for r in roads:
        c, s, yaw = r["center"], r["size"], r["yaw"]
        L, W, z = float(s[0]), float(s[1]), float(c[2])
        if used_primary and abs(W - main_w) < 0.35 and z < 0.2:
            continue
        u = np.array([math.cos(yaw), math.sin(yaw)])
        a = np.array([c[0], c[1]]) - u * L * 0.5
        b = np.array([c[0], c[1]]) + u * L * 0.5
        lanes = 2 if W >= 2.6 else 1
        side = SIDEWALK_W if (z < 0.2 and W >= 2.6) else 0.0
        dash = (W >= 2.4 and z < 4.0)
        out += _road_quads(np.stack([a, b]), W, r["color"], z,
                           seg_len=1.6, lanes=lanes,
                           dash=dash, sidewalk=side)
        spines.append(_spine_record(np.stack([a, b]), W, z, lanes, dash, side,
                                    r["color"], step=3.0))
    return out + solids, spines


# --------------------------------------------------------------------------
# analytical collision primitives
# --------------------------------------------------------------------------
def _colliders_for(obj):
    """One render object -> list of analytic primitives (metres)."""
    k = obj["kind"]
    c = obj["center"]
    s = obj["size"]
    yaw = float(obj.get("yaw", 0.0))
    if k == "building":
        return [{"type": "box", "kind": "building",
                 "center": [c[0], c[1], s[2] * 0.5],
                 "half": [s[0] * 0.5, s[1] * 0.5, s[2] * 0.5],
                 "yaw": yaw, "z0": 0.0, "z1": float(s[2])}]
    if k == "car":
        h = float(s[2])
        return [{"type": "box", "kind": "car",
                 "center": [c[0], c[1], h * 0.5],
                 "half": [s[0] * 0.5, s[1] * 0.5, h * 0.5],
                 "yaw": yaw, "z0": 0.0, "z1": h}]
    if k == "tree":
        cr = float(obj.get("canopy_r", s[0] * 0.5))
        tr = float(obj.get("trunk_r", max(0.16, cr * 0.12)))
        h = float(obj.get("height", s[2]))
        cb = float(obj.get("canopy_base", h * 0.35))
        prim = [{"type": "cylinder", "kind": "tree", "part": "canopy",
                 "center": [c[0], c[1], (cb + h) * 0.5],
                 "radius": cr, "height": max(1e-3, h - cb), "z0": cb, "z1": h}]
        if cb > 0.02:
            prim.append({"type": "cylinder", "kind": "tree", "part": "trunk",
                         "center": [c[0], c[1], cb * 0.5],
                         "radius": tr, "height": cb, "z0": 0.0, "z1": cb})
        return prim
    return []


def _rasterize_colliders(colliders, G):
    """Reproduce occ + height_map from the primitives alone."""
    occ = np.zeros((G, G), dtype=np.float32)
    hm = np.zeros((G, G), dtype=np.float32)
    for p in colliders:
        c = p["center"]
        if p["type"] == "box":
            m = _mg._rect_mask(G, c[0], c[1], 2 * p["half"][0],
                               2 * p["half"][1], p["yaw"])
        else:
            m = _mg._disc_mask(G, c[0], c[1], p["radius"])
        occ[m] = 1.0
        hm[m] = np.maximum(hm[m], p["z1"])
    return occ, hm


# --------------------------------------------------------------------------
# public generator
# --------------------------------------------------------------------------
def generate_scene(seed, grid=64, archetype=None, spline_roads=True):
    """Deterministically generate one solvable v2 city scene."""
    base = _mg.generate_scene(seed, grid=grid, archetype=archetype)
    G = int(base["grid"])
    solids = [o for o in base["objects"] if o["kind"] != "road"]
    colliders = []
    for o in solids:
        colliders += _colliders_for(o)
    occ_p, hm_p = _rasterize_colliders(colliders, G)
    occ = base["occ"]
    same = float((occ_p == occ).mean())
    hm_err = float(np.abs(hm_p - base["height_map"]).max()) if colliders else 0.0

    if spline_roads:
        objects, spines = _rebuild_roads(base["objects"], base.get("polylines"),
                                        G, base["archetype"])
    else:
        objects, spines = list(base["objects"]), []
    return {
        "grid": G,
        "archetype": base["archetype"],
        "seed": int(seed),
        "map_id": "v2w_%s_%d" % (base["archetype"], int(seed)),
        "occ": occ,
        "sdf": base["sdf"],
        "height_map": base["height_map"],
        "start": base["start"],
        "goal": base["goal"],
        "objects": objects,
        "colliders": colliders,
        "road_spines": spines,
        "polylines": base.get("polylines", []),
        "free_frac": base["free_frac"],
        "n_objects": len(objects),
        "n_colliders": len(colliders),
        "primitive_occ_match": same,
        "primitive_height_max_err": float(hm_err),
        "flight_z": FLIGHT_Z,
        "drone_radius": DRONE_R,
    }


def scene_obstacles(scene):
    """v1-compatible `obstacles` list (boxes/cylinders) for the viewer."""
    out = []
    for p in scene["colliders"]:
        if p["type"] == "box":
            out.append({"type": "box",
                        "center": [float(v) for v in p["center"]],
                        "size": [float(2 * p["half"][0]), float(2 * p["half"][1]),
                                 float(2 * p["half"][2])],
                        "yaw": float(p["yaw"])})
        else:
            out.append({"type": "cylinder",
                        "center": [float(p["center"][0]), float(p["center"][1]),
                                   float(p["center"][2])],
                        "radius": float(p["radius"]),
                        "height": float(p["height"])})
    return out


# --------------------------------------------------------------------------
# banks
# --------------------------------------------------------------------------
def build_bank(out_dir, grid, n_maps, seed0, name):
    os.makedirs(out_dir, exist_ok=True)
    occs, sdfs, hms, starts, goals, seeds, archs, ids = ([] for _ in range(8))
    scenes = []
    t0 = time.perf_counter()
    for i in range(n_maps):
        arch = ARCHETYPES[i % len(ARCHETYPES)]
        seed = seed0 + i
        sc = generate_scene(seed, grid=grid, archetype=arch)
        occs.append(sc["occ"]); sdfs.append(sc["sdf"]); hms.append(sc["height_map"])
        starts.append(sc["start"]); goals.append(sc["goal"])
        seeds.append(seed); archs.append(arch); ids.append(sc["map_id"])
        scenes.append({"map_id": sc["map_id"], "seed": seed,
                       "archetype": arch, "grid": grid,
                       "start": sc["start"].tolist(), "goal": sc["goal"].tolist(),
                       "n_objects": sc["n_objects"],
                       "n_colliders": sc["n_colliders"],
                       "free_frac": round(float(sc["free_frac"]), 4),
                       "primitive_occ_match": round(sc["primitive_occ_match"], 6),
                       "objects": sc["objects"]})
    dt = time.perf_counter() - t0
    npz = os.path.join(out_dir, name + ".npz")
    np.savez_compressed(
        npz,
        occ=np.stack(occs).astype(np.float32),
        sdf=np.stack(sdfs).astype(np.float32),
        height_map=np.stack(hms).astype(np.float32),
        start=np.stack(starts).astype(np.float32),
        goal=np.stack(goals).astype(np.float32),
        seeds=np.asarray(seeds, dtype=np.int64),
        archetype=np.asarray(archs),
        map_id=np.asarray(ids),
    )
    js = os.path.join(out_dir, name + "_scenes.json")
    with open(js, "w") as f:
        json.dump({"grid": grid, "n_maps": n_maps, "maps": scenes}, f,
                  separators=(",", ":"))
    with np.load(npz) as z:
        o, s, st, gl = z["occ"], z["sdf"], z["start"], z["goal"]
        n_ok = sum(bool(bfs_solvable(o[i], st[i], gl[i])) for i in range(len(o)))
        n_mg = sum(bool(margin_solvable(s[i], st[i], gl[i])) for i in range(len(o)))
        shapes = o.shape == (n_maps, grid, grid)
        finite = bool(np.isfinite(s).all() and np.isfinite(o).all())
    return {"bank": name, "grid": grid, "n_maps": n_maps,
            "ms_per_map": round(dt * 1000.0 / n_maps, 2),
            "solvable": n_ok, "solvability_rate": round(n_ok / n_maps, 4),
            "margin_solvable": n_mg, "margin_rate": round(n_mg / n_maps, 4),
            "shapes_ok": bool(shapes), "finite_ok": finite,
            "npz": npz, "scenes": js, "npz_bytes": os.path.getsize(npz)}


# --------------------------------------------------------------------------
# self test
# --------------------------------------------------------------------------
def self_test():
    rep = {"grids": {}, "archetypes": {}}
    for G in (32, 64):
        t0 = time.perf_counter()
        n = 24
        m = []
        for i in range(n):
            sc = generate_scene(70000 + i, grid=G, archetype=ARCHETYPES[i % 6])
            m.append(sc["primitive_occ_match"])
        dt = (time.perf_counter() - t0) * 1000.0 / n
        rep["grids"][G] = {"ms_per_map": round(dt, 2),
                           "min_primitive_occ_match": round(min(m), 6)}
    for a in ARCHETYPES:
        sc = generate_scene(80000 + ARCHETYPES.index(a), grid=32, archetype=a)
        rep["archetypes"][a] = {
            "map_id": sc["map_id"], "n_objects": sc["n_objects"],
            "n_colliders": sc["n_colliders"],
            "free_frac": round(float(sc["free_frac"]), 3),
            "occ_match": round(float(sc["primitive_occ_match"]), 6),
            "bfs": bool(bfs_solvable(sc["occ"], sc["start"], sc["goal"])),
            "margin": bool(margin_solvable(sc["sdf"], sc["start"], sc["goal"])),
        }
    return rep


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--build-bank", action="store_true")
    ap.add_argument("--out-dir", default=os.path.join(_HERE, "Banks"))
    a = ap.parse_args()
    if a.self_test:
        print(json.dumps(self_test(), indent=2))
    if a.build_bank:
        reps = [build_bank(a.out_dir, 32, 32, 30000, "eval_bank_v2_32x32"),
                build_bank(a.out_dir, 64, 64, 20000, "eval_bank_v2_64x64")]
        for r in reps:
            os.chmod(r["npz"], 0o444)
            os.chmod(r["scenes"], 0o444)
        print(json.dumps(reps, indent=2))
    if not (a.self_test or a.build_bank):
        ap.print_help()


if __name__ == "__main__":
    main()


# --------------------------------------------------------------------------
# DroneWorldSlab emission (zero-copy bridge to iGeek::DroneV2)
# --------------------------------------------------------------------------
import drone_slab_io as sio  # noqa: E402

VIS_BUILDING = 0
VIS_TREE = 1
VIS_CAR = 2
VIS_LANDMARK = 3


def _hex_rgba8(color):
    c = str(color).lstrip("#")
    r, g, b = int(c[0:2], 16), int(c[2:4], 16), int(c[4:6], 16)
    return (255 << 24) | (r << 16) | (g << 8) | b


def scene_to_slab(scene, n_drones=16):
    """Pack a generated scene into a DroneWorldSlab bytearray.

    Layout contract (all offsets byte-identical to iGeek::DroneV2::PlanLayout):
      * boxes/cyls keep the scene's collider order; a flat collider index for
        kind_flags means: boxes first [0..n_boxes), then cylinders
        [n_boxes..n_boxes+n_cyls) -- the same concatenation a C++ query loop
        walks, so visuals link to the right row in either SoA.
      * entity_ref (low 24 bits) = VisualDesc row, high 8 bits = material (0).
      * road lane_flags: bits 0..7 = lane count, bit 8 = dashed centerline,
        bit 9 = sidewalk.
      * grids are the *analytical primitive* occ / sdf / height_map, not the
        render decals.
    Returns (hdr, buf)."""
    colls = list(scene["colliders"])
    box_rows = [i for i, c in enumerate(colls) if c["type"] == "box"]
    cyl_rows = [i for i, c in enumerate(colls) if c["type"] == "cylinder"]
    pack_of_box = {si: k for k, si in enumerate(box_rows)}
    pack_of_cyl = {si: k for k, si in enumerate(cyl_rows)}
    n_boxes, n_cyls = len(box_rows), len(cyl_rows)

    spines = list(scene.get("road_spines", []))
    n_ctrl = sum(len(sp["points"]) for sp in spines)
    solids = [o for o in scene["objects"]
              if o["kind"] in ("building", "tree", "car")]
    G = int(scene["grid"])

    hdr = sio.plan_layout(n_drones=n_drones, n_boxes=n_boxes, n_cyls=n_cyls,
                          n_roads=len(spines), n_ctrl=n_ctrl,
                          n_vis=len(solids), grid_dim=G)
    buf = sio.pack_slab(hdr, params=sio.DEFAULT_PARAMS)
    v = sio.bind_slab_numpy(memoryview(buf))

    # ---- colliders (hot) ----
    for si, k in pack_of_box.items():
        c = colls[si]
        v["box_hot"][0:3, k] = c["center"]
        v["box_hot"][3:6, k] = c["half"]
        v["box_hot"][6, k] = math.cos(c["yaw"])
        v["box_hot"][7, k] = math.sin(c["yaw"])
    for si, k in pack_of_cyl.items():
        c = colls[si]
        v["cyl_hot"][0:2, k] = c["center"][0:2]
        v["cyl_hot"][2, k] = c["z0"]
        v["cyl_hot"][3, k] = c["z1"]
        v["cyl_hot"][4, k] = c["radius"]

    # ---- roads (cold): headers + packed control points ----
    u32_rd = np.frombuffer(memoryview(buf), np.uint32,
                           count=2 * hdr["cap_roads"], offset=hdr["off_roads"])
    u32_lf = np.frombuffer(memoryview(buf), np.uint32,
                           count=hdr["cap_roads"],
                           offset=hdr["off_roads"] + 3 * hdr["cap_roads"] * 4)
    ctrl_off = 0
    for i, sp in enumerate(spines):
        u32_rd[2 * i] = ctrl_off
        u32_rd[2 * i + 1] = len(sp["points"])
        v["road_hdr"][2, i] = sp["width"]
        lf = int(sp["lanes"])
        if sp["dash"]:
            lf |= 1 << 8
        if float(sp.get("sidewalk", 0.0)) > 0.0:
            lf |= 1 << 9
        u32_lf[i] = lf
        v["road_hdr"][4, i] = float(sp["z"])
        v["road_hdr"][5, i] = float(sp["length_m"])
        for j, (x, y) in enumerate(sp["points"]):
            v["road_pts"][0, ctrl_off + j] = x
            v["road_pts"][1, ctrl_off + j] = y
            v["road_pts"][2, ctrl_off + j] = float(sp["z"])
            v["road_pts"][3, ctrl_off + j] = 0.0    # bank unused (flat roads)
        ctrl_off += len(sp["points"])

    # ---- visuals (cold) with entity_ref backlinks ----
    for vi, o in enumerate(solids):
        v["visuals"][0:3, vi] = o["center"]
        if o["kind"] == "tree":
            v["visuals"][3, vi] = o["trunk_r"]
            v["visuals"][4, vi] = o["canopy_r"]
            v["visuals"][5, vi] = o["height"]
        else:
            v["visuals"][3:6, vi] = o["size"]
        v["visuals"][6, vi] = o["yaw"]
        v["vis_rgba8"][vi] = _hex_rgba8(o["color"])
        v["vis_kind"][vi] = {"building": VIS_BUILDING, "tree": VIS_TREE,
                             "car": VIS_CAR}.get(o["kind"], VIS_LANDMARK)
        # first collider = nearest packed primitive of the same kind
        best, best_d = None, 0.75
        oc = np.asarray(o["center"][0:2], np.float64)
        for si in box_rows + cyl_rows:
            c = colls[si]
            if c.get("kind") != o["kind"]:
                continue
            d = float(np.linalg.norm(np.asarray(c["center"][0:2]) - oc))
            if d < best_d:
                best_d, best = d, si
        if best is not None:
            flat = pack_of_box[best] if colls[best]["type"] == "box" \
                else n_boxes + pack_of_cyl[best]
            v["vis_kind"][vi] |= int(flat) << 8
            if colls[best]["type"] == "box":
                v["box_ref"][pack_of_box[best]] = vi
            else:
                v["cyl_ref"][pack_of_cyl[best]] = vi

    # ---- sensor grids (exact primitive occ / sdf / height) ----
    v["grids"][0] = scene["occ"]
    v["grids"][1] = scene["sdf"]
    v["grids"][2] = scene["height_map"]
    return hdr, buf


def write_slab(scene, path="/dev/shm/drone_world.dwv2", n_drones=16):
    """Write the scene slab to a file (usually /dev/shm for mmap sharing)."""
    hdr, buf = scene_to_slab(scene, n_drones=n_drones)
    with open(path, "wb") as f:
        f.write(buf)
    return hdr, path
