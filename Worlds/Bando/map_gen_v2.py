#!/usr/bin/env python3
"""DroneWorld v2 procedural city-map generator (pure numpy, no torch).

Deliverable of the DroneWorld v2 brief.  Six archetypes over 32x32 and 64x64
grids, deterministic seeding, guaranteed 2D BFS solvability with >= 2-cell
corridor margin and 2.5-cell clear start/goal pads.

Scene contract
--------------
occ        (G,G) float32  1.0 where geometry blocks flight at z = 1.5 m
sdf        (G,G) float32  exact Euclidean signed distance (negative inside),
                          same algorithm as lane4_gate/prepare.py::_compute_sdf
height_map (G,G) float32  obstacle top elevation in metres (0 = free ground)
start/goal (2,)  float32  cell-centre coordinates
objects    list of dict   {kind: building|tree|road|car, center:[x,y,z],
                           size:[sx,sy,h], yaw: rad, color: hex}
                          trees additionally carry trunk_r, canopy_r, height,
                          canopy_base.  Render-only: never passed to plan_fn.

CLI
---
  python map_gen_v2.py --build-bank           # 64x64 + 32x32 OOD banks
  python map_gen_v2.py --preview-traces DIR   # 6 A* reference preview traces
  python map_gen_v2.py --self-test            # invariants + judge cross-check
"""
import argparse
import heapq
import json
import math
import os
import sys
import time

import numpy as np

ARCHETYPES = ("urban_canyon", "suburban_intersection", "forest_grove",
              "courtyard_complex", "highway_overpass", "mixed_delivery")

BUILDING_COLORS = ("#8b95a5", "#6d7889", "#9aa6b6", "#7a6f66", "#5e6a78",
                   "#a3aab5", "#87796d")
TREE_COLORS = ("#2f6b3a", "#3b7d45", "#275a32", "#447f4a", "#356f3f")
CAR_COLORS = ("#c0504d", "#4f81bd", "#d8b44a", "#d0d4d9", "#6aa87a", "#8a6fb0")
ROAD_COLOR = "#3a3f45"
HIGHWAY_COLOR = "#31363c"
TRACK_COLOR = "#5a4a38"

CORRIDOR_HALF = 2.75     # free-flight half width carved through every scene
PAD_RADIUS = 2.5         # clear start/goal pad (brief mandate)
MARGIN_CELLS = 2.0       # >= 2-cell corridor margin (brief mandate)


# --------------------------------------------------------------------------
# geometry helpers
# --------------------------------------------------------------------------
def _disc_mask(G, cx, cy, r):
    yy, xx = np.mgrid[0:G, 0:G]
    return ((xx - cx) ** 2 + (yy - cy) ** 2) <= float(r) ** 2


def _rect_mask(G, cx, cy, sx, sy, yaw):
    yy, xx = np.mgrid[0:G, 0:G]
    dx, dy = xx - cx, yy - cy
    c, s = math.cos(yaw), math.sin(yaw)
    lx = c * dx + s * dy
    ly = -s * dx + c * dy
    eps = 1e-6
    return (np.abs(lx) <= sx * 0.5 + eps) & (np.abs(ly) <= sy * 0.5 + eps)


def _seg_dist(G, pts_a, pts_b):
    """Distance from every cell centre to segment a-b."""
    yy, xx = np.mgrid[0:G, 0:G].astype(np.float64)
    ax, ay = float(pts_a[0]), float(pts_a[1])
    bx, by = float(pts_b[0]), float(pts_b[1])
    dx, dy = bx - ax, by - ay
    L2 = dx * dx + dy * dy
    if L2 < 1e-12:
        return np.hypot(xx - ax, yy - ay)
    t = ((xx - ax) * dx + (yy - ay) * dy) / L2
    t = np.clip(t, 0.0, 1.0)
    return np.hypot(xx - (ax + t * dx), yy - (ay + t * dy))


def _poly_mask(G, poly, radius):
    m = np.zeros((G, G), dtype=bool)
    for a, b in zip(poly[:-1], poly[1:]):
        m |= _seg_dist(G, a, b) <= radius
    return m


def _seg_frames(poly):
    out = []
    for a, b in zip(poly[:-1], poly[1:]):
        a = np.asarray(a, dtype=np.float64)
        b = np.asarray(b, dtype=np.float64)
        d = b - a
        L = float(np.hypot(d[0], d[1]))
        if L < 1e-6:
            continue
        u = np.array([d[0] / L, d[1] / L])
        out.append({"a": a, "b": b, "u": u, "n": np.array([-u[1], u[0]]),
                    "L": L, "yaw": math.atan2(u[1], u[0])})
    return out


# --------------------------------------------------------------------------
# exact SDF -- same algorithm as lane4_gate/prepare.py::_compute_sdf
# --------------------------------------------------------------------------
def _min_dist(pts, ref, chunk=512):
    out = np.empty(len(pts), dtype=np.float32)
    for i in range(0, len(pts), chunk):
        p = pts[i:i + chunk]
        d2 = ((p[:, None, 0] - ref[None, :, 0]) ** 2 +
              (p[:, None, 1] - ref[None, :, 1]) ** 2)
        out[i:i + chunk] = np.sqrt(d2.min(axis=1))
    return out


def compute_sdf(occ):
    occ = np.asarray(occ, dtype=np.float32)
    G = int(occ.shape[0])
    yy, xx = np.mgrid[0:G, 0:G].astype(np.float32)
    pts = np.stack([xx.ravel(), yy.ravel()], axis=1).astype(np.float32)
    is_obs = occ.ravel() > 0.5
    obs = pts[is_obs]
    free = pts[~is_obs]
    if len(obs) == 0:
        return np.full((G, G), float(G), dtype=np.float32)
    d_out = _min_dist(pts, obs).reshape(G, G)
    d_in = _min_dist(pts, free).reshape(G, G)
    return np.where(occ > 0.5, -d_in, d_out).astype(np.float32)


# --------------------------------------------------------------------------
# endpoint + route sampling
# --------------------------------------------------------------------------
def _sample_endpoints(rng, G):
    pad = 3.0
    hi = float(G) - 3.0
    lo, hh = 4.0, float(G) - 4.0
    for _ in range(64):
        mode = int(rng.integers(0, 6))
        a = float(rng.uniform(lo, hh))
        b = float(rng.uniform(lo, hh))
        if mode == 0:
            s, g = (pad, a), (hi, b)
        elif mode == 1:
            s, g = (hi, a), (pad, b)
        elif mode == 2:
            s, g = (a, pad), (b, hi)
        elif mode == 3:
            s, g = (a, hi), (b, pad)
        elif mode == 4:  # main diagonal corner to corner
            q = float(rng.uniform(2.5, 5.0))
            s, g = (pad + q - 3.0, pad + q - 3.0), (hi - q + 3.0, hi - q + 3.0)
        else:            # anti-diagonal
            q = float(rng.uniform(2.5, 5.0))
            s, g = (hi - q + 3.0, pad + q - 3.0), (pad + q - 3.0, hi - q + 3.0)
        d = math.hypot(g[0] - s[0], g[1] - s[1])
        if d >= 0.55 * G:
            return np.array(s, dtype=np.float32), np.array(g, dtype=np.float32)
    return np.array((pad, pad), np.float32), np.array((hi, hi), np.float32)


def _route(start, goal, rng, G):
    d = np.asarray(goal, np.float64) - np.asarray(start, np.float64)
    L = float(np.hypot(d[0], d[1]))
    u = d / max(L, 1e-9)
    n = np.array([-u[1], u[0]])
    k = 2 if L > 16.0 else 1
    poly = [np.asarray(start, np.float64)]
    for i in range(1, k + 1):
        t = i / (k + 1.0)
        off = float(rng.normal(0.0, 0.13 * L))
        off = float(np.clip(off, -0.18 * G, 0.18 * G))
        p = poly[0] + d * t + n * off
        p = np.clip(p, 4.0, G - 4.0)
        poly.append(p)
    poly.append(np.asarray(goal, np.float64))
    return poly


# --------------------------------------------------------------------------
# scene objects
# --------------------------------------------------------------------------
def _obj(kind, center, size, yaw, color, **extra):
    d = {"kind": str(kind),
         "center": [float(v) for v in center],
         "size": [float(v) for v in size],
         "yaw": float(yaw),
         "color": str(color)}
    for k, v in extra.items():
        d[k] = float(v) if isinstance(v, (int, float, np.floating)) else v
    return d


def _building(cx, cy, w, d, h, yaw, rng):
    return _obj("building", (cx, cy, h * 0.5), (w, d, h), yaw,
                str(rng.choice(BUILDING_COLORS)))


def _car(cx, cy, yaw, rng, length=2.2, width=1.05, h=None):
    h = float(h if h is not None else rng.uniform(1.4, 1.8))
    return _obj("car", (cx, cy, h * 0.5), (length, width, h), yaw,
                str(rng.choice(CAR_COLORS)))


def _tree(cx, cy, rng, canopy_r=None):
    cr = float(canopy_r if canopy_r is not None else rng.uniform(1.2, 3.2))
    tr = float(rng.uniform(0.16, 0.34))
    h = float(rng.uniform(4.0, 9.0))
    # low canopy on purpose: the grove blocks the 1.5 m flight plane
    cb = float(rng.uniform(0.9, 1.4))
    return _obj("tree", (cx, cy, h * 0.5), (2 * cr, 2 * cr, h),
                float(rng.uniform(0, math.pi)), str(rng.choice(TREE_COLORS)),
                trunk_r=tr, canopy_r=cr, height=h, canopy_base=cb)


class _Ctx:
    """Layout context: collision-free placement bookkeeping."""

    def __init__(self, G, rng, corridor, pads=None):
        self.G = G
        self.rng = rng
        self.corridor = corridor
        self.pads = pads if pads is not None else np.zeros((G, G), dtype=bool)
        self.solid = np.zeros((G, G), dtype=bool)
        self.reserved = []
        self.objs = []
        self.s = G / 64.0

    def mask(self, o):
        c = o["center"]
        if o["kind"] == "tree":
            return _disc_mask(self.G, c[0], c[1], o["canopy_r"])
        return _rect_mask(self.G, c[0], c[1], o["size"][0],
                          o["size"][1], o["yaw"])

    def _blocked(self, m, allow_corridor=False):
        if not m.any():
            return True
        if (m & self.solid).any():
            return True
        if (m & self.pads).any():
            return True
        if not allow_corridor and (m & self.corridor).any():
            return True
        for rm in self.reserved:
            if (m & rm).any():
                return True
        return False

    def add(self, o, allow_corridor=False):
        m = self.mask(o)
        if self._blocked(m, allow_corridor):
            return False
        self.solid |= m
        self.objs.append(o)
        return True

    def add_road(self, cx, cy, length, width, yaw, color=ROAD_COLOR, z=0.03):
        self.objs.append(_obj("road", (cx, cy, z), (length, width, 0.06),
                              yaw, color))

    def reserve(self, mask):
        self.reserved.append(mask)


def _road_along(ctx, frames, width, color=ROAD_COLOR):
    for f in frames:
        mid = 0.5 * (f["a"] + f["b"])
        ctx.add_road(mid[0], mid[1], f["L"] + width * 0.5, width,
                     f["yaw"], color)
    for p in [frames[0]["a"]] + [f["b"] for f in frames]:
        ctx.add_road(p[0], p[1], width * 1.02, width * 1.02, 0.0, color)


def _walk(f, step, offset, rng):
    t = float(rng.uniform(0.4, 1.4))
    while t < f["L"] - 0.4:
        yield t, f["a"] + f["u"] * t + f["n"] * offset
        t += step


def _buildings_along(ctx, frames, road_hw, rng, setback=(0.8, 2.6),
                     w_range=(3.0, 6.0), d_range=(3.0, 6.0),
                     h_range=(4.0, 10.0), prob=0.88, step=(2.0, 3.6)):
    s = ctx.s
    for f in frames:
        t = float(rng.uniform(1.0, 2.5))
        while t < f["L"] - 1.5:
            w = max(2.0, float(rng.uniform(*w_range)) * s)
            d = max(2.0, float(rng.uniform(*d_range)) * s)
            h = float(rng.uniform(*h_range))
            for side in (1.0, -1.0):
                if rng.random() > prob:
                    continue
                sb = float(rng.uniform(*setback))
                off = side * (road_hw + sb + d * 0.5)
                p = f["a"] + f["u"] * t + f["n"] * off
                ctx.add(_building(float(p[0]), float(p[1]), w, d, h,
                                  f["yaw"] + float(rng.choice([0.0, 0.0,
                                                               0.0, math.pi])),
                                  rng))
            t += w * 0.55 + float(rng.uniform(*step))


def _trees_along(ctx, frames, road_hw, rng, n_try, off_range=(3.2, 7.0),
                 canopy=(1.2, 2.4)):
    for _ in range(n_try):
        f = frames[int(rng.integers(0, len(frames)))]
        t = float(rng.uniform(0.5, max(0.6, f["L"] - 0.5)))
        side = float(rng.choice([-1.0, 1.0]))
        off = side * (road_hw + float(rng.uniform(*off_range)))
        p = f["a"] + f["u"] * t + f["n"] * off
        ctx.add(_tree(float(p[0]), float(p[1]), rng,
                      float(rng.uniform(*canopy))))


def _parked_cars(ctx, frames, road_hw, rng, n_try, lane_gap=0.85):
    for _ in range(n_try):
        f = frames[int(rng.integers(0, len(frames)))]
        t = float(rng.uniform(0.5, max(0.6, f["L"] - 0.5)))
        side = float(rng.choice([-1.0, 1.0]))
        wd = max(1.0, 1.85 * ctx.s)
        off = side * max(road_hw - lane_gap, 2.75 + wd * 0.5 + 0.15)
        p = f["a"] + f["u"] * t + f["n"] * off
        ctx.add(_car(float(p[0]), float(p[1]), f["yaw"], rng,
                     length=max(2.0, 4.4 * ctx.s), width=wd))


def _midlane_cars(ctx, frames, rng, n):
    """Stalled vehicles that intrude the flight corridor (validated later)."""
    for _ in range(n):
        f = frames[int(rng.integers(0, len(frames)))]
        t = float(rng.uniform(0.3 * f["L"], max(0.4, 0.7 * f["L"])))
        side = float(rng.choice([-1.0, 1.0]))
        off = side * float(rng.uniform(0.45, 0.8))
        p = f["a"] + f["u"] * t + f["n"] * off
        ctx.add(_car(float(p[0]), float(p[1]), f["yaw"], rng,
                     length=max(2.0, 4.6 * ctx.s),
                     width=max(1.0, 1.9 * ctx.s), h=1.6),
                allow_corridor=True)


# --------------------------------------------------------------------------
# archetypes
# --------------------------------------------------------------------------
def _arch_urban_canyon(ctx, frames, poly, rng, road_hw):
    G = ctx.G
    _road_along(ctx, frames, 2 * road_hw)
    # one side street through an interior vertex, reserved so buildings
    # never overlap the asphalt
    if len(poly) >= 3:
        v = poly[1]
        f = frames[0]
        perp_yaw = f["yaw"] + math.pi * 0.5
        ctx.add_road(v[0], v[1], G * 0.96, 3.4, perp_yaw)
        ctx.reserve(_rect_mask(G, v[0], v[1], G * 0.96, 3.4, perp_yaw))
    _buildings_along(ctx, frames, road_hw, rng, setback=(0.7, 2.4),
                     w_range=(4.0, 9.0), d_range=(4.0, 8.0),
                     h_range=(4.0, 10.0), prob=0.9)
    _parked_cars(ctx, frames, road_hw, rng, n_try=8)
    _trees_along(ctx, frames, road_hw, rng, n_try=6, off_range=(0.6, 1.6),
                 canopy=(1.2, 1.8))
    _midlane_cars(ctx, frames, rng, 2)


def _arch_suburban_intersection(ctx, frames, poly, rng, road_hw):
    G = ctx.G
    road_hw = road_hw * 0.9
    _road_along(ctx, frames, 2 * road_hw)
    # residential cross street at the middle interior vertex (or mid-route)
    if len(poly) >= 3:
        v = poly[1]
        yaw = frames[0]["yaw"] + math.pi * 0.5
    else:
        f = frames[0]
        v = f["a"] + f["u"] * 0.5 * f["L"]
        yaw = f["yaw"] + math.pi * 0.5
    ctx.add_road(v[0], v[1], G * 0.92, 3.2, yaw)
    ctx.reserve(_rect_mask(G, v[0], v[1], G * 0.92, 3.2, yaw))
    _buildings_along(ctx, frames, road_hw, rng, setback=(2.6, 5.5),
                     w_range=(3.2, 5.6), d_range=(3.0, 5.2),
                     h_range=(4.0, 7.0), prob=0.8)
    _trees_along(ctx, frames, road_hw, rng, n_try=14, off_range=(1.4, 5.5))
    _parked_cars(ctx, frames, road_hw, rng, n_try=5)


def _arch_forest_grove(ctx, frames, poly, rng, road_hw):
    G = ctx.G
    # dirt track along the route
    for f in frames:
        mid = 0.5 * (f["a"] + f["b"])
        ctx.add_road(mid[0], mid[1], f["L"] + 2.4, 2.4, f["yaw"], TRACK_COLOR)
    n_try = int(G * G / 55.0)
    clusters = [np.array([rng.uniform(6, G - 6), rng.uniform(6, G - 6)])
                for _ in range(5)]
    for _ in range(n_try):
        if rng.random() < 0.72:
            c = clusters[int(rng.integers(0, len(clusters)))]
            p = c + rng.normal(0.0, 5.5, size=2)
        else:
            p = np.array([rng.uniform(3, G - 3), rng.uniform(3, G - 3)])
        p = np.clip(p, 2.0, G - 2.0)
        ctx.add(_tree(float(p[0]), float(p[1]), rng,
                      float(rng.uniform(1.2, 3.2))))
    # one or two forest cabins
    for _ in range(int(rng.integers(0, 3))):
        f = frames[int(rng.integers(0, len(frames)))]
        t = float(rng.uniform(1.0, max(1.1, f["L"] - 1.0)))
        side = float(rng.choice([-1.0, 1.0]))
        off = side * float(rng.uniform(5.0, 8.0))
        p = f["a"] + f["u"] * t + f["n"] * off
        ctx.add(_building(float(p[0]), float(p[1]),
                          max(2.0, 3.2 * ctx.s), max(2.0, 3.0 * ctx.s),
                          float(rng.uniform(4.0, 5.5)), f["yaw"], rng))
    _midlane_cars(ctx, frames, rng, 1)


def _arch_courtyard_complex(ctx, frames, poly, rng, road_hw):
    G = ctx.G
    s = ctx.s
    _road_along(ctx, frames, 2 * road_hw)
    _buildings_along(ctx, frames, road_hw, rng, setback=(1.2, 3.0),
                     w_range=(3.0, 5.0), d_range=(2.6, 4.6),
                     h_range=(4.0, 9.0), prob=0.55)
    # ring complex set back from the route, on whichever side fits
    mid = 0.5 * (np.asarray(poly[1], float) + np.asarray(poly[-2], float))
    d = np.asarray(poly[-1], float) - np.asarray(poly[0], float)
    L = float(np.hypot(d[0], d[1])) + 1e-9
    n = np.array([-d[1] / L, d[0] / L])
    ox = float(np.clip(8.0 * s + 2.0, 4.0, 9.0))
    oy = float(np.clip(7.0 * s + 1.5, 3.5, 8.0))
    th = float(max(1.6, 2.2 * s))
    h = float(rng.uniform(5.0, 9.0))
    best = None
    for sgn in (1.0, -1.0):
        for shift in (0.0, 0.14 * G, -0.14 * G):
            c = mid + n * sgn * (ox + 5.0 + abs(shift)) + np.array([0.0, shift])
            c = np.clip(c, ox + 1.0, G - ox - 1.0)
            ring = (_rect_mask(G, c[0], c[1], 2 * ox + 0.4, 2 * oy + 0.4, 0.0)
                    & ~_rect_mask(G, c[0], c[1], 2 * ox - 2 * th - 0.6,
                                  2 * oy - 2 * th - 0.6, 0.0))
            if not (ring & ctx.corridor).any() and not (ring & ctx.solid).any():
                best = c
                break
        if best is not None:
            break
    if best is not None:
        c = best
        gap = 3.0 * s
        for sgnx in (-1.0, 1.0):
            halfw = ox - gap * 0.5
            ctx.add(_building(c[0] + sgnx * (gap * 0.5 + halfw), c[1] + oy,
                              max(2.0, 2 * halfw), th, h, 0.0, rng))
            ctx.add(_building(c[0] + sgnx * (gap * 0.5 + halfw), c[1] - oy,
                              max(2.0, 2 * halfw), th, h, 0.0, rng))
        for sgny in (-1.0, 1.0):
            halfh = oy - gap * 0.5
            ctx.add(_building(c[0] + ox, c[1] + sgny * (gap * 0.5 + halfh),
                              th, max(2.0, 2 * halfh), h, 0.0, rng))
            ctx.add(_building(c[0] - ox, c[1] + sgny * (gap * 0.5 + halfh),
                              th, max(2.0, 2 * halfh), h, 0.0, rng))
        # courtyard trees + ring road
        for _ in range(int(rng.integers(2, 5))):
            p = c + np.array([rng.uniform(-ox + th + 1.2, ox - th - 1.2),
                              rng.uniform(-oy + th + 1.2, oy - th - 1.2)])
            ctx.add(_tree(float(p[0]), float(p[1]), rng,
                          float(rng.uniform(1.2, max(1.3, min(2.2, oy - th - 1.0))))))
        for off, ln, yaw in ((oy + 3.2, 2 * ox + 6.4, 0.0),
                             (-oy - 3.2, 2 * ox + 6.4, 0.0),
                             (ox + 3.2, 2 * oy + 6.4, math.pi * 0.5),
                             (-ox - 3.2, 2 * oy + 6.4, math.pi * 0.5)):
            if yaw == 0.0:
                ctx.add_road(c[0], c[1] + off, ln, 3.0, yaw)
            else:
                ctx.add_road(c[0] + off, c[1], ln, 3.0, yaw)
    _parked_cars(ctx, frames, road_hw, rng, n_try=4)


def _arch_highway_overpass(ctx, frames, poly, rng, road_hw):
    G = ctx.G
    s = ctx.s
    _road_along(ctx, frames, 2 * road_hw)
    # motorway perpendicular to the route through its middle
    mid = 0.5 * (np.asarray(poly[1], float) + np.asarray(poly[-2], float))
    d = np.asarray(poly[-1], float) - np.asarray(poly[0], float)
    hw_yaw = math.atan2(d[1], d[0]) + math.pi * 0.5
    cw = float(3.2 + 2.4 * s)      # carriageway width (~11 m at 64)
    median = float(1.6 + 1.2 * s)  # (~2.8 m at 64)
    fwd = np.array([math.cos(hw_yaw), math.sin(hw_yaw)])
    nor = np.array([-math.sin(hw_yaw), math.cos(hw_yaw)])
    for sgn in (1.0, -1.0):
        c = mid + nor * sgn * (median * 0.5 + cw * 0.5)
        ctx.add_road(c[0], c[1], G * 1.05, cw, hw_yaw, HIGHWAY_COLOR)
    # traffic: two lanes per carriageway
    for sgn in (1.0, -1.0):
        for lane in (0.0, cw * 0.5 + 0.4):
            t = float(rng.uniform(1.0, 6.0))
            while t < G - 2.0:
                c = mid + nor * sgn * (median * 0.5 + lane + 0.9) + fwd * (t - G * 0.5)
                if 1.0 < c[0] < G - 1.0 and 1.0 < c[1] < G - 1.0:
                    ctx.add(_car(float(c[0]), float(c[1]), hw_yaw, rng,
                                 length=max(2.0, 4.6 * s),
                                 width=max(1.0, 1.9 * s)))
                t += float(rng.uniform(5.0, 9.0))
    # overpass deck above the route + piers kept outside the corridor
    deck_w = float(4.0 + 1.6 * s)
    yaw = math.atan2(d[1], d[0])
    ctx.add_road(mid[0], mid[1], G * 0.95, deck_w, yaw, "#4a4f57", z=4.6)
    nor2 = np.array([-math.sin(yaw), math.cos(yaw)])
    for t in np.arange(-G * 0.42, G * 0.42, 7.5):
        for sgn in (1.0, -1.0):
            p = mid + np.array([math.cos(yaw), math.sin(yaw)]) * t + \
                nor2 * sgn * (deck_w * 0.5 + 0.9)
            if 1.5 < p[0] < G - 1.5 and 1.5 < p[1] < G - 1.5:
                ctx.add(_building(float(p[0]), float(p[1]), 1.3, 1.3, 4.6,
                                  yaw, rng))
    # buildings flanking the motorway, set well back
    _buildings_along(ctx, frames, road_hw + 5.0, rng, setback=(1.0, 3.0),
                     w_range=(3.0, 6.0), d_range=(3.0, 5.0),
                     h_range=(4.0, 10.0), prob=0.7)
    _trees_along(ctx, frames, road_hw + 4.0, rng, n_try=5,
                 off_range=(0.5, 3.0), canopy=(1.2, 2.0))


def _arch_mixed_delivery(ctx, frames, poly, rng, road_hw):
    G = ctx.G
    _road_along(ctx, frames, 2 * road_hw)
    _buildings_along(ctx, frames, road_hw, rng, setback=(2.0, 5.0),
                     w_range=(6.0, 12.0), d_range=(5.0, 9.0),
                     h_range=(6.0, 9.5), prob=0.75)
    # delivery yard: rows of parked vans on both sides of the middle
    mid = 0.5 * (np.asarray(poly[1], float) + np.asarray(poly[-2], float))
    d = np.asarray(poly[-1], float) - np.asarray(poly[0], float)
    L = float(np.hypot(d[0], d[1])) + 1e-9
    nor = np.array([-d[1] / L, d[0] / L])
    yaw = math.atan2(d[1], d[0])
    u = np.array([d[0] / L, d[1] / L])
    for side in (1.0, -1.0):
        base = mid + nor * side * float(road_hw + 6.0)
        if not (3.0 < base[0] < G - 3.0 and 3.0 < base[1] < G - 3.0):
            continue
        for row in range(2):
            for col in range(5):
                p = base + u * ((col - 2) * 3.2) + nor * side * (row * 3.4)
                ctx.add(_car(float(p[0]), float(p[1]), yaw, rng,
                             length=max(2.4, 5.4 * ctx.s),
                             width=max(1.1, 2.1 * ctx.s), h=1.8))
        ctx.add_road(base[0] - nor[0] * side * 1.6, base[1] - nor[1] * side * 1.6,
                     3.0, 5.0, yaw)
    _trees_along(ctx, frames, road_hw, rng, n_try=8, off_range=(1.0, 5.0))
    _midlane_cars(ctx, frames, rng, 2)


_ARCH_FN = {
    "urban_canyon": _arch_urban_canyon,
    "suburban_intersection": _arch_suburban_intersection,
    "forest_grove": _arch_forest_grove,
    "courtyard_complex": _arch_courtyard_complex,
    "highway_overpass": _arch_highway_overpass,
    "mixed_delivery": _arch_mixed_delivery,
}


# --------------------------------------------------------------------------
# solvability checks
# --------------------------------------------------------------------------
def bfs_solvable(occ, start, goal):
    """Exact replica of lane4_gate/prepare.py::_bfs_solvable (4-connected)."""
    G = occ.shape[0]
    sx, sy = int(round(float(start[0]))), int(round(float(start[1])))
    gx, gy = int(round(float(goal[0]))), int(round(float(goal[1])))
    if occ[sy, sx] > 0.5 or occ[gy, gx] > 0.5:
        return False
    q = [(sx, sy)]
    seen = {(sx, sy)}
    head = 0
    while head < len(q):
        x, y = q[head]
        head += 1
        if abs(x - gx) <= 1 and abs(y - gy) <= 1:
            return True
        for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            nx, ny = x + dx, y + dy
            if 1 <= nx < G - 1 and 1 <= ny < G - 1 and (nx, ny) not in seen \
                    and occ[ny, nx] < 0.5:
                seen.add((nx, ny))
                q.append((nx, ny))
    return False


def margin_solvable(sdf, start, goal, margin=MARGIN_CELLS):
    """8-connected BFS over cells with clearance >= margin cells."""
    G = sdf.shape[0]
    sx, sy = int(round(float(start[0]))), int(round(float(start[1])))
    gx, gy = int(round(float(goal[0]))), int(round(float(goal[1])))
    if sdf[sy, sx] < margin or sdf[gy, gx] < margin:
        return False
    q = [(sx, sy)]
    seen = {(sx, sy)}
    head = 0
    nb = ((1, 0), (-1, 0), (0, 1), (0, -1), (1, 1), (1, -1), (-1, 1), (-1, -1))
    while head < len(q):
        x, y = q[head]
        head += 1
        if abs(x - gx) <= 1 and abs(y - gy) <= 1:
            return True
        for dx, dy in nb:
            nx, ny = x + dx, y + dy
            if 1 <= nx < G - 1 and 1 <= ny < G - 1 and (nx, ny) not in seen \
                    and sdf[ny, nx] >= margin:
                seen.add((nx, ny))
                q.append((nx, ny))
    return False


# --------------------------------------------------------------------------
# layout -> scene
# --------------------------------------------------------------------------
def _rasterize(ctx):
    G = ctx.G
    occ = np.zeros((G, G), dtype=np.float32)
    hm = np.zeros((G, G), dtype=np.float32)
    for o in ctx.objs:
        if o["kind"] == "road":
            continue
        m = ctx.mask(o)
        top = float(o["center"][2] + 0.5 * o["size"][2])
        occ[m] = 1.0
        hm[m] = np.maximum(hm[m], top)
    return occ, hm


def _layout(arch, rng, G, allow_intruders=True):
    start, goal = _sample_endpoints(rng, G)
    poly = _route(start, goal, rng, G)
    corridor = _poly_mask(G, poly, CORRIDOR_HALF)
    pads = (_disc_mask(G, float(start[0]), float(start[1]), PAD_RADIUS) |
            _disc_mask(G, float(goal[0]), float(goal[1]), PAD_RADIUS))
    ctx = _Ctx(G, rng, corridor, pads)
    frames = _seg_frames(poly)
    road_hw = 2.75 + 2.05 * ctx.s
    _ARCH_FN[arch](ctx, frames, poly, rng, road_hw)
    occ, hm = _rasterize(ctx)
    sdf = compute_sdf(occ)
    free_frac = float(1.0 - occ.mean())
    if occ.mean() < 0.02 or occ.mean() > 0.45:
        return None
    if not bfs_solvable(occ, start, goal):
        return None
    if not margin_solvable(sdf, start, goal):
        return None
    return {
        "grid": int(G),
        "archetype": arch,
        "occ": occ,
        "sdf": sdf,
        "height_map": hm,
        "start": np.asarray(start, np.float32),
        "goal": np.asarray(goal, np.float32),
        "objects": ctx.objs,
        "polylines": [[[float(p[0]), float(p[1])] for p in poly]],
        "free_frac": free_frac,
        "n_objects": len(ctx.objs),
    }


def generate_scene(seed, grid=64, archetype=None):
    """Deterministically generate one solvable v2 city scene."""
    G = int(grid)
    if G not in (32, 64):
        raise ValueError("grid must be 32 or 64")
    seed = int(seed)
    rng0 = np.random.default_rng(seed)
    arch = archetype if archetype is not None else \
        ARCHETYPES[int(rng0.integers(0, len(ARCHETYPES)))]
    if arch not in _ARCH_FN:
        raise ValueError("unknown archetype %r" % (archetype,))
    for attempt in range(40):
        rng = np.random.default_rng((seed * 1000003 + attempt * 7919 +
                                     17 * G) % (2 ** 63 - 1))
        allow = attempt < 30
        scene = _layout(arch, rng, G, allow_intruders=allow)
        if scene is not None:
            scene["map_id"] = "v2_%s_%d" % (arch, seed)
            scene["seed"] = seed
            return scene
    raise RuntimeError("scene generation failed seed=%d grid=%d arch=%s"
                       % (seed, G, arch))


# --------------------------------------------------------------------------
# A* reference planner (preview traces; numpy + stdlib only)
# --------------------------------------------------------------------------
def _passable_grid(scene, clearance=1.0):
    sdf = scene["sdf"]
    G = sdf.shape[0]
    free = sdf >= clearance
    free[0, :] = free[-1, :] = False
    free[:, 0] = free[:, -1] = False
    return free


def astar_reference(scene, clearance=1.0):
    """8-connected A* + conservative string pulling on the occupancy grid.

    The returned polyline is densified to <= 0.24 cells, so the frozen judge's
    0.25-cell raycast samples only these exact points (n_sub == 1 per segment)
    and every point is verified to round into a free cell.
    """
    G = scene["sdf"].shape[0]
    occ = scene["occ"]
    free = _passable_grid(scene, clearance)
    s = scene["start"]
    g = scene["goal"]
    sx, sy = int(round(float(s[0]))), int(round(float(s[1])))
    gx, gy = int(round(float(g[0]))), int(round(float(g[1])))
    free[sy, sx] = True
    free[gy, gx] = True

    def h(x, y):
        dx, dy = abs(x - gx), abs(y - gy)
        return (dx + dy) + (math.sqrt(2.0) - 2.0) * min(dx, dy)

    openq = [(h(sx, sy), 0.0, sx, sy)]
    cost = {(sx, sy): 0.0}
    prev = {}
    found = False
    nb = ((1, 0, 1.0), (-1, 0, 1.0), (0, 1, 1.0), (0, -1, 1.0),
          (1, 1, math.sqrt(2.0)), (1, -1, math.sqrt(2.0)),
          (-1, 1, math.sqrt(2.0)), (-1, -1, math.sqrt(2.0)))
    while openq:
        _, gc, x, y = heapq.heappop(openq)
        if (x, y) == (gx, gy):
            found = True
            break
        if gc > cost.get((x, y), 1e18):
            continue
        for dx, dy, c in nb:
            nx, ny = x + dx, y + dy
            if not (1 <= nx < G - 1 and 1 <= ny < G - 1):
                continue
            if not free[ny, nx]:
                continue
            if dx and dy and not (free[y, nx] and free[ny, x]):
                continue  # no corner cutting
            ng = gc + c
            if ng < cost.get((nx, ny), 1e18):
                cost[(nx, ny)] = ng
                prev[(nx, ny)] = (x, y)
                heapq.heappush(openq, (ng + h(nx, ny), ng, nx, ny))
    if not found:
        raise RuntimeError("A* failed on %s" % scene.get("map_id", "?"))

    cells = [(gx, gy)]
    while cells[-1] != (sx, sy):
        cells.append(prev[cells[-1]])
    cells.reverse()
    raw = [(float(x), float(y)) for x, y in cells]
    raw[0] = (float(s[0]), float(s[1]))
    raw[-1] = (float(g[0]), float(g[1]))

    def cell_free(v):
        ix, iy = int(round(float(v[0]))), int(round(float(v[1])))
        return 0 <= ix < G and 0 <= iy < G and occ[iy, ix] < 0.5

    def los(a, b):
        L = math.hypot(b[0] - a[0], b[1] - a[1])
        n = max(1, int(math.ceil(L / 0.05)))
        for i in range(n + 1):
            t = i / n
            p = (a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t)
            if not cell_free(p):
                return False
        return True

    sh = [raw[0]]
    i = 0
    while i < len(raw) - 1:
        j = len(raw) - 1
        while j > i + 1 and not los(raw[i], raw[j]):
            j -= 1
        sh.append(raw[j])
        i = j

    def densify(anchors):
        dense = [anchors[0]]
        for a, b in zip(anchors[:-1], anchors[1:]):
            L = math.hypot(b[0] - a[0], b[1] - a[1])
            n = max(1, int(math.ceil(L / 0.24)))
            for k in range(1, n + 1):
                t = k / n
                dense.append((a[0] + (b[0] - a[0]) * t,
                              a[1] + (b[1] - a[1]) * t))
        return dense

    for anchors in (sh, raw):
        dense = densify(anchors)
        arr = np.asarray(dense, dtype=np.float32)
        if all(cell_free(p) for p in arr):
            return arr
    raise RuntimeError("reference path unsafe on %s" % scene.get("map_id", "?"))


def score_trajectory_grid(traj_xy, field, grid):
    """Grid-aware replica of lane4_gate/prepare.py::score_trajectory."""
    G = int(grid)
    pts = np.asarray(traj_xy, dtype=np.float32)
    if pts.ndim != 2 or pts.shape[1] < 2 or len(pts) < 2 or \
            not np.all(np.isfinite(pts)):
        return {"score": 1.75, "success": 0.0, "collision": 1.0,
                "gdist": 1.0, "excess": 1.0, "collision_step": 0}
    pts = pts[:, :2]
    occ, start, goal = field["occ"], field["start"], field["goal"]
    if np.linalg.norm(pts[0] - start) > 2.5:
        return {"score": 1.75, "success": 0.0, "collision": 1.0,
                "gdist": 1.0, "excess": 1.0, "collision_step": 0}
    hit, hit_step, path_len = False, None, 0.0
    for i in range(len(pts) - 1):
        seg = pts[i + 1] - pts[i]
        seg_len = float(np.linalg.norm(seg))
        path_len += seg_len
        n_sub = max(1, int(math.ceil(seg_len / 0.25)))
        for s in range(n_sub + 1):
            p = pts[i] + (s / n_sub) * seg
            ix, iy = int(round(float(p[0]))), int(round(float(p[1])))
            if ix < 0 or ix >= G or iy < 0 or iy >= G or occ[iy, ix] > 0.5:
                hit, hit_step = True, i
                break
        if hit:
            break
    straight = max(float(np.linalg.norm(goal - start)), 1.0)
    raw_gdist = float(np.linalg.norm(pts[-1] - goal))
    gdist = min(raw_gdist / straight, 1.0)
    success = 1.0 if (not hit and raw_gdist <= 2.0) else 0.0
    collision = 1.0 if hit else 0.0
    excess = min(max(path_len / straight - 1.0, 0.0), 4.0)
    score = (1.0 - success) + 0.50 * collision + 0.20 * gdist + 0.05 * excess
    return {"score": float(score), "success": success, "collision": collision,
            "gdist": gdist, "excess": excess, "collision_step": hit_step}


# --------------------------------------------------------------------------
# bank building
# --------------------------------------------------------------------------
def _bank_specs():
    specs = []
    for i in range(64):
        specs.append(("eval_bank_v2_64x64", 64, 20000 + i,
                      ARCHETYPES[i % len(ARCHETYPES)]))
    for i in range(32):
        specs.append(("eval_bank_v2_32x32", 32, 30000 + i,
                      ARCHETYPES[i % len(ARCHETYPES)]))
    return specs


def build_banks(out_dir, do_chmod=True):
    os.makedirs(out_dir, exist_ok=True)
    groups = {}
    for name, G, seed, arch in _bank_specs():
        groups.setdefault((name, G), []).append((seed, arch))
    report = {}
    for (name, G), items in sorted(groups.items()):
        t0 = time.perf_counter()
        occs, sdfs, hms, starts, goals, seeds, archs, ids = ([] for _ in range(8))
        scenes = []
        for seed, arch in items:
            sc = generate_scene(seed, grid=G, archetype=arch)
            occs.append(sc["occ"])
            sdfs.append(sc["sdf"])
            hms.append(sc["height_map"])
            starts.append(sc["start"])
            goals.append(sc["goal"])
            seeds.append(seed)
            archs.append(arch)
            ids.append(sc["map_id"])
            scenes.append({
                "map_id": sc["map_id"], "seed": seed, "archetype": arch,
                "grid": G, "start": sc["start"].tolist(),
                "goal": sc["goal"].tolist(), "n_objects": sc["n_objects"],
                "free_frac": round(float(sc["free_frac"]), 4),
                "objects": sc["objects"],
            })
        dt = time.perf_counter() - t0
        npz_path = os.path.join(out_dir, name + ".npz")
        np.savez_compressed(
            npz_path,
            occ=np.stack(occs).astype(np.float32),
            sdf=np.stack(sdfs).astype(np.float32),
            height_map=np.stack(hms).astype(np.float32),
            start=np.stack(starts).astype(np.float32),
            goal=np.stack(goals).astype(np.float32),
            seeds=np.asarray(seeds, dtype=np.int64),
            archetype=np.asarray(archs),
            map_id=np.asarray(ids),
        )
        scenes_path = os.path.join(out_dir, name + "_scenes.json")
        with open(scenes_path, "w") as f:
            json.dump({"grid": G, "n_maps": len(items), "maps": scenes}, f,
                      separators=(",", ":"))
        # verify the written bank before locking it
        with np.load(npz_path) as z:
            o = z["occ"]
            s = z["sdf"]
            st = z["start"]
            gl = z["goal"]
            n_ok = 0
            n_margin = 0
            for i in range(len(o)):
                if bfs_solvable(o[i], st[i], gl[i]):
                    n_ok += 1
                if margin_solvable(s[i], st[i], gl[i]):
                    n_margin += 1
            shapes_ok = (o.shape == (len(items), G, G) and
                         s.shape == (len(items), G, G) and
                         z["height_map"].shape == (len(items), G, G))
            finite_ok = bool(np.isfinite(s).all() and np.isfinite(o).all())
        if do_chmod:
            os.chmod(npz_path, 0o444)
            os.chmod(scenes_path, 0o444)
        report[name] = {
            "grid": G, "n_maps": len(items),
            "ms_per_map": round(dt * 1000.0 / len(items), 2),
            "solvable": n_ok, "margin_solvable": n_margin,
            "solvability_rate": round(n_ok / len(items), 4),
            "margin_rate": round(n_margin / len(items), 4),
            "shapes_ok": bool(shapes_ok), "finite_ok": finite_ok,
            "npz_bytes": os.path.getsize(npz_path),
            "npz": npz_path, "scenes": scenes_path,
        }
        print(json.dumps({"bank": name, **report[name]}), flush=True)
    return report


# --------------------------------------------------------------------------
# preview traces
# --------------------------------------------------------------------------
def write_preview_traces(out_dir, trace_mod_path, seeds=None):
    import importlib.util
    spec = importlib.util.spec_from_file_location("trace_dumper_mod",
                                                  trace_mod_path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    dump_trace = mod.dump_trace
    seeds = seeds or {a: 40000 + i for i, a in enumerate(ARCHETYPES)}
    made = []
    for arch in ARCHETYPES:
        seed = seeds[arch]
        sc = generate_scene(seed, grid=32, archetype=arch)
        pts = astar_reference(sc)
        m = score_trajectory_grid(pts, sc, 32)
        run_id = "v2_preview_" + arch
        map_id = sc["map_id"]
        path = dump_trace(
            out_dir, run_id=run_id, map_id=map_id, traj_name="astar_ref",
            points=pts, metrics={**m, "params": 0},
            meta={"split": "ood", "arena_size": [32, 32, 4],
                  "start": sc["start"].tolist(), "goal": sc["goal"].tolist(),
                  "family": arch, "archetype": arch, "seed": int(seed),
                  "grid": 32, "iteration": 0,
                  "objects": sc["objects"]},
            obstacles=None, field_grid=sc["sdf"])
        made.append({"run_id": run_id, "map_id": map_id, "path": path,
                     "score": m["score"], "success": m["success"],
                     "n_points": int(len(pts))})
        print(json.dumps(made[-1]), flush=True)
    return made


# --------------------------------------------------------------------------
# self test
# --------------------------------------------------------------------------
def _self_test(judge_dir=None):
    ok = True
    # 1. SDF bit-exactness vs a naive float32 reference
    occ = np.zeros((32, 32), np.float32)
    occ[10:14, 8:20] = 1.0
    occ[22:26, 4:9] = 1.0
    occ[6:9, 20:29] = 1.0
    ref = compute_sdf(occ)
    yy, xx = np.mgrid[0:32, 0:32].astype(np.float32)
    pts = np.stack([xx.ravel(), yy.ravel()], axis=1)
    obs = pts[occ.ravel() > 0.5]
    free = pts[occ.ravel() <= 0.5]
    d_out = np.sqrt(((pts[:, None, :] - obs[None, :, :]) ** 2).sum(-1)).min(1).reshape(32, 32)
    d_in = np.sqrt(((pts[:, None, :] - free[None, :, :]) ** 2).sum(-1)).min(1).reshape(32, 32)
    ref2 = np.where(occ > 0.5, -d_in, d_out).astype(np.float32)
    same = np.array_equal(ref, ref2)
    print("sdf_bit_exact_vs_naive=%s" % same)
    ok &= bool(same)
    # 2. all archetypes, both grids
    t0 = time.perf_counter()
    n = 0
    for G in (32, 64):
        for arch in ARCHETYPES:
            for seed in (1234, 4321):
                sc = generate_scene(seed, grid=G, archetype=arch)
                assert sc["occ"].shape == (G, G)
                assert sc["sdf"].dtype == np.float32
                assert sc["height_map"].max() >= 4.0
                assert bfs_solvable(sc["occ"], sc["start"], sc["goal"])
                assert margin_solvable(sc["sdf"], sc["start"], sc["goal"])
                sx = int(round(float(sc["start"][0])))
                sy = int(round(float(sc["start"][1])))
                assert abs(float(sc["sdf"][sy, sx])) >= 2.4
                kinds = {o["kind"] for o in sc["objects"]}
                assert kinds <= {"building", "tree", "road", "car"}
                n += 1
    dt = time.perf_counter() - t0
    print("scenes_ok=%d ms_per_map=%.1f" % (n, dt * 1000.0 / n))
    # 3. A* reference + score replica
    sc = generate_scene(40000, grid=32, archetype="urban_canyon")
    pts = astar_reference(sc)
    m = score_trajectory_grid(pts, sc, 32)
    print("astar_preview score=%.4f success=%.0f n_pts=%d" %
          (m["score"], m["success"], len(pts)))
    assert m["success"] == 1.0 and m["collision"] == 0.0
    # 4. cross-check against the frozen judge (optional, read-only import)
    if judge_dir:
        import importlib.util
        spec = importlib.util.spec_from_file_location(
            "frozen_prepare", os.path.join(judge_dir, "prepare.py"))
        pm = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(pm)
        f = pm.generate_ood_field(10000)
        mine = compute_sdf(f["occ"])
        bit = np.array_equal(mine, f["sdf"])
        print("judge_sdf_bit_exact=%s max_abs=%.3g" %
              (bit, float(np.abs(mine - f["sdf"]).max())))
        ok &= bool(bit)
        m2 = pm.score_trajectory(pts, {"occ": sc["occ"], "start": sc["start"],
                                       "goal": sc["goal"]})
        d = abs(m2["score"] - m["score"])
        print("judge_score_match=%s delta=%.3g" % (d < 1e-6, d))
        ok &= bool(d < 1e-6)
    print("SELFTEST", "PASS" if ok else "FAIL")
    return ok


# --------------------------------------------------------------------------
# CLI
# --------------------------------------------------------------------------
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build-bank", action="store_true")
    ap.add_argument("--preview-traces", metavar="OUT_DIR")
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--judge-dir", default="")
    ap.add_argument("--trace-mod", default="")
    ap.add_argument("--out-dir",
                    default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "Banks"))
    ap.add_argument("--no-chmod", action="store_true")
    args = ap.parse_args()
    if args.self_test:
        _self_test(args.judge_dir or None)
        return
    if args.build_bank:
        build_banks(args.out_dir, do_chmod=not args.no_chmod)
        return
    if args.preview_traces:
        tm = args.trace_mod or os.environ.get("BANDO_TRACE_MOD", "")
        write_preview_traces(args.preview_traces, tm)
        return
    ap.print_help()


if __name__ == "__main__":
    main()
