// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekArmWorldKinematicsHXX
#define _iGeekArmWorldKinematicsHXX
#include "ArmWorld.h"
#if _Seam >= _iGeekArmWorldCore
namespace iGeek {
using namespace ::_;
using namespace ::CTK;

/* Standard (distal) DH parameters of the UR5e-class chain: d, a, alpha. */
enum { ArmDhColumns = 3 };
static const FPD ArmDhTable[ArmWorldJoints][ArmDhColumns] = {
    {0.1625, 0.0,       1.5707963267948966},
    {0.0,    -0.425,    0.0},
    {0.0,    -0.39225,  0.0},
    {0.1333, 0.0,       1.5707963267948966},
    {0.0996, 0.0,      -1.5707963267948966},
    {0.0,    0.0,       0.0}};

/* Row-major 4x4 helper: R = A * B. */
static inline void ArmMat4Mul(const FPD A[16], const FPD B[16], FPD R[16]) {
  FPD C[16];
  for (ISC r = 0; r < 4; ++r) {
    for (ISC c = 0; c < 4; ++c) {
      FPD sum = 0;
      for (ISC k = 0; k < 4; ++k) sum += A[r * 4 + k] * B[k * 4 + c];
      C[r * 4 + c] = sum;
    }
  }
  for (ISC i = 0; i < 16; ++i) R[i] = C[i];
}

/* Row-major DH transform for joint i at angle theta. */
static inline void ArmDhMatrix(ISC i, FPD theta, FPD T[16]) {
  FPD d = ArmDhTable[i][0], a = ArmDhTable[i][1], alpha = ArmDhTable[i][2];
  FPD ct = cos(theta), st = sin(theta);
  FPD ca = cos(alpha), sa = sin(alpha);
  T[0] = ct;  T[1] = -st * ca; T[2] = st * sa; T[3] = a * ct;
  T[4] = st;  T[5] = ct * ca;  T[6] = -ct * sa; T[7] = a * st;
  T[8] = 0;   T[9] = sa;       T[10] = ca;      T[11] = d;
  T[12] = 0;  T[13] = 0;       T[14] = 0;       T[15] = 1;
}

/* Forward kinematics: pts[k] is the origin of the frame after joint k
   (pts[0] = base, pts[6] = tool tip). */
void ArmFk6(const FPD q[ArmWorldJoints], FPD pts[7][3]) {
  FPD T[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  pts[0][0] = T[3]; pts[0][1] = T[7]; pts[0][2] = T[11];
  for (ISC i = 0; i < ArmWorldJoints; ++i) {
    FPD Ti[16];
    ArmDhMatrix(i, q[i], Ti);
    ArmMat4Mul(T, Ti, T);
    pts[i + 1][0] = T[3]; pts[i + 1][1] = T[7]; pts[i + 1][2] = T[11];
  }
}

/* Tool tip position. */
void ArmTip6(const FPD q[ArmWorldJoints], FPD tip[3]) {
  FPD pts[7][3];
  ArmFk6(q, pts);
  tip[0] = pts[6][0]; tip[1] = pts[6][1]; tip[2] = pts[6][2];
}

/* Geometric Jacobian of the tip, joint-major: J[j][:] is the tip velocity
   for unit joint-j rate. Column j = z_j x (p_ee - p_j), with z_j the joint
   j axis and p_j its origin in the frame BEFORE the joint rotates. */
void ArmJacobian6(const FPD q[ArmWorldJoints], FPD J[ArmWorldJoints][3]) {
  FPD T[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  FPD axes[ArmWorldJoints][3], origins[ArmWorldJoints][3];
  for (ISC i = 0; i < ArmWorldJoints; ++i) {
    axes[i][0] = T[2]; axes[i][1] = T[6]; axes[i][2] = T[10];
    origins[i][0] = T[3]; origins[i][1] = T[7]; origins[i][2] = T[11];
    FPD Ti[16];
    ArmDhMatrix(i, q[i], Ti);
    ArmMat4Mul(T, Ti, T);
  }
  FPD p_ee[3] = {T[3], T[7], T[11]};
  for (ISC j = 0; j < ArmWorldJoints; ++j) {
    FPD rx = p_ee[0] - origins[j][0];
    FPD ry = p_ee[1] - origins[j][1];
    FPD rz = p_ee[2] - origins[j][2];
    J[j][0] = axes[j][1] * rz - axes[j][2] * ry;
    J[j][1] = axes[j][2] * rx - axes[j][0] * rz;
    J[j][2] = axes[j][0] * ry - axes[j][1] * rx;
  }
}

/* Capsule sub-samples: ArmWorldLinkSamples evenly spaced points per link.
   Sample s of link k sits at t = (s + 0.5) / ArmWorldLinkSamples. */
void ArmCapsulePoints6(const FPD pts[7][3],
                       FPD out[ArmWorldCapsulePoints][3]) {
  ISC n = ArmWorldLinkSamples;
  for (ISC k = 0; k < ArmWorldJoints; ++k) {
    for (ISC s = 0; s < n; ++s) {
      FPD t = (FPD(s) + 0.5) / FPD(n);
      ISC o = k * n + s;
      out[o][0] = pts[k][0] + (pts[k + 1][0] - pts[k][0]) * t;
      out[o][1] = pts[k][1] + (pts[k + 1][1] - pts[k][1]) * t;
      out[o][2] = pts[k][2] + (pts[k + 1][2] - pts[k][2]) * t;
    }
  }
}
} //< namespace iGeek
#endif
#endif
