// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekArmWorldSceneHXX
#define _iGeekArmWorldSceneHXX
#include "ArmWorld.h"
#if _Seam >= _iGeekArmWorldCore
namespace iGeek {
using namespace ::_;
using namespace ::CTK;

enum {
  ArmSceneCells = ArmWorldGrid * ArmWorldGrid * ArmWorldGrid,
  /* Seeded procedural archetypes. 0-3 train, 4-5 zero-shot held out. */
  ArmPillarForest = 0, ArmBeamTabletop = 1, ArmTwoShelfBin = 2,
  ArmWallDoorway = 3, ArmRingPortal = 4, ArmDynamicSweep = 5,
  ArmSceneArchetypes = 6
};

/* One voxel scene: occupancy, exact signed distance, and the sampled
   gradient of the distance field (central differences at build time). */
struct ArmScene {
  FPD occ[ArmSceneCells] = {};        //< 1 solid, 0 empty.
  FPD sdf[ArmSceneCells] = {};        //< Signed distance, m (+ outside).
  FPD grad[3][ArmSceneCells] = {};    //< d SDF / d x, y, z (m/m).
};

/* xorshift64* step shared by the procedural generators. */
static inline IUD ArmNextRandom(IUD& state) {
  state ^= state << 13;
  state ^= state >> 7;
  state ^= state << 17;
  return state;
}
/* Uniform [0, 1) from the generator. */
static inline FPD ArmUnitRandom(IUD& state) {
  return FPD(ArmNextRandom(state) >> 11) * (1.0 / 9007199254740992.0);
}

/* Cell-centre world coordinate along one axis. */
static inline FPD ArmCellCenter(ISC i) {
  return (FPD(i) + 0.5) * ArmWorldDelta - ArmWorldCube / 2;
}

/* Stamp an axis-aligned box: cells whose centre lies within half extents. */
static void ArmStampBox(ArmScene& scene, const FPD c[3], const FPD half[3]) {
  for (ISC x = 0; x < ArmWorldGrid; ++x) {
    FPD cx = ArmCellCenter(x);
    if (Absolute(cx - c[0]) > half[0]) continue;
    for (ISC y = 0; y < ArmWorldGrid; ++y) {
      FPD cy = ArmCellCenter(y);
      if (Absolute(cy - c[1]) > half[1]) continue;
      for (ISC z = 0; z < ArmWorldGrid; ++z) {
        FPD cz = ArmCellCenter(z);
        if (Absolute(cz - c[2]) > half[2]) continue;
        scene.occ[(x * ArmWorldGrid + y) * ArmWorldGrid + z] = 1;
      }
    }
  }
}

/* Exact 1-D squared Euclidean distance transform, brute force over 32
   samples (n^2 << one SDF build). f is the input cost line. */
static void ArmEdtLine(const FPD* f, FPD* out) {
  for (ISC q = 0; q < ArmWorldGrid; ++q) {
    FPD best = f[0] + FPD(q) * q;
    for (ISC j = 1; j < ArmWorldGrid; ++j) {
      FPD d = FPD(q - j);
      FPD v = f[j] + d * d;
      if (v < best) best = v;
    }
    out[q] = best;
  }
}

/* Exact separable 3-D squared distance transform of a binary mask. */
static void ArmEdt3D(const FPD* mask, FPD* out) {
  FPD line[ArmWorldGrid];
  FPD tmp[ArmSceneCells];
  /* X pass. */
  for (ISC y = 0; y < ArmWorldGrid; ++y) {
    for (ISC z = 0; z < ArmWorldGrid; ++z) {
      for (ISC x = 0; x < ArmWorldGrid; ++x)
        line[x] = mask[(x * ArmWorldGrid + y) * ArmWorldGrid + z];
      FPD d[ArmWorldGrid];
      ArmEdtLine(line, d);
      for (ISC x = 0; x < ArmWorldGrid; ++x)
        tmp[(x * ArmWorldGrid + y) * ArmWorldGrid + z] = d[x];
    }
  }
  /* Y pass. */
  for (ISC x = 0; x < ArmWorldGrid; ++x) {
    for (ISC z = 0; z < ArmWorldGrid; ++z) {
      for (ISC y = 0; y < ArmWorldGrid; ++y)
        line[y] = tmp[(x * ArmWorldGrid + y) * ArmWorldGrid + z];
      FPD d[ArmWorldGrid];
      ArmEdtLine(line, d);
      for (ISC y = 0; y < ArmWorldGrid; ++y)
        out[(x * ArmWorldGrid + y) * ArmWorldGrid + z] = d[y];
    }
  }
  /* Z pass. */
  for (ISC x = 0; x < ArmWorldGrid; ++x) {
    for (ISC y = 0; y < ArmWorldGrid; ++y) {
      for (ISC z = 0; z < ArmWorldGrid; ++z)
        line[z] = out[(x * ArmWorldGrid + y) * ArmWorldGrid + z];
      FPD d[ArmWorldGrid];
      ArmEdtLine(line, d);
      for (ISC z = 0; z < ArmWorldGrid; ++z)
        out[(x * ArmWorldGrid + y) * ArmWorldGrid + z] = d[z];
    }
  }
}

/* Fill sdf and grad from occupancy. sdf = -dist(empty) inside,
   +dist(solid) outside, in metres. */
static void ArmSceneFinish(ArmScene& scene) {
  /* EDT finds distance to the nearest ZERO cell, so each pass puts 0 on the
     target set and a large cost everywhere else. */
  const FPD far_cost = 1e12;
  FPD to_solid[ArmSceneCells], to_empty[ArmSceneCells];
  for (ISC i = 0; i < ArmSceneCells; ++i) {
    to_solid[i] = scene.occ[i] > 0 ? 0 : far_cost;
    to_empty[i] = scene.occ[i] > 0 ? far_cost : 0;
  }
  FPD d_out[ArmSceneCells], d_in[ArmSceneCells];
  ArmEdt3D(to_solid, d_out);
  ArmEdt3D(to_empty, d_in);
  for (ISC i = 0; i < ArmSceneCells; ++i) {
    FPD outside_dist = SquareRoot(d_out[i]) * ArmWorldDelta;
    FPD inside_dist = SquareRoot(d_in[i]) * ArmWorldDelta;
    scene.sdf[i] = scene.occ[i] ? -inside_dist : outside_dist;
  }
  /* Central-difference gradient on the grid, edge-replicated. */
  static const ISC stride[3] = {
      ArmWorldGrid * ArmWorldGrid, ArmWorldGrid, 1};
  for (ISC x = 0; x < ArmWorldGrid; ++x) {
    for (ISC y = 0; y < ArmWorldGrid; ++y) {
      for (ISC z = 0; z < ArmWorldGrid; ++z) {
        ISC i = (x * ArmWorldGrid + y) * ArmWorldGrid + z;
        ISC idx[3] = {x, y, z};
        for (ISC a = 0; a < 3; ++a) {
          ISC lo = idx[a] > 0 ? i - stride[a] : i;
          ISC hi = idx[a] < ArmWorldGrid - 1 ? i + stride[a] : i;
          scene.grad[a][i] =
              (scene.sdf[hi] - scene.sdf[lo]) / (2 * ArmWorldDelta);
        }
      }
    }
  }
}

/* Deterministic procedural scene build for an archetype and seed. */
void ArmSceneBuild(ArmScene& scene, ISC archetype, IUD seed) {
  for (ISC i = 0; i < ArmSceneCells; ++i) scene.occ[i] = 0;
  IUD rng = seed * 1000 + IUD(archetype) + 0x9E3779B97F4A7C15ull;
  FPD c[3], half[3];
  if (archetype == ArmPillarForest) {
    for (ISC p = 0; p < 14; ++p) {
      FPD x = ArmUnitRandom(rng) * 1.2 - 0.6;
      FPD z = ArmUnitRandom(rng) * 1.2 - 0.6;
      FPD h = 0.3 + ArmUnitRandom(rng) * 0.5;
      c[0] = x; c[1] = h / 2; c[2] = z;
      half[0] = 0.06; half[1] = h / 2; half[2] = 0.06;
      ArmStampBox(scene, c, half);
    }
  } else if (archetype == ArmBeamTabletop) {
    c[0] = 0; c[1] = 0.4; c[2] = 0;
    half[0] = 0.7; half[1] = 0.03; half[2] = 0.35;
    ArmStampBox(scene, c, half);
    for (ISC s = -1; s <= 1; s += 2) {
      c[0] = FPD(s) * 0.6; c[1] = 0.2; c[2] = 0;
      half[0] = 0.03; half[1] = 0.2; half[2] = 0.3;
      ArmStampBox(scene, c, half);
    }
    c[0] = 0; c[1] = 0.75; c[2] = 0;
    half[0] = 0.5; half[1] = 0.04; half[2] = 0.05;
    ArmStampBox(scene, c, half);
  } else if (archetype == ArmTwoShelfBin) {
    c[0] = 0; c[1] = 0.35; c[2] = -0.3;
    half[0] = 0.6; half[1] = 0.03; half[2] = 0.25;
    ArmStampBox(scene, c, half);
    c[0] = 0; c[1] = 0.75; c[2] = 0.3;
    half[0] = 0.6; half[1] = 0.03; half[2] = 0.25;
    ArmStampBox(scene, c, half);
    c[0] = -0.55; c[1] = 0.55; c[2] = 0;
    half[0] = 0.03; half[1] = 0.5; half[2] = 0.5;
    ArmStampBox(scene, c, half);
    c[0] = 0.2; c[1] = 0.5; c[2] = -0.3;
    half[0] = 0.08; half[1] = 0.1; half[2] = 0.08;
    ArmStampBox(scene, c, half);
    c[0] = -0.2; c[1] = 0.85; c[2] = 0.3;
    half[0] = 0.08; half[1] = 0.1; half[2] = 0.08;
    ArmStampBox(scene, c, half);
  } else if (archetype == ArmWallDoorway) {
    c[0] = 0; c[1] = 0.5; c[2] = 0;
    half[0] = 0.8; half[1] = 0.5; half[2] = 0.04;
    ArmStampBox(scene, c, half);
    for (ISC x = 0; x < ArmWorldGrid; ++x) {
      FPD cx = ArmCellCenter(x);
      for (ISC y = 0; y < ArmWorldGrid; ++y) {
        FPD cy = ArmCellCenter(y);
        for (ISC z = 0; z < ArmWorldGrid; ++z) {
          FPD cz = ArmCellCenter(z);
          if (Absolute(cx) <= 0.15 && Absolute(cz) <= 0.05 && cy <= 0.55)
            scene.occ[(x * ArmWorldGrid + y) * ArmWorldGrid + z] = 0;
        }
      }
    }
  } else if (archetype == ArmRingPortal) {
    /* Vertical torus at z = 0.2, ring radius 0.35, tube radius 0.07. */
    for (ISC x = 0; x < ArmWorldGrid; ++x) {
      FPD cx = ArmCellCenter(x);
      for (ISC y = 0; y < ArmWorldGrid; ++y) {
        FPD cy = ArmCellCenter(y);
        FPD radial = SquareRoot(cx * cx + cy * cy) - 0.35;
        for (ISC z = 0; z < ArmWorldGrid; ++z) {
          FPD dz = ArmCellCenter(z) - 0.2;
          if (radial * radial + dz * dz <= 0.07 * 0.07)
            scene.occ[(x * ArmWorldGrid + y) * ArmWorldGrid + z] = 1;
        }
      }
    }
  } else { /* ArmDynamicSweep: static snapshot; motion is an eval-time layer. */
    c[0] = -0.5; c[1] = 0.5; c[2] = 0;
    half[0] = 0.05; half[1] = 0.5; half[2] = 0.5;
    ArmStampBox(scene, c, half);
    c[0] = 0.5; c[1] = 0.5; c[2] = 0;
    half[0] = 0.05; half[1] = 0.5; half[2] = 0.5;
    ArmStampBox(scene, c, half);
  }
  ArmSceneFinish(scene);
}

/* Trilinear sample of the SDF and (optionally) its gradient at a world
   point. Points outside the cube clamp to the boundary. */
FPD ArmSdfSample(const ArmScene& scene, const FPD p[3], FPD grad[3]) {
  FPD f[3];
  for (ISC a = 0; a < 3; ++a) {
    f[a] = (p[a] + ArmWorldCube / 2) / ArmWorldDelta - 0.5;
    if (f[a] < 0) f[a] = 0;
    FPD hi = FPD(ArmWorldGrid - 1);
    if (f[a] > hi) f[a] = hi;
  }
  ISC i0[3];
  FPD t[3];
  for (ISC a = 0; a < 3; ++a) {
    i0[a] = ISC(f[a]);
    if (i0[a] > ArmWorldGrid - 2) i0[a] = ArmWorldGrid - 2;
    t[a] = f[a] - FPD(i0[a]);
    if (t[a] < 0) t[a] = 0;
    if (t[a] > 1) t[a] = 1;
  }
  ISC i1[3] = {i0[0] + 1, i0[1] + 1, i0[2] + 1};
  FPD w[8];
  ISC idx[8];
  ISC n = 0;
  for (ISC dx = 0; dx < 2; ++dx) {
    for (ISC dy = 0; dy < 2; ++dy) {
      for (ISC dz = 0; dz < 2; ++dz) {
        ISC x = dx ? i1[0] : i0[0];
        ISC y = dy ? i1[1] : i0[1];
        ISC z = dz ? i1[2] : i0[2];
        idx[n] = (x * ArmWorldGrid + y) * ArmWorldGrid + z;
        w[n] = (dx ? t[0] : 1 - t[0]) * (dy ? t[1] : 1 - t[1]) *
               (dz ? t[2] : 1 - t[2]);
        ++n;
      }
    }
  }
  FPD sdf = 0;
  for (ISC i = 0; i < 8; ++i) sdf += w[i] * scene.sdf[idx[i]];
  if (grad) {
    for (ISC a = 0; a < 3; ++a) {
      grad[a] = 0;
      for (ISC i = 0; i < 8; ++i) grad[a] += w[i] * scene.grad[a][idx[i]];
    }
  }
  return sdf;
}

/* FNV-1a over the occupancy grid: deterministic scene fingerprint. */
IUD ArmSceneHash(const ArmScene& scene) {
  IUD h = 0xCBF29CE484222325ull;
  for (ISC i = 0; i < ArmSceneCells; ++i) {
    h ^= scene.occ[i] > 0 ? 1 : 0;
    h *= 0x100000001B3ull;
  }
  return h;
}
} //< namespace iGeek
#endif
#endif
