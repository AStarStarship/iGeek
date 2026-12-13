#!/usr/bin/env python3
"""Deterministic low-poly BANDO scenes for DroneWorld (CPU, pure numpy).

The model library is static JSON in local metres with z up.  This module only
places/rotates those primitives, rasterizes their solid collision hints, and
reuses scene_gen_v2 for the exact SDF, BFS/margin checks, A* reference, forest
objects and analytic tree colliders.  The two frozen lane4 judges are not used.

Scene additions to the v2 contract:
  roads               always [] (road_spines/polylines are [] too)
  bando_models        2--4 placed model instance records
  ground_reference    clearance-2 A* polyline, (N,2) float32
  vertical_flight_line  clear 3-D line; chimney scenes use the hollow bore
  verification        BFS, >=2-cell margin and vertical-clearance results

Every placed BANDO primitive has an objects[] render descriptor.  `kind` is the
v2 visual class, `primitive`/`webgl_kind` is box|cylinder|cone|rod, `size` is the
v2-compatible bounding size, `dims` preserves the exact primitive dimensions,
and angles are radians (with *_deg copies).  Hollow cylinders additionally carry
inner_radius, open_top/open_bottom, bore_diameter_m and a 16-side render hint.
"""
import argparse
import copy
import json
import math
import os
import sys
import time

import numpy as np

_HERE = os.path.dirname(os.path.abspath(__file__))
_PARENT = os.path.dirname(_HERE)
if _PARENT not in sys.path:
    sys.path.append(_PARENT)

import scene_gen_v2 as sg  # noqa: E402

MODEL_PATH = os.path.join(_HERE, "BandoModels.json")
HAZARD_PATH = os.path.join(_HERE, "BandoHazards.json")
GRID = 64
MARGIN_CELLS = 2.0
VERTICAL_Z0 = 0.35
VERTICAL_Z1 = 14.0
SHELL_SEGMENTS = 16
TRACE_DIR = os.environ.get("BANDO_TRACE_DIR", "")   # debug preview only
SELF_TEST_CASES = ((91001, "bando_chimney"),
                   (91002, "bando_chimney"),
                   (91003, "bando_mixed"))


def load_models(path=MODEL_PATH):
    """Return the model dictionary keyed by id, validating the low-poly contract."""
    with open(path, "r") as f:
        lib = json.load(f)
    models = {}
    for model in lib["models"]:
        mid = model["id"]
        assert mid not in models
        assert len(model["primitives"]) < 120
        assert len(model["footprint"]) == 2
        for p in model["primitives"]:
            assert p["kind"] in ("box", "cylinder", "cone", "rod")
            assert len(p["center"]) == 3
            assert p["tags"]["collider_hint"] in ("solid", "none")
            assert p["tags"]["visual_kind"] in ("building", "tree", "car", "landmark")
            if p["tags"].get("hollow"):
                assert p["kind"] == "cylinder"
                assert p["tags"]["open_top"] and p["tags"]["open_bottom"]
                assert 2.0 * float(p["dims"]["inner_r"]) >= 2.2
        models[mid] = model
    assert len(models) == 4
    return models


def _rot2(x, y, degrees):
    a = math.radians(float(degrees))
    c, s = math.cos(a), math.sin(a)
    return c * x - s * y, s * x + c * y


def _place_primitive(p, model_id, index, xy, placement_yaw):
    q = copy.deepcopy(p)
    x, y = _rot2(float(p["center"][0]), float(p["center"][1]), placement_yaw)
    q["center"] = [float(xy[0] + x), float(xy[1] + y), float(p["center"][2])]
    q["yaw"] = float((placement_yaw + float(p.get("yaw", 0.0))) % 360.0)
    q["pitch"] = float(p.get("pitch", 0.0))
    q["model_id"] = str(model_id)
    q["primitive_index"] = int(index)
    return q


def _corner_points(p):
    """Conservative world corners for boxes and rods (Rz(yaw) Ry(pitch))."""
    d = p["dims"]
    if p["kind"] == "box":
        half = np.array([d["x"], d["y"], d["z"]], dtype=np.float64) * 0.5
    elif p["kind"] == "rod":
        half = np.array([d["r"], d["r"], d["h"]], dtype=np.float64) * 0.5
    else:
        raise ValueError("corners only apply to box/rod")
    signs = np.asarray([[-1, -1, -1], [-1, -1, 1], [-1, 1, -1], [-1, 1, 1],
                        [1, -1, -1], [1, -1, 1], [1, 1, -1], [1, 1, 1]],
                       dtype=np.float64)
    local = signs * half[None, :]
    yaw, pitch = math.radians(p.get("yaw", 0.0)), math.radians(p.get("pitch", 0.0))
    cy, sy, cp, sp = math.cos(yaw), math.sin(yaw), math.cos(pitch), math.sin(pitch)
    rot = np.array([[cy * cp, -sy, cy * sp],
                    [sy * cp, cy, sy * sp],
                    [-sp, 0.0, cp]], dtype=np.float64)
    return local @ rot.T + np.asarray(p["center"], dtype=np.float64)[None, :]


def _primitive_bounds(p):
    c = np.asarray(p["center"], dtype=np.float64)
    if p["kind"] in ("box", "rod"):
        corners = _corner_points(p)
        return corners.min(axis=0), corners.max(axis=0)
    d = p["dims"]
    r, h = float(d["r"]), float(d["h"])
    return c - np.array([r, r, h * 0.5]), c + np.array([r, r, h * 0.5])


def _render_descriptor(p):
    """One flat-shaded WebGL descriptor for every source model primitive."""
    d = p["dims"]
    shape = p["kind"]
    if shape == "box":
        size = [float(d["x"]), float(d["y"]), float(d["z"])]
    else:
        size = [2.0 * float(d["r"]), 2.0 * float(d["r"]), float(d["h"])]
    tags = copy.deepcopy(p["tags"])
    out = {
        "kind": tags["visual_kind"],
        "primitive": shape,
        "webgl_kind": shape,
        "center": [float(v) for v in p["center"]],
        "size": size,
        "dims": copy.deepcopy(d),
        "yaw": math.radians(float(p.get("yaw", 0.0))),
        "pitch": math.radians(float(p.get("pitch", 0.0))),
        "yaw_deg": float(p.get("yaw", 0.0)),
        "pitch_deg": float(p.get("pitch", 0.0)),
        "color": p["rgba8"],
        "rgba8": p["rgba8"],
        "tags": tags,
        "model_id": p["model_id"],
        "primitive_index": p["primitive_index"],
        "flat_shaded": True,
    }
    if shape in ("cylinder", "cone", "rod"):
        out["segments"] = SHELL_SEGMENTS if shape == "cylinder" else 9
    if tags.get("hollow"):
        out.update({"hollow": True, "inner_radius": float(d["inner_r"]),
                    "open_top": True, "open_bottom": True,
                    "bore_diameter_m": 2.0 * float(d["inner_r"]),
                    "segments": SHELL_SEGMENTS})
    return out


def _box_collider(center, half, yaw, p, z0=None, z1=None):
    return {"type": "box", "kind": "building",
            "center": [float(v) for v in center],
            "half": [float(v) for v in half], "yaw": float(yaw),
            "z0": float(center[2] - half[2] if z0 is None else z0),
            "z1": float(center[2] + half[2] if z1 is None else z1),
            "model_id": p["model_id"], "primitive_index": p["primitive_index"],
            "role": p["tags"].get("role", "solid")}


def _shell_colliders(p):
    """Approximate a hollow cylinder with 16 OBBs, preserving its circular bore."""
    c = p["center"]
    d = p["dims"]
    outer, inner, h = float(d["r"]), float(d["inner_r"]), float(d["h"])
    mid = 0.5 * (outer + inner)
    radial_half = 0.5 * (outer - inner) + 0.02
    tangent_half = outer * math.tan(math.pi / SHELL_SEGMENTS) + 0.02
    out = []
    for k in range(SHELL_SEGMENTS):
        a = 2.0 * math.pi * k / SHELL_SEGMENTS
        center = [c[0] + mid * math.cos(a), c[1] + mid * math.sin(a), c[2]]
        col = _box_collider(center, [radial_half, tangent_half, 0.5 * h], a, p)
        col.update({"part": "hollow_chimney_shell", "shell_segment": k,
                    "inner_radius": inner, "bore_diameter_m": 2.0 * inner})
        out.append(col)
    return out


def _primitive_colliders(p):
    if p["tags"]["collider_hint"] != "solid":
        return []
    shape, c, d = p["kind"], p["center"], p["dims"]
    if shape == "cylinder" and p["tags"].get("hollow"):
        return _shell_colliders(p)
    if shape in ("cylinder", "cone"):
        r, h = float(d["r"]), float(d["h"])
        return [{"type": "cylinder", "kind": "building",
                 "center": [float(v) for v in c], "radius": r, "height": h,
                 "z0": float(c[2] - 0.5 * h), "z1": float(c[2] + 0.5 * h),
                 "model_id": p["model_id"], "primitive_index": p["primitive_index"],
                 "role": p["tags"].get("role", "solid")}]
    if shape in ("box", "rod"):
        if abs(float(p.get("pitch", 0.0))) > 1e-9 or shape == "rod":
            lo, hi = _primitive_bounds(p)
            center, half = 0.5 * (lo + hi), 0.5 * (hi - lo)
            return [_box_collider(center, half, 0.0, p, lo[2], hi[2])]
        half = [0.5 * float(d["x"]), 0.5 * float(d["y"]), 0.5 * float(d["z"])]
        return [_box_collider(c, half, math.radians(float(p.get("yaw", 0.0))), p)]
    raise ValueError("unknown primitive %r" % shape)


def _rasterize_bando(placed, grid=GRID):
    """Exact flight-plane masks for shells; conservative pitched-box footprints."""
    occ = np.zeros((grid, grid), dtype=np.float32)
    height_map = np.zeros((grid, grid), dtype=np.float32)
    yy, xx = np.mgrid[0:grid, 0:grid].astype(np.float64)
    z_flight = float(sg.FLIGHT_Z)
    for p in placed:
        if p["tags"]["collider_hint"] != "solid":
            continue
        lo, hi = _primitive_bounds(p)
        if hi[0] < 0.0 or hi[1] < 0.0 or lo[0] > grid - 1 or lo[1] > grid - 1:
            raise ValueError("primitive outside arena: %s/%d" %
                             (p["model_id"], p["primitive_index"]))
        c = p["center"]
        shape, d = p["kind"], p["dims"]
        if shape == "box" and abs(float(p.get("pitch", 0.0))) < 1e-9:
            a = math.radians(float(p.get("yaw", 0.0)))
            dx, dy = xx - c[0], yy - c[1]
            co, si = math.cos(a), math.sin(a)
            lx, ly = co * dx + si * dy, -si * dx + co * dy
            footprint = ((np.abs(lx) <= 0.5 * float(d["x"]) + 1e-6) &
                         (np.abs(ly) <= 0.5 * float(d["y"]) + 1e-6))
        elif shape in ("cylinder", "cone") or (shape == "rod" and
                                                abs(float(p.get("pitch", 0.0))) < 1e-9):
            d2 = (xx - c[0]) ** 2 + (yy - c[1]) ** 2
            footprint = d2 <= float(d["r"]) ** 2
            if p["tags"].get("hollow"):
                footprint &= d2 >= float(d["inner_r"]) ** 2
        else:
            footprint = ((xx >= lo[0]) & (xx <= hi[0]) &
                         (yy >= lo[1]) & (yy <= hi[1]))
        height_map[footprint] = np.maximum(height_map[footprint], float(hi[2]))
        if lo[2] - 1e-9 <= z_flight <= hi[2] + 1e-9:
            flight_mask = footprint
            if shape == "cone":
                frac = (z_flight - lo[2]) / max(float(d["h"]), 1e-9)
                radius = float(d["r"]) * max(0.0, 1.0 - frac)
                flight_mask = (xx - c[0]) ** 2 + (yy - c[1]) ** 2 <= radius ** 2
            occ[flight_mask] = 1.0
    return occ, height_map


def _point_distance(collider, point):
    """Signed distance to an analytic box/cylinder (negative means inside)."""
    c = np.asarray(collider["center"], dtype=np.float64)
    delta = np.asarray(point, dtype=np.float64) - c
    if collider["type"] == "box":
        a = float(collider.get("yaw", 0.0))
        co, si = math.cos(a), math.sin(a)
        local = np.array([co * delta[0] + si * delta[1],
                          -si * delta[0] + co * delta[1], delta[2]])
        q = np.abs(local) - np.asarray(collider["half"], dtype=np.float64)
        return float(np.linalg.norm(np.maximum(q, 0.0)) + min(float(q.max()), 0.0))
    dr = math.hypot(delta[0], delta[1]) - float(collider["radius"])
    dz = abs(delta[2]) - 0.5 * float(collider["height"])
    return float(math.hypot(max(dr, 0.0), max(dz, 0.0)) + min(max(dr, dz), 0.0))


def _vertical_clearance(colliders, xy, z0=VERTICAL_Z0, z1=VERTICAL_Z1):
    samples = list(np.linspace(z0, z1, int(math.ceil((z1 - z0) / 0.20)) + 1))
    for c in colliders:
        samples.extend((float(c["z0"]), float(c["z1"]),
                        0.5 * float(c["z0"] + c["z1"])))
    best = float("inf")
    for z in samples:
        if z0 - 1e-9 <= z <= z1 + 1e-9:
            point = np.array([xy[0], xy[1], min(max(z, z0), z1)], dtype=np.float64)
            for collider in colliders:
                best = min(best, _point_distance(collider, point))
    return float(best)


# Low-poly tree species palette. Each selected forest_grove tree is restamped
# with one species so a grove reads as several asset types (conifer / broadleaf /
# autumn / dead) instead of one repeated green cone. Proportions are applied to
# the tree's canopy_r / trunk_r / height / canopy_base, so the analytic colliders
# (built later from those same fields) stay consistent with what is rendered.
TREE_SPECIES = (
    {"name": "pine",      "color": "#2f6b3a", "canopy": 0.78, "height": 1.20, "trunk": 0.95, "base_frac": 0.30},
    {"name": "spruce",    "color": "#255230", "canopy": 0.68, "height": 1.30, "trunk": 0.88, "base_frac": 0.24},
    {"name": "broadleaf", "color": "#3f7d3f", "canopy": 1.14, "height": 0.86, "trunk": 1.16, "base_frac": 0.44},
    {"name": "autumn",    "color": "#9a5f22", "canopy": 1.05, "height": 0.95, "trunk": 1.05, "base_frac": 0.40},
    {"name": "dead",      "color": "#6b563c", "canopy": 0.52, "height": 1.08, "trunk": 1.10, "base_frac": 0.58},
)


def _tree_objects(seed, rng, instances):
    """Select scene_gen_v2 forest trees without touching the reserved corridor."""
    forest_seed = (int(seed) * 1000003 + 424242) % (2 ** 31 - 1)
    forest = sg.generate_scene(forest_seed, grid=GRID, archetype="forest_grove",
                               spline_roads=False)
    trees = [o for o in forest["objects"] if o["kind"] == "tree"]
    selected = []
    for index in rng.permutation(len(trees)):
        tree = trees[index]
        x, y = float(tree["center"][0]), float(tree["center"][1])
        radius = float(tree["canopy_r"])
        # Five metres of protected half-width leaves >2 cells after rasterization.
        if abs(y - 32.0) < radius + 5.0:
            continue
        if math.hypot(x - 32.0, y - 32.0) < radius + 4.0:
            continue
        blocked = False
        for inst in instances:
            lx, ly = _rot2(x - inst["center"][0], y - inst["center"][1],
                           -inst["yaw_deg"])
            footprint = inst["footprint"]
            if (abs(lx) <= 0.5 * footprint[0] + radius + 1.0 and
                    abs(ly) <= 0.5 * footprint[1] + radius + 1.0):
                blocked = True
                break
        if not blocked:
            tree = copy.deepcopy(tree)
            spec = TREE_SPECIES[int(rng.integers(0, len(TREE_SPECIES)))]
            tree["species"] = spec["name"]
            tree["color"] = spec["color"]
            tree["canopy_r"] = float(tree["canopy_r"]) * spec["canopy"]
            tree["trunk_r"] = float(tree["trunk_r"]) * spec["trunk"]
            tree["height"] = float(tree["height"]) * spec["height"]
            tree["canopy_base"] = float(tree["height"]) * spec["base_frac"]
            selected.append(tree)
        if len(selected) >= 24:
            break
    if len(selected) < 6:
        raise RuntimeError("forest filter left only %d trees" % len(selected))
    return selected, forest["map_id"]


def load_hazards(path=HAZARD_PATH):
    """Optional drone-hazard model library. Same low-poly contract as
    load_models but without the fixed building-count assertion; {} if absent."""
    if not os.path.exists(path):
        return {}
    with open(path, "r") as f:
        lib = json.load(f)
    out = {}
    for model in lib["models"]:
        assert len(model["primitives"]) < 120
        assert len(model["footprint"]) == 2
        for p in model["primitives"]:
            assert p["kind"] in ("box", "cylinder", "cone", "rod")
            assert len(p["center"]) == 3
            assert p["tags"]["collider_hint"] in ("solid", "none")
            assert p["tags"]["visual_kind"] in ("building", "tree", "car", "landmark")
        out[model["id"]] = model
    return out


def _scatter_hazards(seed, rng, instances, placed, objects, colliders,
                     ids=("PowerLineRow", "RockOutcrop", "WaterTower")):
    """Place a few standalone hazard models at corridor-safe free spots.
    Skips (never raises) if a hazard cannot be placed; hazards are obstacle
    garnish, not a hard scene gate."""
    hazards = load_hazards()
    for mid in ids:
        model = hazards.get(mid)
        if model is None:
            continue
        half = [0.5 * float(model["footprint"][0]), 0.5 * float(model["footprint"][1])]
        rmax = max(half) + 1.5
        for _ in range(48):
            x = float(rng.uniform(rmax, GRID - rmax))
            y = float(rng.uniform(rmax, GRID - rmax))
            if abs(y - 32.0) < half[1] + 5.0:          # protect start->goal corridor
                continue
            if math.hypot(x - 32.0, y - 32.0) < max(half) + 4.0:  # protect vertical line
                continue
            blocked = False
            for inst in instances:
                lx, ly = _rot2(x - inst["center"][0], y - inst["center"][1],
                               -inst["yaw_deg"])
                if (abs(lx) <= 0.5 * inst["footprint"][0] + half[0] + 1.5 and
                        abs(ly) <= 0.5 * inst["footprint"][1] + half[1] + 1.5):
                    blocked = True
                    break
            if blocked:
                continue
            yaw = float(rng.choice(np.array([0.0, 90.0, 180.0, 270.0])))
            qs = [_place_primitive(primitive, mid, j, [x, y], yaw)
                  for j, primitive in enumerate(model["primitives"])]
            fits = True
            for q in qs:                       # never commit a primitive off-arena
                lo, hi = _primitive_bounds(q)
                if lo[0] < 0.0 or hi[0] > GRID or lo[1] < 0.0 or hi[1] > GRID:
                    fits = False
                    break
            if not fits:
                continue
            for q in qs:
                placed.append(q); objects.append(_render_descriptor(q))
                colliders.extend(_primitive_colliders(q))
            instances.append({"model_id": mid, "center": [float(x), float(y), 0.0],
                              "yaw_deg": yaw,
                              "footprint": [float(v) for v in model["footprint"]],
                              "height": float(model["height"]),
                              "primitive_count": len(model["primitives"])})
            break


def generate_scene(seed, grid=GRID, archetype="bando_chimney", with_trees=None):
    """Place 2--4 models and return a verified 64x64 DroneWorld v2 scene."""
    if int(grid) != GRID:
        raise ValueError("BANDO scenes are fixed at 64x64")
    if archetype in ("chimney", "bando_chimney"):
        archetype = "bando_chimney"
    elif archetype in ("mixed", "bando_mixed"):
        archetype = "bando_mixed"
    else:
        raise ValueError("unknown BANDO archetype %r" % archetype)
    seed = int(seed)
    rng = np.random.default_rng(seed)
    models = load_models()
    model_ids = list(models)
    count = 2 + int(rng.integers(0, 3))
    primary_slot = [32.0, 48.0]
    other_slots = [[16.0, 16.0], [48.0, 16.0], [16.0, 48.0], [48.0, 48.0]]
    if archetype == "bando_chimney":
        others = [mid for mid in model_ids if mid != "AbandonedFactory"]
        rng.shuffle(others)
        chosen = ["AbandonedFactory"] + others[:count - 1]
        slot_order = list(rng.permutation(len(other_slots)))
        slots = [primary_slot] + [other_slots[i] for i in slot_order[:count - 1]]
    else:
        rng.shuffle(model_ids)
        chosen = model_ids[:count]
        all_slots = [primary_slot] + other_slots
        slot_order = list(rng.permutation(len(all_slots)))
        slots = [all_slots[i] for i in slot_order[:count]]
    with_trees = True if with_trees is None else bool(with_trees)

    placed, objects, colliders, instances = [], [], [], []
    for i, (mid, xy) in enumerate(zip(chosen, slots)):
        yaw = 0.0 if i == 0 and archetype == "bando_chimney" else \
            float(rng.choice(np.array([0.0, 90.0, 180.0, 270.0])))
        model = models[mid]
        instance = {"model_id": mid, "center": [float(xy[0]), float(xy[1]), 0.0],
                    "yaw_deg": yaw, "footprint": [float(v) for v in model["footprint"]],
                    "height": float(model["height"]),
                    "primitive_count": len(model["primitives"])}
        instances.append(instance)
        for j, primitive in enumerate(model["primitives"]):
            p = _place_primitive(primitive, mid, j, xy, yaw)
            placed.append(p)
            objects.append(_render_descriptor(p))
            colliders.extend(_primitive_colliders(p))

    _scatter_hazards(seed, rng, instances, placed, objects, colliders)
    occ, height_map = _rasterize_bando(placed, GRID)
    tree_source = None
    if with_trees:
        try:
            trees, tree_source = _tree_objects(seed, rng, instances)
        except RuntimeError as exc:
            # A seed whose forest filter cannot place a grove still builds a
            # valid scene; trees are an obstacle garnish, not a hard gate.
            print("WARN seed=%s keeping scene tree-free: %s" % (seed, exc))
            trees, tree_source = [], None
        tree_colliders = []
        for tree in trees:
            tree_colliders.extend(sg._colliders_for(tree))
        tree_occ, tree_height = sg._rasterize_colliders(tree_colliders, GRID)
        occ = np.maximum(occ, tree_occ).astype(np.float32)
        height_map = np.maximum(height_map, tree_height).astype(np.float32)
        objects.extend(trees)
        colliders.extend(tree_colliders)

    start = np.array([4.0, 32.0], dtype=np.float32)
    goal = np.array([60.0, 32.0], dtype=np.float32)
    sdf = sg.compute_sdf(occ).astype(np.float32)
    hollow = [p for p in placed if p["tags"].get("hollow")]
    if archetype == "bando_chimney":
        chimney = next(p for p in placed if p["model_id"] == "AbandonedFactory" and
                       p["tags"].get("hollow"))
        xy = [float(chimney["center"][0]), float(chimney["center"][1])]
        line_kind = "chimney_dive"
        line_bore = 2.0 * float(chimney["dims"]["inner_r"])
    else:
        xy = [32.0, 32.0]
        line_kind = "open_column"
        line_bore = None
    vertical_clearance = _vertical_clearance(colliders, xy)
    bfs = bool(sg.bfs_solvable(occ, start, goal))
    margin = bool(sg.margin_solvable(sdf, start, goal, margin=MARGIN_CELLS))
    vertical = bool(vertical_clearance >= float(sg.DRONE_R))
    map_id = "bando_%s_%d" % ("chimney" if archetype == "bando_chimney" else "mixed", seed)
    scene = {
        "grid": GRID, "archetype": archetype, "seed": seed, "map_id": map_id,
        "occ": occ.astype(np.float32), "sdf": sdf,
        "height_map": height_map.astype(np.float32),
        "start": start, "goal": goal, "objects": objects,
        "roads": [], "road_spines": [], "polylines": [], "colliders": colliders,
        "free_frac": float(1.0 - occ.mean()), "n_objects": len(objects),
        "n_colliders": len(colliders), "flight_z": float(sg.FLIGHT_Z),
        "drone_radius": float(sg.DRONE_R), "bando_models": instances,
        "tree_source_map_id": tree_source,
        "chimney_bore_diameter_m": (min(2.0 * float(p["dims"]["inner_r"]) for p in hollow)
                                    if hollow else None),
        "vertical_flight_line": {
            "kind": line_kind, "xy": xy, "z0": float(VERTICAL_Z0),
            "z1": float(VERTICAL_Z1),
            "points": [[xy[0], xy[1], float(VERTICAL_Z0)],
                       [xy[0], xy[1], float(VERTICAL_Z1)]],
            "bore_diameter_m": line_bore,
            "clearance_m": vertical_clearance,
            "drone_radius_m": float(sg.DRONE_R), "clear": vertical,
        },
        "verification": {"bfs": bfs, "margin": margin,
                         "margin_cells": float(MARGIN_CELLS),
                         "vertical_clear": vertical,
                         "vertical_clearance_m": vertical_clearance},
    }
    if not (bfs and margin and vertical):
        raise RuntimeError("scene verification failed seed=%d bfs=%s margin=%s "
                           "vertical=%s clearance=%.3f" %
                           (seed, bfs, margin, vertical, vertical_clearance))
    reference = sg.astar_reference(scene, clearance=MARGIN_CELLS).astype(np.float32)
    scene["ground_reference"] = reference
    scene["verification"]["ground_reference_points"] = int(len(reference))
    return scene


def _dump_preview(scene):
    _mod = os.environ.get("BANDO_TRACE_MOD_DIR")
    if _mod:
        sys.path.append(_mod)
    import trace_dumper as td

    if scene["archetype"] == "bando_chimney":
        run_id = "bando_kimi_chimney_%d" % scene["seed"]
    else:
        run_id = "bando_kimi_mixed_%d" % scene["seed"]
    z = float(scene["flight_z"])
    reference = scene["ground_reference"]
    points = [[float(p[0]), float(p[1]), z] for p in reference]
    meta = {"split": "ood", "arena_size": [64, 64, 16],
            "start": [float(scene["start"][0]), float(scene["start"][1]), z],
            "goal": [float(scene["goal"][0]), float(scene["goal"][1]), z],
            "iteration": 0, "commit_sha": "", "family": scene["archetype"],
            "archetype": scene["archetype"], "flight_z": z,
            "objects": scene["objects"], "roads": scene["roads"],
            "bando_models": scene["bando_models"],
            "vertical_flight_line": scene["vertical_flight_line"],
            "tree_source_map_id": scene["tree_source_map_id"]}
    metrics = {"planner": "scene_gen_v2.astar_reference", "margin_m": 2.0,
               "margin_cells": 2.0, "n_pts": len(points), "success": 1.0,
               "collision": 0.0, "bfs": True, "vertical_clear": True,
               "vertical_clearance_m": scene["vertical_flight_line"]["clearance_m"],
               "chimney_bore_diameter_m": scene["chimney_bore_diameter_m"]}
    path = td.dump_trace(TRACE_DIR, run_id=run_id, map_id=scene["map_id"],
                         traj_name="astar_ref", points=points, metrics=metrics,
                         meta=meta, obstacles=sg.scene_obstacles(scene),
                         field_grid=scene["occ"], max_files=0)
    with open(path, "r") as f:
        written = json.load(f)
    assert written["run_id"] == run_id and written["map_id"] == scene["map_id"]
    assert len(written["objects"]) == len(scene["objects"])
    assert len(written["trajectories"]["astar_ref"]["points"]) == len(points)
    return path


def self_test(dump_traces=True):
    """Generate the three required scenes, assert all gates and dump previews."""
    models = load_models()
    for mid, model in models.items():
        bores = [2.0 * float(p["dims"]["inner_r"]) for p in model["primitives"]
                 if p["tags"].get("hollow")]
        bore_text = ",".join("%.2f" % b for b in bores) if bores else "none"
        print("MODEL %-20s primitives=%3d chimney_bore_m=%s" %
              (mid, len(model["primitives"]), bore_text))
    rows = []
    for seed, archetype in SELF_TEST_CASES:
        t0 = time.perf_counter()
        scene = generate_scene(seed, archetype=archetype)
        elapsed_ms = (time.perf_counter() - t0) * 1000.0
        assert scene["occ"].shape == (64, 64)
        assert scene["occ"].dtype == scene["sdf"].dtype == scene["height_map"].dtype == np.float32
        assert 2 <= len(scene["bando_models"]) <= 8  # buildings + scattered hazards
        assert sg.bfs_solvable(scene["occ"], scene["start"], scene["goal"])
        assert sg.margin_solvable(scene["sdf"], scene["start"], scene["goal"], margin=2.0)
        assert scene["verification"]["vertical_clear"]
        expected_primitives = sum(m["primitive_count"] for m in scene["bando_models"])
        bando_objects = [o for o in scene["objects"] if "model_id" in o]
        assert len(bando_objects) == expected_primitives
        assert all(o.get("primitive") in ("box", "cylinder", "cone", "rod") and
                   o.get("webgl_kind") == o["primitive"] and
                   o["tags"]["visual_kind"] in ("building", "tree", "car", "landmark")
                   for o in bando_objects)
        if archetype == "bando_chimney":
            assert scene["vertical_flight_line"]["kind"] == "chimney_dive"
            assert scene["vertical_flight_line"]["bore_diameter_m"] >= 2.2
        trace_path = _dump_preview(scene) if dump_traces else None
        bore = scene["chimney_bore_diameter_m"]
        print("SCENE seed=%d archetype=%s models=%d objects=%d colliders=%d "
              "ms=%.2f BFS=True margin=True vertical=True bore_m=%s" %
              (seed, archetype, len(scene["bando_models"]), scene["n_objects"],
               scene["n_colliders"], elapsed_ms,
               "none" if bore is None else "%.2f" % bore))
        rows.append({"seed": seed, "archetype": archetype,
                     "map_id": scene["map_id"], "generation_ms": elapsed_ms,
                     "models": len(scene["bando_models"]),
                     "objects": scene["n_objects"], "colliders": scene["n_colliders"],
                     "chimney_bore_diameter_m": bore,
                     "vertical_clearance_m": scene["vertical_flight_line"]["clearance_m"],
                     "trace_path": trace_path})
    return rows


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--no-traces", action="store_true")
    args = parser.parse_args()
    if args.self_test or not args.no_traces:
        self_test(dump_traces=not args.no_traces)
    else:
        parser.print_help()


if __name__ == "__main__":
    main()
