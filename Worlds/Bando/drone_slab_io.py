"""Zero-copy Python <-> C++ bridge for DroneWorldSlab.hpp (iGeek::DroneV2).

Binary wire-compatible with the Captain's verbatim DroneWorldSlab.hpp: the
packed buffer can be mmap()'d from /dev/shm by iGeek C++ with zero
serialization.  Layout is deterministic from PlanLayout(); every SoA channel
starts on a 64-byte cache-line boundary because every capacity is rounded up
to a multiple of 16 (4 B stride x 16 = 64 B).

Usage:
    from drone_slab_io import plan_layout, bind_slab_numpy, pack_slab
    hdr = plan_layout(n_drones=256, n_boxes=64, n_cyls=96, n_roads=24,
                      n_ctrl=128, n_vis=200, grid_dim=64)
    buf  = pack_slab(hdr)            # bytearray(total_bytes), zero-filled
    view = bind_slab_numpy(memoryview(buf))
"""

import struct
import os
import mmap as _mmap
import numpy as np

HDR_FMT = "<16I8Q"       # Exact match for DroneWorldHeader (128 bytes)
PARAMS_FMT = "<16f"      # Exact match for QuadParams (64 bytes)
MAGIC_DWV2 = 0x32565744

HEADER_BYTES = 128       # DroneWorldHeader (2 cache lines)
PARAMS_BYTES = 64        # QuadParams (1 cache line)
QUAD_DYN_CH = 21
QUAD_MIS_CH = 7
BOX_CH = 9
CYL_CH = 6
ROAD_HDR_CH = 6
ROAD_PT_CH = 4
VIS_CH = 9
GRID_CH = 3

# Airframe constants matching quad_physics.QuadParams defaults (m=0.40 etc.).
# Layout order is the QuadParams struct order (see DroneWorldSlab.hpp):
#   mass, inv_mass, arm_len, k_thrust, k_torque, drag_lin, drag_ang, tau_motor,
#   w_max, ixx, iyy, izz, inv_ixx, inv_iyy, inv_izz, gravity
# NOTE: the Python sim additionally uses a *quadratic* drag term (drag_q =
# 0.05) that has no slot in the Captain's QuadParams; drag_lin carries the
# linear coefficient and the C++ port should add the quadratic channel on the
# next kVersion bump (see report).
DEFAULT_PARAMS = (0.40, 2.5, 0.18, 2.6e-4, 5.2e-6, 0.02, 0.0, 0.02,
                  120.0, 2.6e-3, 2.6e-3, 4.0e-3,
                  1 / 2.6e-3, 1 / 2.6e-3, 1 / 4.0e-3, 9.81)

# DroneFlag (from the header enum)
FLAG_ALIVE = 1 << 0
FLAG_COLLIDED = 1 << 1
FLAG_REACHED_GOAL = 1 << 2
FLAG_OUT_OF_BOUNDS = 1 << 3

# VisualKind (from the header enum)
VIS_BUILDING = 0
VIS_TREE = 1
VIS_CAR = 2
VIS_LANDMARK = 3


def align16(n: int) -> int:
    return (n + 15) & ~15


def plan_layout(n_drones=0, n_boxes=0, n_cyls=0, n_roads=0, n_ctrl=0,
                n_vis=0, grid_dim=32):
    """Deterministic mirror of iGeek::DroneV2::PlanLayout()."""
    h = {
        "magic": MAGIC_DWV2, "version": 2, "flags": 0, "grid_dim": grid_dim,
        "n_drones": n_drones, "n_boxes": n_boxes, "n_cyls": n_cyls,
        "n_roads": n_roads, "n_ctrl": n_ctrl, "n_vis": n_vis,
        "cap_drones": align16(n_drones), "cap_boxes": align16(n_boxes),
        "cap_cyls": align16(n_cyls), "cap_roads": align16(n_roads),
        "cap_ctrl": align16(n_ctrl), "cap_vis": align16(n_vis),
    }
    cur = HEADER_BYTES + PARAMS_BYTES                    # 192 B
    h["off_quad_dyn"] = cur
    cur += QUAD_DYN_CH * h["cap_drones"] * 4
    h["off_quad_mis"] = cur
    cur += QUAD_MIS_CH * h["cap_drones"] * 4
    h["off_box_col"] = cur
    cur += BOX_CH * h["cap_boxes"] * 4
    h["off_cyl_col"] = cur
    cur += CYL_CH * h["cap_cyls"] * 4
    h["off_roads"] = cur
    cur += (ROAD_HDR_CH * h["cap_roads"] + ROAD_PT_CH * h["cap_ctrl"]) * 4
    h["off_visuals"] = cur
    cur += VIS_CH * h["cap_vis"] * 4
    h["off_grids"] = cur
    cur += GRID_CH * grid_dim * grid_dim * 4
    h["total_bytes"] = cur
    return h


def pack_header(hdr):
    """Serialize the plan-layout dict into the exact 128-byte header record."""
    vals = (hdr["magic"], hdr["version"], hdr["flags"], hdr["grid_dim"],
            hdr["n_drones"], hdr["n_boxes"], hdr["n_cyls"], hdr["n_roads"],
            hdr["n_ctrl"], hdr["n_vis"],
            hdr["cap_drones"], hdr["cap_boxes"], hdr["cap_cyls"],
            hdr["cap_roads"], hdr["cap_ctrl"], hdr["cap_vis"],
            hdr["total_bytes"], hdr["off_quad_dyn"], hdr["off_quad_mis"],
            hdr["off_box_col"], hdr["off_cyl_col"], hdr["off_roads"],
            hdr["off_visuals"], hdr["off_grids"])
    assert len(vals) == 24, len(vals)
    return struct.pack(HDR_FMT, *vals)


def pack_params(p):
    """Serialize the 16 QuadParams floats into the exact 64-byte record."""
    assert len(p) == 16, len(p)
    return struct.pack(PARAMS_FMT, *p)


def pack_slab(hdr, params=None):
    """Allocate a zero-filled slab bytearray for the given PlanLayout dict."""
    buf = bytearray(hdr["total_bytes"])
    buf[0:HEADER_BYTES] = pack_header(hdr)
    if params is not None:
        buf[HEADER_BYTES:HEADER_BYTES + PARAMS_BYTES] = pack_params(params)
    return buf


def bind_slab_numpy(buf: memoryview):
    """Zero-copy NumPy SoA views directly over a C++ / mmap DroneWorldSlab."""
    vals = struct.unpack_from(HDR_FMT, buf, 0)
    assert vals[0] == MAGIC_DWV2 and vals[1] == 2
    grid_dim = vals[3]
    cap_d, cap_b, cap_c, cap_r, cap_p, cap_v = vals[10:16]
    off_qd, off_qm, off_bx, off_cy, off_rd, off_vi, off_gr = vals[17:24]

    def f32(off, ch, cap):
        return np.frombuffer(buf, np.float32, count=ch * cap,
                             offset=off).reshape(ch, cap)

    def u32(off, ch, cap):
        return np.frombuffer(buf, np.uint32, count=ch * cap,
                             offset=off).reshape(ch, cap)

    return {
        "quad_dyn":  f32(off_qd, 21, cap_d),          # [21, cap_d]
        "mission":   f32(off_qm, 6,  cap_d),          # [6, cap_d]
        "mission_flags": u32(off_qm + 24 * cap_d, 1, cap_d).reshape(cap_d),
        "box_hot":   f32(off_bx, 8,  cap_b),          # [cx,cy,cz,hx,hy,hz,cos_y,sin_y]
        "box_ref":   u32(off_bx + 32 * cap_b, 1, cap_b).reshape(cap_b),
        "cyl_hot":   f32(off_cy, 5,  cap_c),          # [cx,cy,z0,z1,radius]
        "cyl_ref":   u32(off_cy + 20 * cap_c, 1, cap_c).reshape(cap_c),
        "road_hdr":  f32(off_rd, 6,  cap_r),          # [0..1] viewed as u32 pairs: ctrl_off/count
        "road_pts":  f32(off_rd + 24 * cap_r, 4, cap_p),  # [x,y,z,bank]
        "visuals":   f32(off_vi, 7,  cap_v),          # [x,y,z,sx,sy,sz,yaw]
        "vis_rgba8":  u32(off_vi + 28 * cap_v, 1, cap_v).reshape(cap_v),
        "vis_kind":   u32(off_vi + 32 * cap_v, 1, cap_v).reshape(cap_v),
        "grids":     f32(off_gr, 3, grid_dim * grid_dim).reshape(3, grid_dim, grid_dim),
    }


def mmap_slab(path="/dev/shm/drone_world.dwv2", hdr=None, params=None):
    """Create + mmap a slab file; returns (mm, view).  Unlink is caller's job."""
    hdr = hdr or plan_layout()
    with open(path, "wb") as f:
        f.write(pack_slab(hdr, params))
    f = open(path, "r+b")
    mm = _mmap.mmap(f.fileno(), hdr["total_bytes"])
    return mm, bind_slab_numpy(memoryview(mm))


def _round_trip_selftest():
    """Pack a tiny slab, re-bind it, and assert byte-exact offsets + views."""
    hdr = plan_layout(n_drones=3, n_boxes=5, n_cyls=7, n_roads=2, n_ctrl=9,
                      n_vis=4, grid_dim=32)
    # 1) Python PlanLayout == C++ arithmetic (same formulas; C++ side is
    #    verified independently by dwv2_test.cpp PASS)
    assert hdr["off_quad_dyn"] == 192
    assert hdr["off_quad_mis"] == 192 + 21 * 16 * 4
    assert hdr["off_box_col"] == hdr["off_quad_mis"] + 7 * 16 * 4
    assert hdr["off_cyl_col"] == hdr["off_box_col"] + 9 * 16 * 4
    assert hdr["off_roads"] == hdr["off_cyl_col"] + 6 * 16 * 4
    assert hdr["off_visuals"] == hdr["off_roads"] + (6 * 16 + 4 * 16) * 4
    assert hdr["off_grids"] == hdr["off_visuals"] + 9 * 16 * 4
    assert hdr["total_bytes"] == hdr["off_grids"] + 3 * 32 * 32 * 4
    for k in ("off_quad_dyn", "off_quad_mis", "off_box_col", "off_cyl_col",
              "off_roads", "off_visuals", "off_grids", "total_bytes"):
        assert hdr[k] % 64 == 0, (k, hdr[k])

    buf = pack_slab(hdr, params=(0.9, 1 / 0.9, 0.21, 1.1e-5, 1.5e-7, 0.35,
                                 0.12, 0.02, 900.0, 0.012, 0.012, 0.02,
                                 1 / 0.012, 1 / 0.012, 1 / 0.02, 9.81))
    v = bind_slab_numpy(memoryview(buf))
    assert v["quad_dyn"].shape == (21, 16)
    assert v["grids"].shape == (3, 32, 32)
    v["quad_dyn"][0, 2] = 1.25            # px of drone 2
    v["box_hot"][6, 1] = 0.7071           # cos_y of box 1
    v["cyl_hot"][4, 3] = 0.35             # radius of cyl 3
    v["vis_kind"][2] = VIS_TREE
    v["grids"][1, 5, 6] = -0.5
    assert bytes(buf[hdr["off_quad_dyn"] + 2 * 4:
                     hdr["off_quad_dyn"] + 3 * 4]) == struct.pack("<f", 1.25), \
        "px write must land at channel base + idx*4"
    assert bytes(buf[hdr["off_box_col"] + 6 * 16 * 4 + 4:
                     hdr["off_box_col"] + 6 * 16 * 4 + 8]) == \
        struct.pack("<f", 0.7071)
    # 2) mmap round-trip in /dev/shm
    mm, v2 = mmap_slab(hdr=hdr)
    assert v2["quad_dyn"].shape == (21, 16)
    assert v2["grids"].shape == (3, 32, 32)
    v2["quad_dyn"][6, 0] = 1.0            # qw of drone 0 -> 0x3F800000
    mm.flush()
    raw = bytes(mm)
    assert raw[hdr["off_quad_dyn"] + 6 * 16 * 4 + 3] == 0x3F, "1.0f exponent byte"
    assert raw[hdr["off_quad_dyn"] + 6 * 16 * 4 + 0] == 0x00, "1.0f LSB"
    del v2, raw
    mm.close()                      # ok now that the np views are dropped
    os.unlink("/dev/shm/drone_world.dwv2")
    print("SELFTEST_OK hdr=%dB params=%dB total=%dB caps=%s" % (
        HEADER_BYTES, PARAMS_BYTES, hdr["total_bytes"],
        [hdr["cap_drones"], hdr["cap_boxes"], hdr["cap_cyls"],
         hdr["cap_roads"], hdr["cap_ctrl"], hdr["cap_vis"]]))


if __name__ == "__main__":
    _round_trip_selftest()
