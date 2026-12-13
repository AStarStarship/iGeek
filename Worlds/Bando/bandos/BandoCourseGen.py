"""BandoCourseGen — typed, verified gate test courses over BANDO scenes.

BandoSceneGen builds verified obstacle scenes (bando_chimney / bando_mixed)
but ships no course: the cockpit frontend then synthesises ten uniform
translucent waypoint rings on equal arc fractions of the A* ground reference.
This module upgrades that into a scored autopilot test course:

  * Course path shaping: presets "standard" and "precision" replace the
    straight A* spine with a clearance-verified serpentine (seeded Gaussian
    lateral excursions, smooth ends), so the course carries real yaw and
    lateral demand instead of degenerating into a straight-line gate ladder
    on open corridors. "cruise" keeps the spine as the gentle baseline.
    The shaped polyline stays scene["ground_reference"], which is exactly
    what the cockpit frontend (NormalizeCourse) flies.
  * Typed gates on the (possibly shaped) spine:
    entry (wide, forgiving), cruise (standard aperture), precision (narrow),
    altitude (centre offset in z, still containing the flight line), hazard
    (placed at the tightest clearance squeeze against static geometry, gap
    measured), finish (goal approach). Presets vary count, aperture and mix.
  * Real OBB frame colliders (same 4-beam contract as GateSchema: two posts
    at +/-half_w along the gate right axis, two beams at +/-half_h vertically,
    thickness 0.15 m) are appended to scene["colliders"], so gate posts are
    physical hazards for quad_physics collision and clearance telemetry.
    GateSchema itself imports RayCast (torch); this lane is numpy-only, so
    the frame geometry is inlined here with identical dimensions and the
    RayCast material code (gate_frame = 1) recorded for cross-lane parity.
  * Every gate is verified BEFORE shipping: aperture contains the spine point
    with slack, frame posts clear of all non-gate colliders, a 5x5 sample of
    the aperture plane is flyable, gates are >= 2.5 m apart and >= 1.0 m from
    start/goal. build() raises on violation — a broken course never ships.
  * scene["gates"] entries are directly consumable by the cockpit frontend
    (NormalizeGate: id/center/yaw/width/height/visual_only + frame_primitives
    for exact rendering) and by the headless BandoCourseEval scorer.

Deterministic: everything derives from scene["seed"], the preset name and
fixed schedule constants. No torch, no network. Scene mutation is limited
to the additive keys "gates", "course" and the appended gate colliders,
plus replacing "ground_reference" with the shaped course path when the
preset shapes one.
"""
import argparse
import math
import os
import sys
import zlib

import numpy as np

COURSE_SCHEMA = "igeek.bando.course.v1"
GENERATOR = "BandoCourseGen v2 (path shaping)"

# --- shared with the frontend GateProgress contract (BandoHitl.js) ---------
SIGN_BAND_M = 0.05        # crossing sign tolerance
CLEAN_MARGIN_M = 0.08     # inside-aperture clean-pass margin
FRAME_MARGIN_M = 0.22     # frame-contact band beyond the aperture
# --- geometry / verification constants --------------------------------------
POST_T = 0.15             # frame beam thickness (m), GateSchema contract
GATE_FRAME_MATERIAL = 1   # RayCast.MATERIAL["gate_frame"], parity only
ARENA_LO, ARENA_HI = 0.25, 63.75
POST_CLEAR_M = 0.30       # min post-centre distance to non-gate colliders
APERTURE_SAMPLE_CLEAR_M = 0.10
PATH_POINT_CLEAR_M = 0.32  # drone radius 0.22 + 0.10 slack
MIN_GATE_SPACING_M = 2.5
END_EXCLUSION_M = 1.0
APERTURE_SLACK_M = 0.15   # spine point must sit this far inside the aperture

# --- preset schedules: (type, arc fraction or None=auto, width, height,
#     dz, dyaw_deg).  Yaw jitter is seeded within verification slack. -------
PRESETS = {
    "cruise": [
        ("entry",     0.07,  3.4, 2.6,  0.0, 0.0),
        ("cruise",    0.24,  3.2, 2.6,  0.0, 0.0),
        ("cruise",    0.42,  3.2, 2.6,  0.0, 0.0),
        ("cruise",    0.60,  3.2, 2.6,  0.0, 0.0),
        ("cruise",    0.78,  3.2, 2.6,  0.0, 0.0),
        ("finish",    0.96,  3.4, 2.6,  0.0, 0.0),
    ],
    "standard": [
        ("entry",     0.06,  3.4, 2.6,  0.0,  0.0),
        ("cruise",    0.20,  2.8, 2.4,  0.0,  0.0),
        ("precision", 0.34,  2.0, 2.2,  0.0,  0.0),
        ("hazard",    None,  2.4, 2.4,  0.0,  0.0),
        ("cruise",    0.58,  2.8, 2.4,  0.0,  0.0),
        ("altitude",  0.72,  2.4, 2.4,  0.5,  0.0),
        ("precision", 0.84,  2.0, 2.2,  0.0,  0.0),
        ("finish",    0.965, 3.2, 2.6,  0.0,  0.0),
    ],
    "precision": [
        ("entry",     0.05,  3.2, 2.6,  0.0,  0.0),
        ("precision", 0.16,  1.8, 2.2,  0.0,  0.0),
        ("cruise",    0.27,  2.6, 2.4,  0.0,  0.0),
        ("altitude",  0.36,  2.2, 2.2, -0.4,  0.0),
        ("precision", 0.46,  1.8, 2.2,  0.0,  0.0),
        ("hazard",    None,  2.2, 2.2,  0.0,  0.0),
        ("cruise",    0.60,  2.6, 2.4,  0.0,  0.0),
        ("precision", 0.71,  1.8, 2.2,  0.0,  0.0),
        ("altitude",  0.82,  2.2, 2.2,  0.5,  0.0),
        ("finish",    0.96,  3.0, 2.6,  0.0,  0.0),
    ],
}
JITTER_TYPES = ("entry", "cruise", "finish")   # seeded +-3 deg yaw jitter
YAW_JITTER_DEG = 3.0

# --- course path shaping: preset -> (lateral amplitude m, n via points,
#     bump sigma m).  Amplitude 0 keeps the straight A* spine baseline. -----
PATH_SHAPES = {
    "cruise":    (0.0, 0, 4.0),
    "standard":  (3.2, 4, 4.0),
    "precision": (5.2, 6, 3.0),
}
VIA_FRAC_LO, VIA_FRAC_HI = 0.15, 0.85   # via band; ends stay on the spine
END_TAPER_FRAC = 0.08                   # smooth offset taper near the ends


# --------------------------------------------------------------------------
# analytic distances (same formulas as quad_physics.CollisionWorld /
# DroneWorldSim._collider_distance), vectorised over sample points.
# --------------------------------------------------------------------------
def _collider_arrays(colliders):
    out = []
    for c in colliders:
        if c.get("type") == "box":
            a = float(c.get("yaw", 0.0))
            out.append(("box", np.asarray(c["center"], float),
                        np.asarray(c["half"], float),
                        math.cos(a), math.sin(a),
                        c.get("model_id"), c.get("kind")))
        else:
            out.append(("cyl", np.asarray(c["center"], float),
                        float(c["radius"]), float(c["height"]),
                        c.get("model_id"), c.get("kind")))
    return out


def _min_distances(points, colliders):
    """Min distance from each point (M,3) to any collider; returns (d, idx)."""
    pts = np.asarray(points, dtype=np.float64)
    best = np.full(len(pts), np.inf)
    arg = np.full(len(pts), -1, dtype=np.int64)
    for i, entry in enumerate(colliders):
        d = pts - entry[1]
        if entry[0] == "box":
            _, _, half, cs, sn, _, _ = entry
            lx = cs * d[:, 0] + sn * d[:, 1]
            ly = -sn * d[:, 0] + cs * d[:, 1]
            q = np.abs(np.stack([lx, ly, d[:, 2]], axis=1)) - half
            outside = np.linalg.norm(np.maximum(q, 0.0), axis=1)
            inside = np.minimum(np.max(q, axis=1), 0.0)
            dist = outside + inside
        else:
            _, _, r, h, _, _ = entry
            dr = np.hypot(d[:, 0], d[:, 1]) - r
            dz = np.abs(d[:, 2]) - 0.5 * h
            dist = (np.hypot(np.maximum(dr, 0.0), np.maximum(dz, 0.0))
                    + np.minimum(np.maximum(dr, dz), 0.0))
        upd = dist < best
        best = np.where(upd, dist, best)
        arg = np.where(upd, i, arg)
    return best, arg


def _collider_label(entry):
    # box entries carry (tag, center, half, cs, sn, model_id, kind);
    # cylinder entries (tag, center, r, h, model_id, kind) — label the last two.
    return {"model_id": entry[-2], "kind": entry[-1]}


# --------------------------------------------------------------------------
# spine utilities
# --------------------------------------------------------------------------
def _spine_frame(P):
    """Arc length + smoothed heading per spine point (central window +-3)."""
    P = np.asarray(P, dtype=np.float64)[:, :2]
    seg = np.linalg.norm(np.diff(P, axis=0), axis=1)
    cum = np.concatenate([[0.0], np.cumsum(seg)])
    n = len(P)
    heading = np.zeros(n)
    k = 3
    for i in range(n):
        a = P[max(0, i - k)]
        b = P[min(n - 1, i + k)]
        v = b - a
        if np.linalg.norm(v) < 1e-9:
            v = P[min(n - 1, i + 1)] - P[max(0, i - 1)]
        heading[i] = math.atan2(v[1], v[0])
    return cum, heading


def _point_at(cum, P, s):
    i = int(np.searchsorted(cum, s, side="right") - 1)
    i = min(max(i, 0), len(cum) - 2)
    t = (s - cum[i]) / max(cum[i + 1] - cum[i], 1e-9)
    return P[i] + (P[i + 1] - P[i]) * t, i


# --------------------------------------------------------------------------
# gate construction
# --------------------------------------------------------------------------
def _frame_primitives(center, yaw, half_w, half_h, color="#315d68"):
    """4 render boxes (full extents) matching the physical frame colliders."""
    u = np.array([-math.sin(yaw), math.cos(yaw), 0.0])
    prims = []
    for sgn in (-1.0, 1.0):
        c = np.asarray(center, float) + sgn * half_w * u
        prims.append({"primitive": "box", "center": [float(v) for v in c],
                      "dims": {"x": POST_T, "y": POST_T, "z": 2.0 * half_h},
                      "yaw": float(yaw), "color": color, "role": "post"})
    for sgn in (-1.0, 1.0):
        c = np.asarray(center, float) + np.array([0.0, 0.0, sgn * half_h])
        prims.append({"primitive": "box", "center": [float(v) for v in c],
                      "dims": {"x": POST_T, "y": 2.0 * half_w, "z": POST_T},
                      "yaw": float(yaw), "color": color, "role": "beam"})
    return prims


def _frame_colliders(center, yaw, half_w, half_h, gate_id):
    """4 OBB beams, GateSchema-identical dimensions (posts +/-w along u,
    beams +/-h vertically, thickness POST_T)."""
    c = np.asarray(center, float)
    u = np.array([-math.sin(yaw), math.cos(yaw), 0.0])
    cols = []
    for sgn, part in ((-1.0, "post_left"), (1.0, "post_right")):
        pc = c + sgn * half_w * u
        cols.append({"type": "box", "kind": "gate",
                     "center": [float(v) for v in pc],
                     "half": [POST_T * 0.5, POST_T * 0.5, half_h],
                     "yaw": float(yaw), "z0": float(pc[2] - half_h),
                     "z1": float(pc[2] + half_h),
                     "material_id": GATE_FRAME_MATERIAL,
                     "role": "gate_frame", "part": part, "gate_id": gate_id})
    for sgn, part in ((-1.0, "beam_bottom"), (1.0, "beam_top")):
        bc = c + np.array([0.0, 0.0, sgn * half_h])
        cols.append({"type": "box", "kind": "gate",
                     "center": [float(v) for v in bc],
                     "half": [POST_T * 0.5, half_w, POST_T * 0.5],
                     "yaw": float(yaw), "z0": float(bc[2] - POST_T * 0.5),
                     "z1": float(bc[2] + POST_T * 0.5),
                     "material_id": GATE_FRAME_MATERIAL,
                     "role": "gate_frame", "part": part, "gate_id": gate_id})
    return cols


def _post_centers(center, yaw, half_w):
    c = np.asarray(center, float)
    u = np.array([-math.sin(yaw), math.cos(yaw), 0.0])
    return [c + half_w * u, c - half_w * u]


def _aperture_samples(center, yaw, half_w, half_h, n=5, inset=0.15):
    c = np.asarray(center, float)
    u = np.array([-math.sin(yaw), math.cos(yaw), 0.0])
    lat = np.linspace(-(half_w - inset), half_w - inset, n)
    ver = np.linspace(-(half_h - inset), half_h - inset, n)
    pts = [c + la * u + np.array([0.0, 0.0, ve]) for la in lat for ve in ver]
    return np.asarray(pts)


# --------------------------------------------------------------------------
# course path shaping
# --------------------------------------------------------------------------
def _smoothstep(t):
    t = min(1.0, max(0.0, t))
    return t * t * (3.0 - 2.0 * t)


def _serpentine(P, z, amp, n_via, sigma, rng, static):
    """Seeded lateral Gaussian-bump excursions over the A* spine.

    Returns (Q, info): Q is an (M,2) float32 path resampled at ~0.25 m, or
    (None, info) when the candidate violates the arena bounds or the path
    clearance floor (caller retries with reduced amplitude).  Endpoints stay
    on the original spine (smooth taper), so start/goal semantics hold.
    """
    P = np.asarray(P, dtype=np.float64)[:, :2]
    cum, heading = _spine_frame(P)
    total = float(cum[-1])
    s_grid = np.arange(0.0, total, 0.25)
    if total - s_grid[-1] > 0.01:
        s_grid = np.append(s_grid, total)
    base = np.asarray([_point_at(cum, P, s)[0] for s in s_grid])
    hdg = np.interp(s_grid, cum, np.unwrap(heading))
    nrm = np.stack([-np.sin(hdg), np.cos(hdg)], axis=1)
    fracs = np.linspace(VIA_FRAC_LO, VIA_FRAC_HI, n_via)
    offs = (amp * np.array([(-1.0) ** i for i in range(n_via)], dtype=float)
            * rng.uniform(0.85, 1.0, n_via))
    u = s_grid / total
    lat = np.zeros_like(u)
    for f, o in zip(fracs, offs):
        lat += o * np.exp(-0.5 * ((u - f) * total / sigma) ** 2)
    taper = np.array([_smoothstep(min(v, 1.0 - v) / END_TAPER_FRAC) for v in u])
    Q = base + nrm * (lat * taper)[:, None]
    if np.any(Q < ARENA_LO + 0.5) or np.any(Q > ARENA_HI - 0.5):
        return None, {"reason": "arena bounds"}
    d = np.inf
    if len(static):
        pts3 = np.column_stack([Q, np.full(len(Q), z)])
        d, _ = _min_distances(pts3, static)
        if float(d.min()) < PATH_POINT_CLEAR_M:
            return None, {"reason": "clearance %.2f" % float(d.min())}
    dmin = float(d.min()) if len(static) else float("inf")
    info = {"min_clear_m": round(dmin, 3) if np.isfinite(dmin) else None}
    return Q.astype(np.float32), info


# --------------------------------------------------------------------------
# main builder
# --------------------------------------------------------------------------
def build(scene, preset="standard"):
    """Augment a BandoSceneGen scene with a typed, verified gate course.

    Mutates scene in place: appends gate frame colliders, sets scene["gates"]
    (frontend dicts) and scene["course"] (manifest).  Returns the manifest.
    Raises ValueError on unknown preset and RuntimeError when a candidate
    gate cannot be verified (never ships an unverified course).
    """
    if preset not in PRESETS:
        raise ValueError("unknown course preset %r; available: %s"
                         % (preset, ", ".join(sorted(PRESETS))))
    P = np.asarray(scene["ground_reference"], dtype=np.float64)[:, :2]
    if len(P) < 8:
        raise RuntimeError("spine too short to place a course")
    z = float(scene["flight_z"])
    drone_r = float(scene.get("drone_radius", 0.22))
    seed = int(scene["seed"])
    rng = np.random.default_rng(seed * 7919 + zlib.crc32(preset.encode("utf-8")))

    cum, heading = _spine_frame(P)
    total = float(cum[-1])

    # static colliders only (no gate colliders exist yet)
    static = _collider_arrays(scene["colliders"])

    # course path shaping: replace the straight A* spine with a clearance-
    # verified serpentine so the course carries real yaw/lateral demand (a
    # straight corridor would degenerate into a trivial gate ladder).
    amp, n_via, sigma = PATH_SHAPES[preset]
    path_info = {"mode": "spine", "amp_m": 0.0, "n_via": 0}
    if amp > 0.0 and total > 24.0:
        a = amp
        for _attempt in range(5):
            Q, info = _serpentine(P, z, a, n_via, sigma, rng, static)
            if Q is not None:
                P = np.asarray(Q, dtype=np.float64)
                cum, heading = _spine_frame(P)
                total = float(cum[-1])
                hd = np.degrees(np.unwrap(heading))
                path_info = {"mode": "serpentine", "amp_m": round(a, 2),
                             "n_via": n_via, "sigma_m": sigma,
                             "n_points": len(P),
                             "yaw_excursion_deg": round(
                                 float(np.max(np.abs(np.diff(hd)))), 2),
                             "heading_range_deg": round(
                                 float(hd.max() - hd.min()), 2),
                             **info}
                scene["ground_reference"] = P.astype(np.float32)
                break
            a *= 0.7
        else:
            path_info = {"mode": "spine", "amp_m": 0.0, "n_via": 0,
                         "note": "serpentine infeasible, spine fallback"}

    # tightest-clearance path point for the hazard gate
    path_pts = np.column_stack([P, np.full(len(P), z)])
    path_clear, path_arg = _min_distances(path_pts, static)

    schedule = PRESETS[preset]
    placed = []   # accepted gates
    dropped = []

    def accepted_s():
        return [g["s_m"] for g in placed]

    def _finalize(gtype, s, width, height, dz, dyaw):
        xy, idx = _point_at(cum, P, s)
        yaw = heading[idx] + math.radians(dyaw)
        if gtype in JITTER_TYPES:
            yaw += math.radians(float(rng.uniform(-YAW_JITTER_DEG,
                                                  YAW_JITTER_DEG)))
        center = np.array([xy[0], xy[1], z + dz])
        half_w, half_h = width * 0.5, height * 0.5

        # 1) aperture contains the spine point with slack
        u = np.array([-math.sin(yaw), math.cos(yaw), 0.0])
        d = np.array([center[0] - xy[0], center[1] - xy[1], center[2] - z])
        lateral = abs(float(d[0] * u[0] + d[1] * u[1]))
        vertical = abs(d[2])
        if lateral > half_w - APERTURE_SLACK_M or \
                vertical > half_h - APERTURE_SLACK_M:
            dropped.append({"type": gtype, "s_m": round(s, 2),
                            "reason": "aperture slack"})
            return None

        # 2) posts inside arena and clear of static geometry
        posts = _post_centers(center, yaw, half_w)
        for pc in posts:
            if not (ARENA_LO <= pc[0] <= ARENA_HI and ARENA_LO <= pc[1] <= ARENA_HI):
                dropped.append({"type": gtype, "s_m": round(s, 2),
                                "reason": "post out of arena"})
                return None
        if len(static):
            p_clear, _ = _min_distances(np.asarray(posts), static)
            if float(p_clear.min()) < POST_CLEAR_M:
                dropped.append({"type": gtype, "s_m": round(s, 2),
                                "reason": "post clearance %.2f" % float(p_clear.min())})
                return None

        # 3) aperture plane flyable (5x5 samples clear of static geometry)
        if len(static):
            samp = _aperture_samples(center, yaw, half_w, half_h)
            s_clear, _ = _min_distances(samp, static)
            if float(s_clear.min()) < APERTURE_SAMPLE_CLEAR_M:
                dropped.append({"type": gtype, "s_m": round(s, 2),
                                "reason": "aperture blocked %.2f" % float(s_clear.min())})
                return None

        # 4) spine point clearance at the gate
        if path_clear[idx] < max(PATH_POINT_CLEAR_M, drone_r + 0.10):
            dropped.append({"type": gtype, "s_m": round(s, 2),
                            "reason": "spine clearance %.2f" % float(path_clear[idx])})
            return None

        gate = {
            "type": gtype, "s_m": round(s, 2),
            "center": [round(float(v), 3) for v in center],
            "yaw": round(float(yaw), 5), "width": round(width, 3),
            "height": round(height, 3), "z_offset_m": round(float(dz), 3),
            "yaw_offset_deg": round(float(dyaw), 2),
            "half_w": half_w, "half_h": half_h,
            "path_clear_m": round(float(path_clear[idx]), 3),
        }
        if gtype == "hazard":
            entry = static[path_arg[idx]]
            gate["hazard_gap_m"] = round(float(path_clear[idx]), 3)
            gate["hazard"] = _collider_label(entry)
        placed.append(gate)
        return gate

    def try_place(gtype, frac, width, height, dz, dyaw):
        if frac is None:
            s_force = float(cum[int(np.argmin(path_clear))])
        else:
            s_force = float(frac) * total
        # deterministic nudges if spacing/end rules fail
        for s in (s_force, s_force + 0.75, s_force - 0.75,
                  s_force + 1.5, s_force - 1.5, s_force + 2.25, s_force - 2.25):
            if s < END_EXCLUSION_M or s > total - END_EXCLUSION_M:
                continue
            if any(abs(s - s2) < MIN_GATE_SPACING_M for s2 in accepted_s()):
                continue
            return _finalize(gtype, s, width, height, dz, dyaw)
        dropped.append({"type": gtype, "s_m": round(s_force, 2),
                        "reason": "spacing/end exclusion"})
        return None

    for gtype, frac, width, height, dz, dyaw in schedule:
        try_place(gtype, frac, width, height, dz, dyaw)

    if len(placed) < 4:
        raise RuntimeError("preset %r verified only %d gates on seed %d"
                           % (preset, len(placed), seed))
    placed.sort(key=lambda g: g["s_m"])

    # emit frontend dicts + physical colliders + manifest
    gates_out, colliders_out = [], []
    for i, g in enumerate(placed):
        center, yaw = np.asarray(g["center"]), g["yaw"]
        half_w, half_h = g["half_w"], g["half_h"]
        colliders_out.extend(_frame_colliders(center, yaw, half_w, half_h, i))
        gates_out.append({
            "gate_id": i, "id": "Gate%d" % (i + 1), "type": g["type"],
            "center": [round(float(v), 3) for v in center],
            "yaw": round(float(yaw), 5),
            "yaw_deg": round(math.degrees(yaw), 2),
            "width": g["width"], "height": g["height"],
            "aperture_w": g["width"], "aperture_h": g["height"],
            "visual_only": False,
            "frame_primitives": _frame_primitives(center, yaw, half_w, half_h),
            "s_m": g["s_m"], "z_offset_m": g["z_offset_m"],
            "yaw_offset_deg": g["yaw_offset_deg"],
            "path_clear_m": g["path_clear_m"],
            **({"hazard_gap_m": g["hazard_gap_m"], "hazard": g["hazard"]}
               if g["type"] == "hazard" else {}),
        })

    scene["colliders"] = list(scene["colliders"]) + colliders_out
    scene["n_colliders"] = len(scene["colliders"])
    scene["gates"] = gates_out
    manifest = {
        "schema": COURSE_SCHEMA,
        "course_id": "bando_course_%s_%d" % (
            "chimney" if scene.get("archetype") == "bando_chimney" else "mixed",
            seed),
        "preset": preset, "generator": GENERATOR,
        "seed": seed, "archetype": scene.get("archetype"),
        "map_id": scene.get("map_id"),
        "spine": ("course serpentine (shaped ground_reference, A* base)"
                  if path_info["mode"] == "serpentine"
                  else "ground_reference (verified A*, MARGIN_CELLS=2)"),
        "path": path_info,
        "path_len_m": round(total, 2), "flight_z": z,
        "n_gates": len(gates_out), "n_dropped": len(dropped),
        "dropped": dropped,
        "drone_radius_m": drone_r, "post_thickness_m": POST_T,
        "scoring": {"sign_band_m": SIGN_BAND_M,
                    "clean_margin_m": CLEAN_MARGIN_M,
                    "frame_margin_m": FRAME_MARGIN_M,
                    "order": "sequential"},
        "completion": "all gates clean-passed in order",
        "gate_types": {t: sum(1 for g in gates_out if g["type"] == t)
                       for t in sorted({g["type"] for g in gates_out})},
        "extensions": ["chimney bore dive segment (needs vertical-ring "
                       "scoring; frontend GateProgress is XY-plane only)"],
    }
    scene["course"] = manifest
    return manifest


def validate_scene(scene):
    """Re-verify a built scene's course without rebuilding. Returns a report
    dict; raises RuntimeError on violation."""
    gates = scene.get("gates") or []
    if not gates:
        raise RuntimeError("scene has no gates")
    static = _collider_arrays([c for c in scene["colliders"]
                               if c.get("kind") != "gate"])
    problems = []
    course = scene.get("course") or {}
    if (course.get("path") or {}).get("mode") == "serpentine":
        Pv = np.asarray(scene["ground_reference"], dtype=np.float64)[:, :2]
        pts = np.column_stack([Pv, np.full(len(Pv), float(scene["flight_z"]))])
        dv, _ = _min_distances(pts, static)
        if len(static) and float(dv.min()) < PATH_POINT_CLEAR_M:
            problems.append("course path clearance %.2f" % float(dv.min()))
    prev_s = -1e9
    for g in gates:
        center = np.asarray(g["center"], float)
        yaw = float(g["yaw"])
        half_w = float(g["width"]) * 0.5
        half_h = float(g["height"]) * 0.5
        if not (ARENA_LO <= center[0] <= ARENA_HI and ARENA_LO <= center[1] <= ARENA_HI):
            problems.append("gate %d centre out of arena" % g["gate_id"])
        posts = _post_centers(center, yaw, half_w)
        if len(static):
            p_clear, _ = _min_distances(np.asarray(posts), static)
            if float(p_clear.min()) < POST_CLEAR_M:
                problems.append("gate %d post clearance %.2f"
                                % (g["gate_id"], float(p_clear.min())))
            samp = _aperture_samples(center, yaw, half_w, half_h)
            s_clear, _ = _min_distances(samp, static)
            if float(s_clear.min()) < APERTURE_SAMPLE_CLEAR_M:
                problems.append("gate %d aperture blocked %.2f"
                                % (g["gate_id"], float(s_clear.min())))
        if g["s_m"] - prev_s < MIN_GATE_SPACING_M - 1e-6:
            problems.append("gate %d spacing" % g["gate_id"])
        prev_s = g["s_m"]
    report = {"course_id": (scene.get("course") or {}).get("course_id"),
              "n_gates": len(gates), "problems": problems,
              "n_static_colliders": len(static),
              "n_gate_colliders": sum(1 for c in scene["colliders"]
                                      if c.get("kind") == "gate")}
    if problems:
        raise RuntimeError("course verification failed: %s" % "; ".join(problems))
    return report


def _main():
    ap = argparse.ArgumentParser(description="build+verify BandoWorld courses")
    ap.add_argument("--seeds", default="91001,91002,91003,91004")
    ap.add_argument("--archetypes", default="bando_chimney,bando_mixed")
    ap.add_argument("--presets", default="cruise,standard,precision")
    args = ap.parse_args()
    here = os.path.dirname(os.path.abspath(__file__))
    parent = os.path.dirname(here)
    for p in (parent, here):
        if p not in sys.path:
            sys.path.insert(0, p)
    import BandoSceneGen as bsg
    seeds = [int(s) for s in args.seeds.split(",") if s.strip()]
    archs = [a.strip() for a in args.archetypes.split(",") if a.strip()]
    presets = [p.strip() for p in args.presets.split(",") if p.strip()]
    rows = []
    for seed in seeds:
        for arch in archs:
            for preset in presets:
                try:
                    scene = bsg.generate_scene(seed, archetype=arch)
                    man = build(scene, preset=preset)
                    rep = validate_scene(scene)
                    rows.append((seed, arch, preset, man["n_gates"],
                                 man["n_dropped"], rep["n_gate_colliders"],
                                 "OK"))
                except Exception as exc:
                    rows.append((seed, arch, preset, "-", "-", "-",
                                 "FAIL %s" % exc))
    print("%-7s %-15s %-10s %5s %7s %8s  %s" %
          ("seed", "archetype", "preset", "gates", "dropped", "frameCol", "status"))
    for r in rows:
        print("%-7s %-15s %-10s %5s %7s %8s  %s" % r)
    fails = sum(1 for r in rows if r[-1] != "OK")
    print("BUILD BATTERY: %d/%d OK" % (len(rows) - fails, len(rows)))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(_main())
