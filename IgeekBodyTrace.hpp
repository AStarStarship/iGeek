// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekIgeekBodyTraceHPP
#define _iGeekIgeekBodyTraceHPP

// IgeekBodyTrace.hpp — single shared binary trace contract for articulated
// humanoid / MuJoCo body rollouts (magic "IGKB"). A SIBLING of
// IgeekTrace.hpp (the locked drone "IGKT" schema); that header is NOT modified.
//
// Unlike the drone trace (which stores 6-DoF body state + LiDAR rays), this
// format stores WORLD-SPACE GEOM POSES directly, one GeomPose per MuJoCo geom
// per frame, plus an optional translucent "ghost" target skeleton. The C++
// WebGL2 widget does ZERO forward kinematics and ZERO XML parsing: it draws
// whatever geom set the header describes, so the SAME widget renders
// humanoid.xml, balls/props, a mini self-assembled copy, or crowd scenes.
//
// One flat, mmap-able, little-endian byte layout read/written identically by:
//   * Python (numpy fixed-width dtypes / `igkb_dump.py`),
//   * native C++  (g++ 14.2, x86_64),
//   * WASM         (em++ 6.0.13, wasm32),
//   * the C++ WebGL2 inspector widget (IgeekHumanoidWebGL.cpp).
//
// CROSS-ABI INVARIANTS (identical contract to IgeekTrace.hpp):
//   * ONLY fixed-width scalar types inside serialized structs:
//       uint8_t, uint16_t, uint32_t, uint64_t, int32_t, float.
//     NEVER size_t, long, bool, or pointers.
//   * Every struct is alignas(8), a multiple of 8 bytes, with EXPLICIT
//     padding fields — no compiler-inserted padding, so sizeof() and
//     offsetof() are identical on x86_64 and wasm32.
//   * All section offsets are uint64_t and 8-byte aligned (AlignUp8).
//   * Quaternions are WXYZ (scalar-first), matching MuJoCo's qpos wxyz and
//     the IgeekTrace.hpp FrameRecord convention.
//
// Every POD carries static_assert(sizeof == N) + offsetof checks; compile this
// header under BOTH g++ and em++ and both must pass with zero field mismatch.

#include <cstdint>
#include <cstddef>   // offsetof / size_t (compile-time checks only, never in a struct)

namespace iGeek {
namespace IgeekBodyTrace {

using U8  = uint8_t;
using U16 = uint16_t;
using U32 = uint32_t;
using U64 = uint64_t;
using I32 = int32_t;
using F32 = float;

static_assert(sizeof(U8) == 1 && sizeof(U16) == 2 && sizeof(U32) == 4, "wire int ABI");
static_assert(sizeof(U64) == 8 && sizeof(I32) == 4 && sizeof(F32) == 4, "wire 64/32 ABI");

// File magic + version. Magic is "IGKB" laid into a little-endian uint32:
//   'I'=0x49 'G'=0x47 'K'=0x4B 'B'=0x42  ->  u32 = 0x424B4749
static constexpr U32 kMagicIGKB   = 0x424B4749u;
static constexpr U32 kVersionIGKB = 1u;

// GeomType — the render primitives the widget must draw. Values are the
// IgeekBodyTrace contract (NOT MuJoCo's mjtGeom enum); the Python writer maps
// MuJoCo geom types onto these. CAPSULE is a cylinder of radius size0 and
// cylinder half-length size1 with hemisphere caps of radius size0, centered at
// the geom pose origin and oriented with its cylindrical axis along +Z local.
enum GeomType : U32 {
  kGeomPlane    = 0u,   // infinite ground plane (size unused; rgba used)
  kGeomSphere   = 1u,   // sphere, radius = size0
  kGeomCapsule  = 2u,   // capsule, radius = size0, cylinder half-length = size1
  kGeomBox      = 3u,   // box, half-extents = (size0, size1, size2)
  kGeomCylinder = 4u,   // cylinder, radius = size0, half-length = size1
};

// 1. BodyTraceHeader — fixed 192 bytes (24 * 8). All uint64 offsets are placed
//    at 8-byte-aligned addresses by construction; no hidden padding.
struct alignas(8) BodyTraceHeader {
  U32 magic;                     //  0  kMagicIGKB
  U32 version;                   //  4  kVersionIGKB
  U32 flags;                     //  8  reserved (0)
  U32 num_frames;                // 12  length of FrameMeta[] / per-frame GeomPose blocks

  U32 num_geoms;                 // 16  length of GeomDesc[]
  U32 has_ghost;                 // 20  0/1: is there a GhostPose[] block after GeomPose[]?
  U32 num_behaviors;             // 24  length of BehaviorLabel[] table
  U32 pad0;                      // 28  reserved (0)

  F32 dt;                        // 32  seconds per frame
  F32 tracking_err_max;          // 36  peak per-frame tracking error across the run (rad)
  U32 pad1;                      // 40  reserved (0)
  U32 pad2;                      // 44  reserved (0)

  char run_tag[48];              // 48 .. 96
  char model_name[48];           // 96 .. 144

  U64 off_geom_desc;             // 144
  U64 off_behavior_table;        // 152
  U64 off_frame_meta;            // 160
  U64 off_geom_pose;             // 168  GeomPose[num_frames * num_geoms] (physics body)
  U64 off_ghost_pose;            // 176  GeomPose[num_frames * num_geoms] (target, only if has_ghost)
  U64 total_bytes;               // 184
};                               // 192 bytes
static_assert(sizeof(BodyTraceHeader) == 192, "BodyTraceHeader must be 192 bytes");
static_assert(offsetof(BodyTraceHeader, num_frames)    == 12, "num_frames layout");
static_assert(offsetof(BodyTraceHeader, num_geoms)     == 16, "num_geoms layout");
static_assert(offsetof(BodyTraceHeader, has_ghost)     == 20, "has_ghost layout");
static_assert(offsetof(BodyTraceHeader, dt)            == 32, "dt layout");
static_assert(offsetof(BodyTraceHeader, run_tag)       == 48, "run_tag layout");
static_assert(offsetof(BodyTraceHeader, model_name)     == 96, "model_name layout");
static_assert(offsetof(BodyTraceHeader, off_geom_desc)      == 144, "off_geom_desc 8-aligned");
static_assert(offsetof(BodyTraceHeader, off_behavior_table) == 152, "off_behavior_table 8-aligned");
static_assert(offsetof(BodyTraceHeader, off_frame_meta)     == 160, "off_frame_meta 8-aligned");
static_assert(offsetof(BodyTraceHeader, off_geom_pose)      == 168, "off_geom_pose 8-aligned");
static_assert(offsetof(BodyTraceHeader, off_ghost_pose)     == 176, "off_ghost_pose 8-aligned");
static_assert(offsetof(BodyTraceHeader, total_bytes)        == 184, "total_bytes 8-aligned");

// 2. GeomDesc — fixed 48 bytes (6 * 8). One render primitive. rgba is straight
//    MuJoCo geom_rgba (0..1 floats). body_id is the MuJoCo body index.
struct alignas(8) GeomDesc {
  U32 geom_type;                 //  0  GeomType
  U32 body_id;                   //  4  MuJoCo body index (reference only)
  F32 size0;                     //  8  radius (sphere/capsule/cylinder) or half-x (box)
  F32 size1;                     // 12  half-length (capsule/cylinder) or half-y (box)
  F32 size2;                     // 16  half-z (box); 0 otherwise
  F32 rgba_r, rgba_g, rgba_b, rgba_a; // 20,24,28,32 straight geom_rgba
  U32 pad0;                      // 36  reserved (0)
  U32 pad1;                      // 40  reserved (0)
  U32 pad2;                      // 44  reserved (0)
};                               // 48 bytes
static_assert(sizeof(GeomDesc) == 48, "GeomDesc must be 48 bytes");
static_assert(offsetof(GeomDesc, geom_type) == 0 && offsetof(GeomDesc, body_id) == 4,
              "GeomDesc head layout");
static_assert(offsetof(GeomDesc, size0) == 8 && offsetof(GeomDesc, rgba_r) == 20,
              "GeomDesc size/rgba layout");

// 3. BehaviorLabel — fixed 48 bytes (6 * 8). Named behavior segments.
struct alignas(8) BehaviorLabel {
  char name[32];                 //  0 .. 32  ASCII, NUL-terminated
  U32 id;                        // 32  behavior id (matches FrameMeta.behavior_id)
  U32 pad0;                      // 36  reserved (0)
  U32 pad1;                      // 40  reserved (0)
  U32 pad2;                      // 44  reserved (0)
};                               // 48 bytes
static_assert(sizeof(BehaviorLabel) == 48, "BehaviorLabel must be 48 bytes");
static_assert(offsetof(BehaviorLabel, name) == 0 && offsetof(BehaviorLabel, id) == 32,
              "BehaviorLabel layout");

// 4. FrameMeta — fixed 32 bytes (4 * 8). Per-frame scalar state + whole-body
//    COM (world) + tracking error (rad, RMS over joints this frame).
struct alignas(8) FrameMeta {
  F32 t;                         //  0  seconds
  U32 behavior_id;               //  4  index into behavior table
  U32 contact_flags;             //  8  bitmask (bit0 = any contact, bit1 = left foot, bit2 = right foot)
  U32 pad0;                      // 12  reserved (0)
  F32 com_x, com_y, com_z;       // 16,20,24  whole-body COM (world, m)
  F32 tracking_err;              // 28  RMS joint tracking error this frame (rad)
};                               // 32 bytes
static_assert(sizeof(FrameMeta) == 32, "FrameMeta must be 32 bytes");
static_assert(offsetof(FrameMeta, behavior_id) == 4 && offsetof(FrameMeta, com_x) == 16,
              "FrameMeta layout");
static_assert(offsetof(FrameMeta, tracking_err) == 28, "FrameMeta tracking_err layout");

// 5. GeomPose — fixed 32 bytes (4 * 8). World position + WXYZ orientation of
//    one geom. This is the per-frame body of the trace: GeomPose[num_frames *
//    num_geoms] for the physics body, and an identical block for the ghost.
struct alignas(8) GeomPose {
  F32 pos_x, pos_y, pos_z;       //  0,4,8  world position (m)
  F32 quat_w, quat_x, quat_y, quat_z; // 12,16,20,24  world orientation [w,x,y,z]
  U32 pad0;                      // 28  reserved (0)
};                               // 32 bytes
static_assert(sizeof(GeomPose) == 32, "GeomPose must be 32 bytes");
static_assert(offsetof(GeomPose, pos_x) == 0 && offsetof(GeomPose, quat_w) == 12,
              "GeomPose pose layout");

// Layout helper — single source of truth for offsets + total size. Mirrors
// IgeekTrace.hpp TraceComputeLayout().
inline U64 AlignUp8(U64 n) noexcept { return (n + 7ull) & ~7ull; }

inline void BodyComputeLayout(U32 num_frames, U32 num_geoms, U32 has_ghost,
                              U32 num_behaviors, BodyTraceHeader& h) noexcept {
  h.magic          = kMagicIGKB;
  h.version        = kVersionIGKB;
  h.flags          = 0u;
  h.num_frames     = num_frames;
  h.num_geoms      = num_geoms;
  h.has_ghost      = has_ghost;
  h.num_behaviors  = num_behaviors;

  U64 cur = sizeof(BodyTraceHeader);
  h.off_geom_desc = cur;
  cur = AlignUp8(cur + static_cast<U64>(num_geoms) * sizeof(GeomDesc));

  h.off_behavior_table = cur;
  cur = AlignUp8(cur + static_cast<U64>(num_behaviors) * sizeof(BehaviorLabel));

  h.off_frame_meta = cur;
  cur = AlignUp8(cur + static_cast<U64>(num_frames) * sizeof(FrameMeta));

  h.off_geom_pose = cur;
  cur = AlignUp8(cur + static_cast<U64>(num_frames) * static_cast<U64>(num_geoms) * sizeof(GeomPose));

  h.off_ghost_pose = cur;
  if (has_ghost) {
    cur = AlignUp8(cur + static_cast<U64>(num_frames) * static_cast<U64>(num_geoms) * sizeof(GeomPose));
  }

  h.total_bytes = cur;
}

}  // namespace IgeekBodyTrace
}  // namespace iGeek

#endif  // _iGeekIgeekBodyTraceHPP
