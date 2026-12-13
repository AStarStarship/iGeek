"""RayCast: unified batched analytic ray-primitive intersector for DroneWorld.

One shared kernel for every depth-sensing device:
  * LiDAR  -> Euclidean range along arbitrary ray fans (rings / point clouds).
  * Depth  -> pinhole projection along the camera optical Z-axis; the Z-buffer
              value is t * (d . e_z_cam), i.e. depth, NOT Euclidean range.
              (Camera code derives the optical-axis depth from the Euclidean t
              this module returns; see Sensors.py.)

Primitives (world frame, metres):
  * OBB box rotated only about Z (the collider schema's `yaw`).
  * vertical cylinder (z0..z1), sphere, plane.

Every primitive carries a `material_id` (semantic class) so a hit reports what
it struck -- gates, buildings, trees, ground -- for the policy's channels.

Tensorized in PyTorch: identical numerics on CPU (p720-2 unit tests) and CUDA
(astar-rtx 5070 Ti dataset generation).
"""
import math

import torch

# Stable semantic class ids. `void` means the ray escaped to max range.
MATERIAL = {
    "void": 0,
    "gate_frame": 1,
    "building": 2,
    "tree": 3,
    "hazard": 4,
    "ground": 5,
}
MATERIAL_NAME = {v: k for k, v in MATERIAL.items()}

# kind -> material id for existing scene colliders that carry no explicit id.
_KIND_MATERIAL = {
    "tree": MATERIAL["tree"],
    "hazard": MATERIAL["hazard"],
    "building": MATERIAL["building"],
    "car": MATERIAL["building"],
}


def _default_material(p):
    if "material_id" in p and p["material_id"] is not None:
        return int(p["material_id"])
    return _KIND_MATERIAL.get(p.get("kind"), MATERIAL["building"])


class PrimitiveSet:
    """Parsed, tensorized world primitives + batched `cast`."""

    def __init__(self, colliders, device="cpu", ground=0.0, ground_material=None):
        self.device = torch.device(device)
        self.ground = float(ground)
        self.ground_material = (MATERIAL["ground"] if ground_material is None
                                else int(ground_material))

        boxes = []      # center(M,3), half(M,3), cos, sin, material
        cylinders = []  # center(M,2), radius, z0, z1, material
        spheres = []    # center(M,3), radius, material
        planes = []     # center(M,3), normal(M,3), material
        for p in colliders:
            t = p.get("type", p.get("kind"))
            mat = _default_material(p)
            if t == "box":
                c = p["center"]; h = p["half"]
                yaw = float(p.get("yaw", 0.0))
                boxes.append((c[0], c[1], c[2], h[0], h[1], h[2],
                              math.cos(yaw), math.sin(yaw), mat))
            elif t == "cylinder":
                c = p["center"]
                cylinders.append((c[0], c[1], float(p["radius"]),
                                  float(p["z0"]), float(p["z1"]), mat))
            elif t == "sphere":
                c = p["center"]
                spheres.append((c[0], c[1], c[2], float(p["radius"]), mat))
            elif t == "plane":
                c = p["center"]; n = p["normal"]
                planes.append((c[0], c[1], c[2], n[0], n[1], n[2], mat))

        self.boxes = (torch.tensor(boxes, dtype=torch.float64, device=self.device)
                      if boxes else torch.zeros((0, 9), dtype=torch.float64, device=self.device))
        self.cyls = (torch.tensor(cylinders, dtype=torch.float64, device=self.device)
                     if cylinders else torch.zeros((0, 6), dtype=torch.float64, device=self.device))
        self.sphs = (torch.tensor(spheres, dtype=torch.float64, device=self.device)
                     if spheres else torch.zeros((0, 5), dtype=torch.float64, device=self.device))
        self.plns = (torch.tensor(planes, dtype=torch.float64, device=self.device)
                     if planes else torch.zeros((0, 7), dtype=torch.float64, device=self.device))
        self.n_boxes, self.n_cyls = self.boxes.shape[0], self.cyls.shape[0]
        self.n_sphs, self.n_plns = self.sphs.shape[0], self.plns.shape[0]

    # -- primitive batches ---------------------------------------------------
    def _box_tensors(self):
        b = self.boxes
        return (b[:, :3], b[:, 3:6], b[:, 6], b[:, 7], b[:, 8].long())

    def _cyl_tensors(self):
        c = self.cyls
        return (c[:, :2], c[:, 2], c[:, 3], c[:, 4], c[:, 5].long())

    def _sph_tensors(self):
        s = self.sphs
        return (s[:, :3], s[:, 3], s[:, 4].long())

    def _pln_tensors(self):
        p = self.plns
        return (p[:, :3], p[:, 3:6], p[:, 6].long())

    # -- ray vs primitive (all return (R, M) entry distance + hit mask) ------
    def ray_box(self, o, d, tmax):
        center, half, cs, sn, mat = self._box_tensors()
        if center.shape[0] == 0:
            return (torch.full((o.shape[0], 0), float("inf"), dtype=o.dtype, device=o.device),
                    torch.zeros((o.shape[0], 0), dtype=torch.bool, device=o.device))
        rel = o[:, None, :] - center[None, :, :]
        lx = cs[None, :] * rel[..., 0] + sn[None, :] * rel[..., 1]
        ly = -sn[None, :] * rel[..., 0] + cs[None, :] * rel[..., 1]
        lz = rel[..., 2]
        dx = cs[None, :] * d[:, None, 0] + sn[None, :] * d[:, None, 1]
        dy = -sn[None, :] * d[:, None, 0] + cs[None, :] * d[:, None, 1]
        dz = d[:, None, 2].expand_as(dx)
        lo = torch.stack([lx, ly, lz], dim=-1)
        dd = torch.stack([dx, dy, dz], dim=-1)
        hh = half[None, :, :]
        t1 = (-hh - lo) / dd
        t2 = (hh - lo) / dd
        tlo = torch.minimum(t1, t2)
        thi = torch.maximum(t1, t2)
        eps = 1e-9
        parallel = dd.abs() < eps
        inside = lo.abs() <= hh
        inf = torch.full_like(tlo, float("inf"))
        tlo = torch.where(parallel, torch.where(inside, -inf, inf), tlo)
        thi = torch.where(parallel, torch.where(inside, inf, -inf), thi)
        t_enter = tlo.max(dim=-1).values
        t_exit = thi.min(dim=-1).values
        t_enter = torch.where(t_enter < 0.0, torch.zeros_like(t_enter), t_enter)
        hit = (t_enter <= t_exit) & (t_exit >= 0.0) & (t_enter <= tmax)
        t_enter = torch.where(hit, t_enter, torch.full_like(t_enter, float("inf")))
        return t_enter, hit

    def ray_cyl(self, o, d, tmax):
        cxy, radius, z0, z1, mat = self._cyl_tensors()
        if cxy.shape[0] == 0:
            return (torch.full((o.shape[0], 0), float("inf"), dtype=o.dtype, device=o.device),
                    torch.zeros((o.shape[0], 0), dtype=torch.bool, device=o.device))
        oc = o[:, None, :2] - cxy[None, :, :]
        dd = d[:, None, :2]
        a = (dd * dd).sum(-1)
        b = 2.0 * (oc * dd).sum(-1)
        c = (oc * oc).sum(-1) - radius[None, :] ** 2
        disc = b * b - 4.0 * a * c
        eps = 1e-12
        sqrt_disc = torch.sqrt(torch.clamp(disc, min=0.0))
        denom = torch.where(a > eps, 2.0 * a, torch.ones_like(a))
        t0 = (-b - sqrt_disc) / denom
        t1 = (-b + sqrt_disc) / denom
        t_lo = torch.minimum(t0, t1)
        z_lo = o[:, None, 2] + t_lo * d[:, None, 2]
        side_ok = (disc >= 0.0) & (a > eps) & (t_lo >= 0.0) \
            & (z_lo >= z0[None, :]) & (z_lo <= z1[None, :])
        inf = torch.full_like(t_lo, float("inf"))
        side_enter = torch.where(side_ok, t_lo, inf)
        # caps (top z1 and bottom z0 disks)
        cap_enter = inf.clone()
        for zz in (z0, z1):
            dz = d[:, None, 2]
            tz = torch.where(dz.abs() > eps, (zz[None, :] - o[:, None, 2]) / dz, inf)
            px = o[:, None, 0] + tz * d[:, None, 0]
            py = o[:, None, 1] + tz * d[:, None, 1]
            r2 = (px - cxy[None, :, 0]) ** 2 + (py - cxy[None, :, 1]) ** 2
            cap_ok = (tz >= 0.0) & (r2 <= radius[None, :] ** 2)
            cap_enter = torch.minimum(cap_enter, torch.where(cap_ok, tz, inf))
        t_enter = torch.minimum(side_enter, cap_enter)
        # origin already inside the cylinder -> entry distance 0
        inside = ((oc * oc).sum(-1) < radius[None, :] ** 2) & \
            (o[:, None, 2] >= z0[None, :]) & (o[:, None, 2] <= z1[None, :])
        t_enter = torch.where(inside, torch.zeros_like(t_enter), t_enter)
        hit = t_enter <= tmax
        return torch.where(hit, t_enter, inf), hit

    def ray_sph(self, o, d, tmax):
        center, radius, mat = self._sph_tensors()
        if center.shape[0] == 0:
            return (torch.full((o.shape[0], 0), float("inf"), dtype=o.dtype, device=o.device),
                    torch.zeros((o.shape[0], 0), dtype=torch.bool, device=o.device))
        oc = o[:, None, :] - center[None, :, :]
        b = 2.0 * (oc * d[:, None, :]).sum(-1)
        c = (oc * oc).sum(-1) - radius[None, :] ** 2
        disc = b * b - 4.0 * c
        sqrt_disc = torch.sqrt(torch.clamp(disc, min=0.0))
        t0 = (-b - sqrt_disc) * 0.5
        t1 = (-b + sqrt_disc) * 0.5
        valid = disc >= 0.0
        inf = torch.full_like(t0, float("inf"))
        t_enter = torch.where(valid & (t0 >= 0.0), t0,
                              torch.where(valid & (t1 >= 0.0), torch.zeros_like(t0), inf))
        hit = t_enter <= tmax
        return torch.where(hit, t_enter, inf), hit

    def ray_pln(self, o, d, tmax):
        center, normal, mat = self._pln_tensors()
        if center.shape[0] == 0:
            return (torch.full((o.shape[0], 0), float("inf"), dtype=o.dtype, device=o.device),
                    torch.zeros((o.shape[0], 0), dtype=torch.bool, device=o.device))
        denom = (d[:, None, :] * normal[None, :, :]).sum(-1)
        num = ((center[None, :, :] - o[:, None, :]) * normal[None, :, :]).sum(-1)
        eps = 1e-9
        t = num / torch.where(denom.abs() > eps, denom, torch.ones_like(denom))
        hit = (denom.abs() > eps) & (t >= 0.0) & (t <= tmax)
        return torch.where(hit, t, torch.full_like(t, float("inf"))), hit

    # -- the shared cast ----------------------------------------------------
    def cast(self, origins, dirs, tmax=float("inf")):
        """Cast R rays against all primitives.

        origins, dirs: (R, 3). Returns (t_hit (R,), hit (R,) bool,
        material (R,) int64) -- nearest hit distance and semantic class.
        """
        origins = torch.as_tensor(origins, dtype=torch.float64, device=self.device)
        dirs = torch.as_tensor(dirs, dtype=torch.float64, device=self.device)
        R = origins.shape[0]
        t_best = torch.full((R,), float("inf"), dtype=torch.float64, device=self.device)
        mat_best = torch.zeros((R,), dtype=torch.long, device=self.device)

        for getter, fn in ((self._box_tensors, self.ray_box),
                           (self._cyl_tensors, self.ray_cyl),
                           (self._sph_tensors, self.ray_sph),
                           (self._pln_tensors, self.ray_pln)):
            t, hit = fn(origins, dirs, tmax)
            if t.shape[1] == 0:
                continue
            materials = getter()[-1]  # (M,)
            t_min, idx = t.min(dim=1)
            improve = hit.any(dim=1) & (t_min < t_best)
            if improve.any():
                t_best = torch.where(improve, t_min, t_best)
                mat_best = torch.where(improve, materials[idx], mat_best)

        # ground plane (half-space z >= ground), only if tmax not exceeded
        if self.ground_material != MATERIAL["void"]:
            dz = dirs[:, 2]
            t_ground = torch.full((R,), float("inf"), dtype=torch.float64, device=self.device)
            ok = (dz < -1e-12)
            if ok.any():
                t_ground = torch.where(ok, (self.ground - origins[:, 2]) / dz,
                                       torch.full_like(dz, float("inf")))
            ground_hit = (t_ground >= 0.0) & (t_ground <= tmax) & (t_ground < t_best)
            t_best = torch.where(ground_hit, t_ground, t_best)
            mat_best = torch.where(ground_hit,
                                   torch.full_like(mat_best, self.ground_material),
                                   mat_best)

        hit = t_best < float("inf")
        return t_best, hit, mat_best


def parse_colliders(colliders, device="cpu", ground=0.0):
    """Convenience: build a PrimitiveSet from a scene's `colliders` list."""
    return PrimitiveSet(colliders, device=device, ground=ground)
