"""Sensors: physically-grounded synthetic sensor models for DroneWorld.

Devices and the invariants they enforce:
  * IMU   -- specific force in the BODY frame:
               a_meas = R_wb^T (a_w - g_w) + b_a + n_a
             so a level hover reads +g (NOT 0), and a level hover gyro reads 0.
             Bias is a random walk (b += sigma_b * sqrt(dt) * N(0,I)); white
             noise is added per sample at the IMU's own rate.
  * LiDAR -- Euclidean range along an arbitrary ray fan (ring scan), via the
             shared RayCast kernel.
  * Depth -- pinhole projection along the camera optical Z-axis; returns BOTH
             Z-buffer depth (distance along optical axis) and Euclidean range.
  * GPS / baro -- position / altitude with white noise, with dropout.
  * SensorSchedule -- multi-rate async ticks with latency + dropout.

Body frame: +x forward, +y right, +z up (thrust). Camera optical frame:
+z forward, +x right, +y down.
"""
import math

import numpy as np
import torch

from RayCast import PrimitiveSet, MATERIAL
from quad_physics import quat_to_R

GRAVITY = np.array([0.0, 0.0, -9.80665])          # world frame
# forward-facing camera mount: camera +z(forward)=body +x, +x(right)=body +y,
# +y(down)=body -z  =>  R_body->camera
R_BC_FORWARD = np.array([[0.0, 0.0, 1.0],
                         [1.0, 0.0, 0.0],
                         [0.0, -1.0, 0.0]])


class ImuModel:
    def __init__(self, rate_hz=400.0, accel_bias_sigma=1e-3, gyro_bias_sigma=1e-4,
                 accel_noise=1e-2, gyro_noise=1e-3, seed=0):
        self.dt = 1.0 / float(rate_hz)
        self.rate_hz = float(rate_hz)
        self.accel_bias_sigma = float(accel_bias_sigma)
        self.gyro_bias_sigma = float(gyro_bias_sigma)
        self.accel_noise = float(accel_noise)
        self.gyro_noise = float(gyro_noise)
        self.rng = np.random.default_rng(seed)
        self.b_a = np.zeros(3)     # accelerometer bias (m/s^2)
        self.b_g = np.zeros(3)     # gyro bias (rad/s)

    def measure(self, R_wb, a_w, omega):
        """One IMU sample -> (specific_force_body (3,), ang_rate_body (3,))."""
        sdt = math.sqrt(self.dt)
        self.b_a = self.b_a + self.accel_bias_sigma * sdt * self.rng.standard_normal(3)
        self.b_g = self.b_g + self.gyro_bias_sigma * sdt * self.rng.standard_normal(3)
        f_body = R_wb.T @ (np.asarray(a_w, float) - GRAVITY) + self.b_a \
            + self.accel_noise * self.rng.standard_normal(3)
        om_body = np.asarray(omega, float) + self.b_g \
            + self.gyro_noise * self.rng.standard_normal(3)
        return f_body, om_body


class LidarModel:
    def __init__(self, prims, n_rings=16, rays_per_ring=64, max_range=40.0,
                 fov_v_deg=30.0, device="cpu"):
        self.prims = prims
        self.max_range = float(max_range)
        self.n_rings = int(n_rings)
        self.rays_per_ring = int(rays_per_ring)
        # body-frame ray directions (forward +x, right +y, up +z)
        elev = np.linspace(-0.5 * math.radians(fov_v_deg),
                           0.5 * math.radians(fov_v_deg), n_rings)
        azim = np.linspace(0.0, 2.0 * math.pi, rays_per_ring, endpoint=False)
        ce = np.cos(elev)[:, None]; se = np.sin(elev)[:, None]
        ca = np.cos(azim)[None, :]; sa = np.sin(azim)[None, :]
        dirs = np.stack([ce * ca, ce * sa, np.broadcast_to(se, (n_rings, rays_per_ring))],
                        axis=-1)          # (rings, rays, 3)
        self.dirs_body = dirs.reshape(-1, 3)   # (N, 3)
        self._device = device

    def measure(self, p, R_wb):
        """-> (ranges (N,) Euclidean, hit (N,) bool, material (N,) int64)."""
        dirs_w = (R_wb @ self.dirs_body.T).T          # (N, 3)
        n = dirs_w.shape[0]
        o = np.tile(np.asarray(p, float), (n, 1))
        o = torch.tensor(o, dtype=torch.float64, device=self._device)
        d = torch.tensor(dirs_w, dtype=torch.float64, device=self._device)
        t, hit, mat = self.prims.cast(o, d, self.max_range)
        # no-hit rays (inf) report max_range, matching a real sensor's finite output
        t = np.minimum(t.cpu().numpy().astype(np.float32), self.max_range)
        return (t, hit.cpu().numpy(), mat.cpu().numpy())


class DepthCamera:
    def __init__(self, prims, H=120, W=160, fov_h_deg=90.0, max_range=40.0,
                 R_bc=R_BC_FORWARD, device="cpu"):
        self.prims = prims
        self.H, self.W = int(H), int(W)
        self.max_range = float(max_range)
        self.R_bc = np.asarray(R_bc, float)
        fx = (self.W - 1) * 0.5 / math.tan(0.5 * math.radians(fov_h_deg))
        cx = (self.W - 1) * 0.5; cy = (self.H - 1) * 0.5
        v, u = np.mgrid[0:self.H, 0:self.W]
        x = (u - cx) / fx; y = (v - cy) / fx
        dirs = np.stack([x, y, np.ones_like(x)], axis=-1)   # (H, W, 3)
        dirs /= np.linalg.norm(dirs, axis=-1, keepdims=True)
        self.dirs_cam = dirs.reshape(-1, 3)                 # (H*W, 3)
        self.dz_cam = self.dirs_cam[:, 2]                   # optical-axis component
        self._device = device

    def measure(self, p_cam, R_wc):
        """-> (depth (H,W) Z-buffer, range (H,W) Euclidean)."""
        dirs_w = (R_wc @ self.dirs_cam.T).T                 # (H*W, 3)
        n = dirs_w.shape[0]
        o = np.tile(np.asarray(p_cam, float), (n, 1))
        o = torch.tensor(o, dtype=torch.float64, device=self._device)
        d = torch.tensor(dirs_w, dtype=torch.float64, device=self._device)
        t, hit, mat = self.prims.cast(o, d, self.max_range)
        t = np.minimum(t.cpu().numpy().astype(np.float32), self.max_range)  # Euclidean
        depth = (t * self.dz_cam).astype(np.float32)        # Z-buffer depth
        return depth.reshape(self.H, self.W), t.reshape(self.H, self.W)


def gps_measure(p, sigma_xy=0.5, rng=None):
    rng = rng or np.random.default_rng()
    return np.asarray(p, float)[:2] + sigma_xy * rng.standard_normal(2)


def baro_measure(z, sigma_z=0.1, rng=None):
    rng = rng or np.random.default_rng()
    return float(z) + sigma_z * float(rng.standard_normal())


class SensorSchedule:
    """Multi-rate async ticks at a master physics rate, with latency + dropout.

    Master physics runs at dt_phys (default 0.01 s = 100 Hz). Each sensor has its
    own rate: IMU is faster than the master (sub-sampled for bias realism), while
    depth/LiDAR and GPS/baro are slower (stale between updates) and GPS/baro can
    drop out. `fresh(step)` says which sensors produce a new sample this step.
    """
    def __init__(self, dt_phys=0.01, imu_hz=400.0, depth_hz=50.0, gps_hz=10.0,
                 dropout=0.1, seed=0):
        self.dt_phys = float(dt_phys)
        self.imu_per_step = max(1, int(round(float(imu_hz) * self.dt_phys)))
        self.depth_period = max(1, int(round(1.0 / (float(depth_hz) * self.dt_phys))))
        self.gps_period = max(1, int(round(1.0 / (float(gps_hz) * self.dt_phys))))
        self.dropout = float(dropout)
        self.rng = np.random.default_rng(seed)

    def fresh(self, step):
        depth_fresh = (step % self.depth_period) == 0
        gps_fresh = (step % self.gps_period) == 0 and self.rng.random() > self.dropout
        return {"imu": True, "depth": depth_fresh, "lidar": depth_fresh,
                "gps": gps_fresh, "baro": gps_fresh}
