// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekArmWorldPlantHXX
#define _iGeekArmWorldPlantHXX
#include "ArmWorld.h"
#include "ArmWorldKinematics.hxx"
#if _Seam >= _iGeekArmWorldCore
namespace iGeek {
using namespace ::_;
using namespace ::CTK;

/* Dense 6x6 solve with partial pivoting. Returns false on a singular
   matrix (leaves x untouched). */
static BOL ArmSolveLinear(const FPD A_in[36], const FPD b[6], FPD x[6]) {
  FPD A[36];
  for (ISC i = 0; i < 36; ++i) A[i] = A_in[i];
  FPD rhs[6];
  for (ISC i = 0; i < 6; ++i) rhs[i] = b[i];
  for (ISC col = 0; col < 6; ++col) {
    ISC pivot = col;
    FPD best = Absolute(A[col * 6 + col]);
    for (ISC r = col + 1; r < 6; ++r) {
      FPD v = Absolute(A[r * 6 + col]);
      if (v > best) { best = v; pivot = r; }
    }
    if (!IsFinite(best) || best < 1e-12) return false;
    if (pivot != col) {
      for (ISC c = 0; c < 6; ++c) {
        FPD t = A[col * 6 + c];
        A[col * 6 + c] = A[pivot * 6 + c];
        A[pivot * 6 + c] = t;
      }
      FPD t = rhs[col]; rhs[col] = rhs[pivot]; rhs[pivot] = t;
    }
    FPD diag = A[col * 6 + col];
    for (ISC r = col + 1; r < 6; ++r) {
      FPD factor = A[r * 6 + col] / diag;
      if (factor == 0) continue;
      for (ISC c = col; c < 6; ++c) A[r * 6 + c] -= factor * A[col * 6 + c];
      rhs[r] -= factor * rhs[col];
    }
  }
  for (ISC r = 5; r >= 0; --r) {
    FPD sum = rhs[r];
    for (ISC c = r + 1; c < 6; ++c) sum -= A[r * 6 + c] * x[c];
    x[r] = sum / A[r * 6 + r];
    if (!IsFinite(x[r])) return false;
  }
  return true;
}

/* Joint axes/origins in world coordinates (pre-rotation frames), plus the
   current tip position. Shared by the mass matrix and gravity terms. */
static void ArmJointFrames(const FPD q[ArmWorldJoints],
                           FPD axes[ArmWorldJoints][3],
                           FPD origins[ArmWorldJoints][3], FPD tip[3]) {
  FPD T[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  for (ISC i = 0; i < ArmWorldJoints; ++i) {
    axes[i][0] = T[2]; axes[i][1] = T[6]; axes[i][2] = T[10];
    origins[i][0] = T[3]; origins[i][1] = T[7]; origins[i][2] = T[11];
    FPD Ti[16];
    ArmDhMatrix(i, q[i], Ti);
    ArmMat4Mul(T, Ti, T);
  }
  tip[0] = T[3]; tip[1] = T[7]; tip[2] = T[11];
}

/* Rigid-body mass matrix via composite link Jacobians: each link is a point
   mass at its COM plus a scalar COM spin inertia. M is symmetric PD. */
void ArmMassMatrix6(const FPD q[ArmWorldJoints], const ArmParams6D& p,
                    FPD M[ArmWorldJoints * ArmWorldJoints]) {
  FPD pts[7][3];
  ArmFk6(q, pts);
  FPD axes[ArmWorldJoints][3], origins[ArmWorldJoints][3], tip[3];
  ArmJointFrames(q, axes, origins, tip);
  for (ISC i = 0; i < 36; ++i) M[i] = 0;
  for (ISC link = 0; link < ArmWorldJoints; ++link) {
    FPD com[3] = {
        (pts[link][0] + pts[link + 1][0]) / 2,
        (pts[link][1] + pts[link + 1][1]) / 2,
        (pts[link][2] + pts[link + 1][2]) / 2};
    FPD Jv[ArmWorldJoints][3];
    FPD Jw[ArmWorldJoints][3];
    for (ISC j = 0; j < ArmWorldJoints; ++j) {
      if (j <= link) {
        FPD rx = com[0] - origins[j][0];
        FPD ry = com[1] - origins[j][1];
        FPD rz = com[2] - origins[j][2];
        Jv[j][0] = axes[j][1] * rz - axes[j][2] * ry;
        Jv[j][1] = axes[j][2] * rx - axes[j][0] * rz;
        Jv[j][2] = axes[j][0] * ry - axes[j][1] * rx;
        Jw[j][0] = axes[j][0];
        Jw[j][1] = axes[j][1];
        Jw[j][2] = axes[j][2];
      } else {
        Jv[j][0] = Jv[j][1] = Jv[j][2] = 0;
        Jw[j][0] = Jw[j][1] = Jw[j][2] = 0;
      }
    }
    for (ISC a = 0; a < ArmWorldJoints; ++a) {
      for (ISC b = 0; b < ArmWorldJoints; ++b) {
        FPD v = p.mass[link] * (Jv[a][0] * Jv[b][0] + Jv[a][1] * Jv[b][1] +
                                Jv[a][2] * Jv[b][2]);
        v += p.inertia[link] * (Jw[a][0] * Jw[b][0] + Jw[a][1] * Jw[b][1] +
                                Jw[a][2] * Jw[b][2]);
        M[a * 6 + b] += v;
      }
    }
  }
}

/* Generalized gravity torque, g_i = sum_link m_link Jv_link_i . (0,0,-g). */
void ArmGravity6(const FPD q[ArmWorldJoints], const ArmParams6D& p,
                 FPD gravity[ArmWorldJoints]) {
  FPD pts[7][3];
  ArmFk6(q, pts);
  FPD axes[ArmWorldJoints][3], origins[ArmWorldJoints][3], tip[3];
  ArmJointFrames(q, axes, origins, tip);
  for (ISC i = 0; i < ArmWorldJoints; ++i) gravity[i] = 0;
  for (ISC link = 0; link < ArmWorldJoints; ++link) {
    FPD com[3] = {
        (pts[link][0] + pts[link + 1][0]) / 2,
        (pts[link][1] + pts[link + 1][1]) / 2,
        (pts[link][2] + pts[link + 1][2]) / 2};
    for (ISC j = 0; j <= link && j < ArmWorldJoints; ++j) {
      FPD rx = com[0] - origins[j][0];
      FPD ry = com[1] - origins[j][1];
      FPD rz = com[2] - origins[j][2];
      FPD jvx = axes[j][1] * rz - axes[j][2] * ry;
      FPD jvy = axes[j][2] * rx - axes[j][0] * rz;
      FPD jvz = axes[j][0] * ry - axes[j][1] * rx;
      gravity[j] += p.mass[link] * (-ArmWorldGravity) * jvz;
    }
  }
}

/* C(q,qd) qd via central differences of the mass matrix:
   C qd = Mdot qd - 0.5 d(qd^T M qd)/dq. Declared numerical method. */
void ArmCoriolis6(const FPD q[ArmWorldJoints], const FPD qd[ArmWorldJoints],
                  const ArmParams6D& p, FPD c[ArmWorldJoints]) {
  const FPD h = 1e-6;
  FPD dM[ArmWorldJoints][36];
  for (ISC j = 0; j < ArmWorldJoints; ++j) {
    FPD qp[ArmWorldJoints], qm[ArmWorldJoints];
    for (ISC i = 0; i < ArmWorldJoints; ++i) { qp[i] = q[i]; qm[i] = q[i]; }
    qp[j] += h; qm[j] -= h;
    FPD Mp[36], Mm[36];
    ArmMassMatrix6(qp, p, Mp);
    ArmMassMatrix6(qm, p, Mm);
    for (ISC i = 0; i < 36; ++i) dM[j][i] = (Mp[i] - Mm[i]) / (2 * h);
  }
  FPD M[36];
  ArmMassMatrix6(q, p, M);
  for (ISC i = 0; i < ArmWorldJoints; ++i) {
    FPD cdot_qd = 0;
    for (ISC l = 0; l < ArmWorldJoints; ++l) {
      FPD cdot_il = 0;
      for (ISC j = 0; j < ArmWorldJoints; ++j)
        cdot_il += dM[j][i * 6 + l] * qd[j];
      cdot_qd += cdot_il * qd[l];
    }
    FPD quadratic = 0;
    for (ISC a = 0; a < ArmWorldJoints; ++a)
      for (ISC b = 0; b < ArmWorldJoints; ++b)
        quadratic += dM[i][a * 6 + b] * qd[a] * qd[b];
    c[i] = cdot_qd - 0.5 * quadratic;
  }
}

/* True when parameters are positive and finite. */
BOL ArmParamsValid6(const ArmParams6D& p) {
  if (!IsFinite(p.dt) || p.dt <= 0 || p.dt > 0.05) return false;
  if (!IsFinite(p.clearance) || p.clearance < 0) return false;
  for (ISC i = 0; i < ArmWorldJoints; ++i) {
    if (!IsFinite(p.mass[i]) || p.mass[i] <= 0) return false;
    if (!IsFinite(p.inertia[i]) || p.inertia[i] <= 0) return false;
    if (!IsFinite(p.torque_limit[i]) || p.torque_limit[i] <= 0) return false;
    if (!IsFinite(p.velocity_limit[i]) || p.velocity_limit[i] <= 0) return false;
    if (!IsFinite(p.damping[i]) || p.damping[i] < 0) return false;
    if (!IsFinite(p.kp[i]) || p.kp[i] <= 0) return false;
    if (!IsFinite(p.kd[i]) || p.kd[i] < 0) return false;
  }
  return true;
}

/* True when every state field is finite and within the joint box. */
BOL ArmStateValid6(const TArmState6D& s) {
  FPD pi = ArmWorldPi;
  for (ISC i = 0; i < ArmWorldJoints; ++i) {
    if (!IsFinite(s.q[i]) || !IsFinite(s.qd[i])) return false;
    if (Absolute(s.q[i]) > pi + 1e-9) return false;
    if (Absolute(s.qd[i]) > 1e4) return false;
  }
  if (!IsFinite(s.time)) return false;
  for (ISC a = 0; a < 3; ++a)
    if (!IsFinite(s.tip[a])) return false;
  return true;
}

/* Substeps per 5 ms frame for the implicit-damping integrator. */
static const ISC ArmPlantSubsteps = 4;

/* Gravity convention: M qdd = tau - C qd + Q_g, Q_g = sum_l m_l Jv_l^T (0,0,-g). */

/* Raw-torque frame: (M + h D) qd' = M qd + h (tau - C qd + Q_g). */
BOL ArmPlantStep(TArmState6D& state, const TArmControl6D& control,
                 const ArmParams6D& params) {
  if (!ArmStateValid6(state) || !ArmParamsValid6(params)) return false;
  TArmControl6D clamped;
  for (ISC i = 0; i < ArmWorldJoints; ++i) {
    FPD limit = params.torque_limit[i];
    FPD tau = control.tau[i];
    if (!IsFinite(tau)) return false;
    if (tau > limit) tau = limit;
    if (tau < -limit) tau = -limit;
    clamped.tau[i] = tau;
  }
  FPD h = params.dt / ArmPlantSubsteps;
  TArmState6D s = state;
  for (ISC k = 0; k < ArmPlantSubsteps; ++k) {
    FPD M[36], c[ArmWorldJoints], g[ArmWorldJoints];
    ArmMassMatrix6(s.q, params, M);
    ArmCoriolis6(s.q, s.qd, params, c);
    ArmGravity6(s.q, params, g);
    FPD A[36], rhs[ArmWorldJoints], qd_next[ArmWorldJoints];
    for (ISC i = 0; i < ArmWorldJoints; ++i) {
      for (ISC j = 0; j < ArmWorldJoints; ++j)
        A[i * ArmWorldJoints + j] = M[i * ArmWorldJoints + j];
      A[i * ArmWorldJoints + i] += h * params.damping[i];
      FPD mv = 0;
      for (ISC j = 0; j < ArmWorldJoints; ++j) mv += M[i * ArmWorldJoints + j] * s.qd[j];
      rhs[i] = mv + h * (clamped.tau[i] - c[i] + g[i]);
      qd_next[i] = 0;
    }
    if (!ArmSolveLinear(A, rhs, qd_next)) return false;
    for (ISC i = 0; i < ArmWorldJoints; ++i) {
      FPD vmax = params.velocity_limit[i];
      FPD v = qd_next[i];
      if (!IsFinite(v)) return false;
      if (v > vmax) v = vmax;
      if (v < -vmax) v = -vmax;
      s.qd[i] = v;
      s.q[i] += h * v;
      FPD pi = ArmWorldPi;
      if (s.q[i] > pi) { s.q[i] = pi; if (s.qd[i] > 0) s.qd[i] = 0; }
      else if (s.q[i] < -pi) { s.q[i] = -pi; if (s.qd[i] < 0) s.qd[i] = 0; }
      if (!IsFinite(s.qd[i]) || !IsFinite(s.q[i])) return false;
    }
  }
  s.time += params.dt;
  ArmTip6(s.q, s.tip);
  if (!ArmStateValid6(s)) return false;
  state = s;
  return true;
}

/* Target-based frame with implicit PD (matches the Python plant):
   (M + h(Kd + D)) qd' = M qd + h(kp(target-q) - C qd + Q_g). */
BOL ArmPlantStepPd(TArmState6D& state, const FPD target[ArmWorldJoints],
                   const ArmParams6D& params) {
  if (!ArmStateValid6(state) || !ArmParamsValid6(params)) return false;
  for (ISC i = 0; i < ArmWorldJoints; ++i)
    if (!IsFinite(target[i])) return false;
  FPD h = params.dt / ArmPlantSubsteps;
  TArmState6D s = state;
  for (ISC k = 0; k < ArmPlantSubsteps; ++k) {
    FPD M[36], c[ArmWorldJoints], g[ArmWorldJoints];
    ArmMassMatrix6(s.q, params, M);
    ArmCoriolis6(s.q, s.qd, params, c);
    ArmGravity6(s.q, params, g);
    FPD A[36], rhs[ArmWorldJoints], qd_next[ArmWorldJoints];
    for (ISC i = 0; i < ArmWorldJoints; ++i) {
      FPD kp = params.kp[i], kd = params.kd[i];
      FPD dq = target[i] - s.q[i];
      FPD limit = params.torque_limit[i];
      FPD spring = kp * dq;
      if (spring > limit) spring = limit;
      if (spring < -limit) spring = -limit;
      for (ISC j = 0; j < ArmWorldJoints; ++j)
        A[i * ArmWorldJoints + j] = M[i * ArmWorldJoints + j];
      A[i * ArmWorldJoints + i] += h * (kd + params.damping[i]);
      FPD mv = 0;
      for (ISC j = 0; j < ArmWorldJoints; ++j) mv += M[i * ArmWorldJoints + j] * s.qd[j];
      rhs[i] = mv + h * (spring - c[i] + g[i]);
      qd_next[i] = 0;
    }
    if (!ArmSolveLinear(A, rhs, qd_next)) return false;
    for (ISC i = 0; i < ArmWorldJoints; ++i) {
      FPD vmax = params.velocity_limit[i];
      FPD v = qd_next[i];
      if (!IsFinite(v)) return false;
      if (v > vmax) v = vmax;
      if (v < -vmax) v = -vmax;
      s.qd[i] = v;
      s.q[i] += h * v;
      FPD pi = ArmWorldPi;
      if (s.q[i] > pi) { s.q[i] = pi; if (s.qd[i] > 0) s.qd[i] = 0; }
      else if (s.q[i] < -pi) { s.q[i] = -pi; if (s.qd[i] < 0) s.qd[i] = 0; }
      if (!IsFinite(s.qd[i]) || !IsFinite(s.q[i])) return false;
    }
  }
  s.time += params.dt;
  ArmTip6(s.q, s.tip);
  if (!ArmStateValid6(s)) return false;
  state = s;
  return true;
}

/* PD torque toward a joint target; ArmPlantStep clamps saturation. */
void ArmPdControl(const TArmState6D& state, const FPD target[ArmWorldJoints],
                  const ArmParams6D& params, TArmControl6D& control) {
  for (ISC i = 0; i < ArmWorldJoints; ++i)
    control.tau[i] = params.kp[i] * (target[i] - state.q[i]) -
                     params.kd[i] * state.qd[i];
}
} //< namespace iGeek
#endif
#endif
