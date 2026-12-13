// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekIgeekTraceHPP
#define _iGeekIgeekTraceHPP

// IgeekTrace.hpp — single shared binary trace contract for BandoWorld and
// DroneWorld 6-DoF flight rollouts (magic "IGKT").
//
// One flat, mmap-able, little-endian byte layout read/written identically by:
//   * Python (numpy fixed-width dtypes / `igkt_dump.py`),
//   * native C++  (g++ 14.2, x86_64),
//   * WASM         (em++ 6.0.13, wasm32),
//   * the C++ WebGL2 inspector widget (IgeekWebGLWidget.cpp).
//
// CROSS-ABI INVARIANTS (the whole point of this header):
//   * ONLY fixed-width scalar types inside serialized structs:
//       uint8_t, uint16_t, uint32_t, uint64_t, int32_t, float.
//     NEVER size_t, long, bool, or pointers (their width differs between
//     x86_64 and wasm32 and is not part of the wire contract).
//   * Every struct is alignas(8), a multiple of 8 bytes, with EXPLICIT
//     padding fields — no compiler-inserted padding, so sizeof() and
//     offsetof() are identical on both targets.
//   * All section offsets are uint64_t and 8-byte aligned (AlignUp8).
//   * LiDAR ranges are uint16_t FIXED-POINT millimetres (range_m = u16 *
//     header.lidar_range_scale; 0xFFFF = no-hit/max-range), NOT a
//     compiler-specific float16 type. Material ids are uint8_t.
//
// Every POD carries static_assert(sizeof == N) + offsetof checks; compile this
// header under BOTH g++ and em++ and both must pass with zero field mismatch.

#include <cstdint>
#include <cstddef>   // offsetof / size_t (compile-time checks only, never in a struct)

namespace iGeek {
namespace IgeekTrace {

// ---------------------------------------------------------------------------
// Fixed scalar widths (wire types). These ARE the serialized types; do not
// alias them to size_t/long.
// ---------------------------------------------------------------------------
using U8  = uint8_t;
using U16 = uint16_t;
using U32 = uint32_t;
using U64 = uint64_t;
using I32 = int32_t;
using F32 = float;

static_assert(sizeof(U8) == 1 && sizeof(U16) == 2 && sizeof(U32) == 4, "wire int ABI");
static_assert(sizeof(U64) == 8 && sizeof(I32) == 4 && sizeof(F32) == 4, "wire 64/32 ABI");

// ---------------------------------------------------------------------------
// File magic + version. Magic is the byte string "IGKT" laid into a
// little-endian uint32 (both x86_64 and wasm32 are little-endian; the Python
// writer uses '<u4' explicitly).
//   'I'=0x49 'G'=0x47 'K'=0x4B 'T'=0x54  ->  u32 = 0x544B4749
// ---------------------------------------------------------------------------
static constexpr U32 kMagicIGKT   = 0x544B4749u;
static constexpr U32 kVersionIGKT = 1u;

// ---------------------------------------------------------------------------
// Enumerations — stored as uint32_t values (portable, matches Python).
// ---------------------------------------------------------------------------
enum EnvType : U32 {
  kEnvBandoWorld = 0u,
  kEnvDroneWorld = 1u,
};

enum ColliderType : U32 {
  kColliderObb      = 0u,   // axis-aligned box + yaw about +Z (half extents e0,e1,e2)
  kColliderCylinder = 1u,   // vertical cylinder (radius = e0, z in [z0,z1])
  kColliderSphere   = 2u,   // sphere (radius = e0)
};

enum MaterialId : U32 {
  // Values match RayCast.py MATERIAL verbatim (the ground truth for per-ray
  // material_id): void=0, gate_frame=1, building=2, tree=3, hazard=4, ground=5.
  // RayCast maps scene kind "car" (and "wall") onto "building" (2), so there is
  // no distinct car/wall id here.
  kMatVoid      = 0u,   // clear air / no hit (RayCast.py MATERIAL["void"])
  kMatGateFrame = 1u,   // racing gate frame beam
  kMatBuilding  = 2u,   // building (also carries kind "car"/"wall")
  kMatTree      = 3u,   // tree trunk / canopy
  kMatHazard    = 4u,   // hazard object
  kMatGround    = 5u,   // ground plane
};

enum ControlMode : U32 {
  kCtrlStudent = 0u,
  kCtrlTeacher = 1u,
  kCtrlHuman   = 2u,
  kCtrlBlind   = 3u,
};

enum CrashClass : U32 {
  kCrashNone      = 0u,
  kCrashDWall     = 1u,   // obstacle smash (the "5.4 m/s wall" failure)
  kCrashCGateclip = 2u,   // racing-gate frame clip
  kCrashAAttitude = 3u,   // attitude violation
  kCrashBFloor    = 4u,   // floor/altitude violation
  kCrashEBoundary = 5u,   // arena boundary escape
};

// ---------------------------------------------------------------------------
// 1. TraceHeader — fixed 240 bytes (30 * 8). All uint64 offsets are placed at
//    8-byte-aligned addresses by construction; no hidden padding.
// ---------------------------------------------------------------------------
struct alignas(8) TraceHeader {
  // -- identity --
  U32 magic;                     //  0  kMagicIGKT
  U32 version;                   //  4  kVersionIGKT
  U32 env_type;                  //  8  EnvType
  U32 flags;                     // 12  reserved (0)
  U32 seed;                      // 16
  U32 scene_id;                  // 20

  // -- counts --
  U32 num_frames;                // 24  length of FrameRecord[]
  U32 num_colliders;             // 28  length of SceneCollider[]
  U32 num_gates;                 // 32  length of SceneGate[]
  U32 num_lidar_beams;           // 36  = lidar_rings * lidar_azim
  U32 lidar_rings;               // 40
  U32 lidar_azim;                // 44

  // -- outcome --
  U32 survived;                  // 48  0/1
  U32 crash_class;               // 52  CrashClass
  U32 crash_frame;               // 56  frame index of the crash (0 if none)
  U32 gates_cleared;             // 60

  // -- timing + LiDAR quantization --
  F32 dt;                        // 64  seconds per step
  F32 lidar_range_scale;         // 68  metres per uint16 LSB (e.g. 0.001f = 1 mm)
  F32 lidar_max_range_m;         // 72  beyond this a ray reads 0xFFFF (no-hit)
  U32 pad_scale;                 // 76  reserved (0), keeps next member 4-aligned

  // -- run identity (ASCII, NUL-terminated) --
  char run_tag[48];              // 80 .. 128
  char checkpoint_name[48];      // 128 .. 176

  // -- section offsets (all 8-byte aligned, uint64_t) --
  U64 off_scene_meta;            // 176
  U64 off_colliders;             // 184
  U64 off_gates;                 // 192
  U64 off_frames;                // 200
  U64 off_lidar_ranges;          // 208
  U64 off_lidar_materials;       // 216
  U64 off_lidar_meta;            // 224
  U64 total_bytes;               // 232
};                               // 240 bytes
static_assert(sizeof(TraceHeader) == 240, "TraceHeader must be 240 bytes");
static_assert(offsetof(TraceHeader, off_scene_meta)    == 176, "off_scene_meta 8-aligned");
static_assert(offsetof(TraceHeader, off_colliders)     == 184, "off_colliders 8-aligned");
static_assert(offsetof(TraceHeader, off_gates)         == 192, "off_gates 8-aligned");
static_assert(offsetof(TraceHeader, off_frames)        == 200, "off_frames 8-aligned");
static_assert(offsetof(TraceHeader, off_lidar_ranges)  == 208, "off_lidar_ranges 8-aligned");
static_assert(offsetof(TraceHeader, off_lidar_materials) == 216, "off_lidar_materials 8-aligned");
static_assert(offsetof(TraceHeader, off_lidar_meta)    == 224, "off_lidar_meta 8-aligned");
static_assert(offsetof(TraceHeader, total_bytes)       == 232, "total_bytes 8-aligned");

// ---------------------------------------------------------------------------
// 2. SceneMeta — fixed 56 bytes (7 * 8). Arena bounds + start/goal + flight
//     altitude, needed by the widget for the ground grid and camera framing.
// ---------------------------------------------------------------------------
struct alignas(8) SceneMeta {
  F32 arena_x, arena_y, arena_z;  //  0,4,8  arena dimensions (metres)
  F32 start_x, start_y, start_z;  // 12,16,20 start position
  F32 goal_x, goal_y, goal_z;     // 24,28,32 goal position
  F32 flight_z;                   // 36  nominal flight altitude
  F32 ground_pad_m;               // 40  ground-clearance pad
  U32 arena_grid;                 // 44  grid cells (32 or 64)
  U32 pad0;                       // 48
  U32 pad1;                       // 52
};                                // 56 bytes
static_assert(sizeof(SceneMeta) == 56, "SceneMeta must be 56 bytes");
static_assert(offsetof(SceneMeta, flight_z) == 36 && offsetof(SceneMeta, arena_grid) == 44,
              "SceneMeta tail layout");

// ---------------------------------------------------------------------------
// 3. SceneCollider — fixed 56 bytes (7 * 8). One primitive (OBB / vertical
//     cylinder / sphere). Field meaning is discriminated by `type`:
//       OBB:      (e0,e1,e2) = half extents, yaw about +Z, z0/z1 unused (0)
//       Cylinder: e0 = radius, (z0,z1) = base/top, yaw unused (0)
//       Sphere:   e0 = radius, everything else unused (0)
//     entity_ref mirrors DroneWorldSlab.hpp: low 24 bits = visual index,
//     high 8 bits = material id.
// ---------------------------------------------------------------------------
struct alignas(8) SceneCollider {
  U32 type;                        //  0  ColliderType
  U32 material_id;                 //  4  MaterialId
  F32 cx, cy, cz;                  //  8,12,16 center
  F32 e0, e1, e2;                  // 20,24,28 extents/radius (see above)
  F32 yaw;                         // 32  OBB yaw (rad)
  F32 z0, z1;                      // 36,40 cylinder vertical extent
  U32 entity_ref;                  // 44  visual idx (low 24) | material (high 8)
  U32 pad0;                        // 48
  U32 pad1;                        // 52
};                                 // 56 bytes
static_assert(sizeof(SceneCollider) == 56, "SceneCollider must be 56 bytes");
static_assert(offsetof(SceneCollider, yaw) == 32 && offsetof(SceneCollider, entity_ref) == 44,
              "SceneCollider tail layout");

// ---------------------------------------------------------------------------
// 4. SceneGate — fixed 56 bytes (7 * 8). A vertical rectangular racing gate:
//     an empty aperture (the crossing trigger) bounded by real frame beams.
//     normal is stored explicitly (though derivable from yaw) so the widget
//     needs no trig to draw the entry-direction chevrons.
// ---------------------------------------------------------------------------
struct alignas(8) SceneGate {
  U32 gate_id;                     //  0
  U32 pad0;                        //  4
  F32 cx, cy, cz;                  //  8,12,16 center
  F32 yaw;                         // 20  forward yaw (rad)
  F32 half_w;                      // 24  aperture half-width (along u)
  F32 half_h;                      // 28  aperture half-height (along +Z)
  F32 thickness;                   // 32  beam thickness
  F32 normal_x, normal_y, normal_z;// 36,40,44 forward entry normal
  U32 pad1;                        // 48
  U32 pad2;                        // 52
};                                 // 56 bytes
static_assert(sizeof(SceneGate) == 56, "SceneGate must be 56 bytes");
static_assert(offsetof(SceneGate, half_w) == 24 && offsetof(SceneGate, normal_x) == 36,
              "SceneGate layout");

// ---------------------------------------------------------------------------
// 5. FrameRecord — fixed 104 bytes (13 * 8). One 6-DoF state per step.
//     quat is body->world, scalar-first [w,x,y,z], and encodes the SAME
//     attitude as the euler [roll,pitch,yaw] (radians, ZYX-intrinsic) that the
//     Python sim emits; the writer converts once and the reader uses quat only.
//     teacher_action[4] holds the privileged/teacher counterfactual and is
//     NaN (0x7FC00000 bit pattern) when absent.
// ---------------------------------------------------------------------------
struct alignas(8) FrameRecord {
  F32 timestamp;                   //  0  seconds
  U32 collision_flag;             //  4  0/1 (per-frame collision)
  U32 control_mode;               //  8  ControlMode
  I32 gate_idx;                   // 12  active/next gate, -1 if none
  F32 pos_x, pos_y, pos_z;        // 16,20,24 position (m)
  F32 quat_w, quat_x, quat_y, quat_z; // 28,32,36,40 attitude [w,x,y,z]
  F32 vel_x, vel_y, vel_z;        // 44,48,52 body/world velocity (m/s)
  F32 angvel_x, angvel_y, angvel_z;// 56,60,64 angular velocity (rad/s)
  F32 action_0, action_1, action_2, action_3; // 68,72,76,80 executed action
  F32 teacher_0, teacher_1, teacher_2, teacher_3; // 84,88,92,96 teacher (NaN if absent)
  F32 clearance;                   // 100 min obstacle clearance this frame (m)
};                                 // 104 bytes
static_assert(sizeof(FrameRecord) == 104, "FrameRecord must be 104 bytes");
static_assert(offsetof(FrameRecord, pos_x) == 16 && offsetof(FrameRecord, quat_w) == 28,
              "FrameRecord pose layout");
static_assert(offsetof(FrameRecord, action_0) == 68 && offsetof(FrameRecord, teacher_0) == 84,
              "FrameRecord action layout");
static_assert(offsetof(FrameRecord, clearance) == 100, "FrameRecord clearance layout");

// ---------------------------------------------------------------------------
// 6. LidarMeta — fixed 32 bytes (4 * 8). Sensor extrinsics + beam count. The
//     beam-angle table (azimuth[] then elevation[], each `num_beams` floats)
//     follows IMMEDIATELY after this struct inside the lidar_meta section.
// ---------------------------------------------------------------------------
struct alignas(8) LidarMeta {
  F32 mount_x, mount_y, mount_z;  //  0,4,8  sensor mount offset (body frame, m)
  F32 mount_qw, mount_qx, mount_qy, mount_qz; // 12,16,20,24 mount quat (body frame)
  U32 num_beams;                  // 28  = lidar_rings * lidar_azim
};                                // 32 bytes
static_assert(sizeof(LidarMeta) == 32, "LidarMeta must be 32 bytes");
static_assert(offsetof(LidarMeta, num_beams) == 28, "LidarMeta num_beams layout");

// ---------------------------------------------------------------------------
// Section data arrays (fixed-width, little-endian; no struct wrapper needed):
//   off_lidar_ranges     -> U16[num_frames * num_beams]  fixed-point mm, 0xFFFF = no-hit
//   off_lidar_materials  -> U8 [num_frames * num_beams]  MaterialId (kMatVoid = clear air / no-hit)
//   off_lidar_meta       -> LidarMeta + F32 azimuth[num_beams] + F32 elevation[num_beams]
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// Layout helper — single source of truth for offsets + total size. Caller
// fills identity/outcome/scale fields after; this fills magic/version/counts,
// every 8-byte-aligned section offset, and total_bytes. Mirrors
// DroneWorldSlab.hpp PlanLayout().
// ---------------------------------------------------------------------------
inline U64 AlignUp8(U64 n) noexcept { return (n + 7ull) & ~7ull; }

inline void TraceComputeLayout(U32 num_frames, U32 num_colliders, U32 num_gates,
                               U32 lidar_rings, U32 lidar_azim, TraceHeader& h) noexcept {
  const U32 num_beams = lidar_rings * lidar_azim;
  h.magic           = kMagicIGKT;
  h.version         = kVersionIGKT;
  h.num_frames      = num_frames;
  h.num_colliders   = num_colliders;
  h.num_gates       = num_gates;
  h.num_lidar_beams = num_beams;
  h.lidar_rings     = lidar_rings;
  h.lidar_azim      = lidar_azim;

  U64 cur = sizeof(TraceHeader);
  h.off_scene_meta = cur;
  cur = AlignUp8(cur + sizeof(SceneMeta));

  h.off_colliders = cur;
  cur = AlignUp8(cur + static_cast<U64>(num_colliders) * sizeof(SceneCollider));

  h.off_gates = cur;
  cur = AlignUp8(cur + static_cast<U64>(num_gates) * sizeof(SceneGate));

  h.off_frames = cur;
  cur = AlignUp8(cur + static_cast<U64>(num_frames) * sizeof(FrameRecord));

  h.off_lidar_ranges = cur;
  cur = AlignUp8(cur + static_cast<U64>(num_frames) * static_cast<U64>(num_beams) * 2ull);

  h.off_lidar_materials = cur;
  cur = AlignUp8(cur + static_cast<U64>(num_frames) * static_cast<U64>(num_beams) * 1ull);

  h.off_lidar_meta = cur;
  // LidarMeta + azimuth[num_beams] + elevation[num_beams] (each float).
  cur = AlignUp8(cur + sizeof(LidarMeta) + 2ull * static_cast<U64>(num_beams) * 4ull);

  h.total_bytes = cur;
}

}  // namespace IgeekTrace
}  // namespace iGeek

#endif  // _iGeekIgeekTraceHPP
