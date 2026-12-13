// Copyright AStarship <https://astarship.net>.
// Quadrotor physics implementation.
//
// Chimera+: immutable → CamelCase, mutable → lower_snake_case.

#pragma once
#ifndef _iGeekDroneWorld2DPhysicsHXX
#define _iGeekDroneWorld2DPhysicsHXX
#include "DronePhysics.h"
#include "DroneParams.h"
#include "DroneState.h"
#include "DroneControl.h"
#include "../../CrabsTK/Math/Blas.h"
#if _Seam >= _iGeekDroneWorld2DCore
namespace iGeek {
using namespace CTK;

/* Convert Tait-Bryan ZYX (yaw-pitch-roll) to rotation matrix (row-major).
   R = Rz(yaw) * Ry(pitch) * Rx(roll), row-major so R[i][j] = world[i] component of body j. */
void TaitBryanToMat(FPD roll, FPD pitch, FPD yaw, FPD R[3][3]) {
  FPD sr = sin(roll), cr = cos(roll);
  FPD sp = sin(pitch), cp = cos(pitch);
  FPD sy = sin(yaw), cy = cos(yaw);
  R[0][0] = cp * cy;
  R[0][1] = cp * sy;
  R[0][2] = -sp;
  R[1][0] = sr * sp * cy - cr * sy;
  R[1][1] = sr * sp * sy + cr * cy;
  R[1][2] = sr * cp;
  R[2][0] = cr * sp * cy + sr * sy;
  R[2][1] = cr * sp * sy - sr * cy;
  R[2][2] = cr * cp;
}

/* Get the body-to-world thrust direction (body z-axis).
   Thrust is along body z; its world components are the third column of R. */
void DroneThrustDirection(FPD roll, FPD pitch, FPD yaw, FPD dir[3]) {
  FPD R[3][3];
  TaitBryanToMat(roll, pitch, yaw, R);
  dir[0] = R[0][2];  // x component of body z in world
  dir[1] = R[1][2];  // y component of body z in world
  dir[2] = R[2][2];  // z component of body z in world
}

/* Compute angular acceleration from torques and angular rates.
   dp/dt = I^{-1} * (tau - omega × (I * omega))
   With diagonal inertia: I = diag(Ixx, Iyy, Izz). */
void DroneAngularAccel(FPD Ixx, FPD Iyy, FPD Izz,
                       FPD p, FPD q, FPD r,
                       FPD tau_phi, FPD theta_tau, FPD psi_tau,
                       FPD dp[3]) {
  /* omega × (I*omega) = (q*r*(Izz-Iyy), r*p*(Ixx-Izz), p*q*(Iyy-Ixx) */
  dp[0] = (tau_phi - q * r * (Izz - Iyy)) / Ixx;
  dp[1] = (theta_tau - r * p * (Ixx - Izz)) / Iyy;
  dp[2] = (psi_tau - p * q * (Iyy - Ixx)) / Izz;
}

/* One RK4 integration frame: advance dt with bounded substeps.
   @return false for invalid inputs; state is updated. */
BOL DroneStep(DroneState& state, DroneParams& params,
              DroneControl& control) {
  if (!DroneParamsValid(params) || !DroneStateValid(state)) return false;
  FPD dt = params.dt;
  FPD half_step = params.half_step;
  /* Bounded RK4 substeps: count = ceil(dt / half_step), max 4096. */
  ISC count = ISC(dt / half_step);
  if (FPD(count) < dt / half_step) count++;
  if (count > ISC(4096)) count = ISC(4096);
  FPD h = dt / FPD(count);
  /* Physical constants. */
  FPD inv_m = 1.0 / params.mass;
  /* RK4 substeps: count * h == dt exactly. */
  for (ISC substep = 0; substep < count; ++substep) {
  /* k1 = h * f(state) at initial state. */
  FPD k1[13], k2[13], k3[13], k4[13];
  FPD thrust_dir[3];
  DroneThrustDirection(state.roll, state.pitch, state.yaw, thrust_dir);
  FPD F = control.thrust;
  /* k1[0..2] = h * d(position)/dt = h * velocity */
  k1[0] = h * state.vx;
  k1[1] = h * state.vy;
  k1[2] = h * state.vz;
  /* k1[3..5] = h * d(orientation)/dt = h * angular rates */
  k1[3] = h * state.wx;
  k1[4] = h * state.wy;
  k1[5] = h * state.wz;
  /* k1[6..8] = h * d(velocity)/dt = h * linear acceleration */
  k1[6] = h * inv_m * (thrust_dir[0] * F);
  k1[7] = h * inv_m * (thrust_dir[1] * F);
  k1[8] = h * (inv_m * (thrust_dir[2] * F) - 9.81);
  /* k1[9..11] = h * d(angular_rate)/dt = h * angular acceleration */
  k1[9] = h * ((control.tau_phi - state.wy * state.wz * (params.Izz - params.Iyy)) / params.Ixx);
  k1[10] = h * ((control.tau_theta - state.wz * state.wx * (params.Ixx - params.Izz)) / params.Iyy);
  k1[11] = h * ((control.tau_psi - state.wx * state.wy * (params.Iyy - params.Ixx)) / params.Izz);
  /* k1[12] = h * d(time)/dt = h * 1 */
  k1[12] = h;
  /* s2 = state + k1/2 (midpoint evaluation) */
  FPD s2[13];
  s2[0] = state.x + k1[0] / 2.0;
  s2[1] = state.y + k1[1] / 2.0;
  s2[2] = state.z + k1[2] / 2.0;
  s2[3] = state.roll + k1[3] / 2.0;
  s2[4] = state.pitch + k1[4] / 2.0;
  s2[5] = state.yaw + k1[5] / 2.0;
  s2[6] = state.vx + k1[6] / 2.0;
  s2[7] = state.vy + k1[7] / 2.0;
  s2[8] = state.vz + k1[8] / 2.0;
  s2[9] = state.wx + k1[9] / 2.0;
  s2[10] = state.wy + k1[10] / 2.0;
  s2[11] = state.wz + k1[11] / 2.0;
  s2[12] = state.time + k1[12] / 2.0;
  /* k2 = h * f(s2) */
  FPD thrust_dir2[3];
  DroneThrustDirection(s2[3], s2[4], s2[5], thrust_dir2);
  k2[0] = h * s2[6];
  k2[1] = h * s2[7];
  k2[2] = h * s2[8];
  k2[3] = h * s2[9];
  k2[4] = h * s2[10];
  k2[5] = h * s2[11];
  k2[6] = h * inv_m * (thrust_dir2[0] * F);
  k2[7] = h * inv_m * (thrust_dir2[1] * F);
  k2[8] = h * (inv_m * (thrust_dir2[2] * F) - 9.81);
  k2[9] = h * ((control.tau_phi - s2[10] * s2[11] * (params.Izz - params.Iyy)) / params.Ixx);
  k2[10] = h * ((control.tau_theta - s2[11] * s2[9] * (params.Ixx - params.Izz)) / params.Iyy);
  k2[11] = h * ((control.tau_psi - s2[9] * s2[10] * (params.Iyy - params.Ixx)) / params.Izz);
  k2[12] = h;
  /* s3 = state + k2/2 */
  FPD s3[13];
  s3[0] = state.x + k2[0] / 2.0;
  s3[1] = state.y + k2[1] / 2.0;
  s3[2] = state.z + k2[2] / 2.0;
  s3[3] = state.roll + k2[3] / 2.0;
  s3[4] = state.pitch + k2[4] / 2.0;
  s3[5] = state.yaw + k2[5] / 2.0;
  s3[6] = state.vx + k2[6] / 2.0;
  s3[7] = state.vy + k2[7] / 2.0;
  s3[8] = state.vz + k2[8] / 2.0;
  s3[9] = state.wx + k2[9] / 2.0;
  s3[10] = state.wy + k2[10] / 2.0;
  s3[11] = state.wz + k2[11] / 2.0;
  s3[12] = state.time + k2[12] / 2.0;
  /* k3 = h * f(s3) */
  FPD thrust_dir3[3];
  DroneThrustDirection(s3[3], s3[4], s3[5], thrust_dir3);
  k3[0] = h * s3[6];
  k3[1] = h * s3[7];
  k3[2] = h * s3[8];
  k3[3] = h * s3[9];
  k3[4] = h * s3[10];
  k3[5] = h * s3[11];
  k3[6] = h * inv_m * (thrust_dir3[0] * F);
  k3[7] = h * inv_m * (thrust_dir3[1] * F);
  k3[8] = h * (inv_m * (thrust_dir3[2] * F) - 9.81);
  k3[9] = h * ((control.tau_phi - s3[10] * s3[11] * (params.Izz - params.Iyy)) / params.Ixx);
  k3[10] = h * ((control.tau_theta - s3[11] * s3[9] * (params.Ixx - params.Izz)) / params.Iyy);
  k3[11] = h * ((control.tau_psi - s3[9] * s3[10] * (params.Iyy - params.Ixx)) / params.Izz);
  k3[12] = h;
  /* s4 = state + k3 */
  FPD s4[13];
  s4[0] = state.x + k3[0];
  s4[1] = state.y + k3[1];
  s4[2] = state.z + k3[2];
  s4[3] = state.roll + k3[3];
  s4[4] = state.pitch + k3[4];
  s4[5] = state.yaw + k3[5];
  s4[6] = state.vx + k3[6];
  s4[7] = state.vy + k3[7];
  s4[8] = state.vz + k3[8];
  s4[9] = state.wx + k3[9];
  s4[10] = state.wy + k3[10];
  s4[11] = state.wz + k3[11];
  s4[12] = state.time + k3[12];
  /* k4 = h * f(s4) */
  FPD thrust_dir4[3];
  DroneThrustDirection(s4[3], s4[4], s4[5], thrust_dir4);
  k4[0] = h * s4[6];
  k4[1] = h * s4[7];
  k4[2] = h * s4[8];
  k4[3] = h * s4[9];
  k4[4] = h * s4[10];
  k4[5] = h * s4[11];
  k4[6] = h * inv_m * (thrust_dir4[0] * F);
  k4[7] = h * inv_m * (thrust_dir4[1] * F);
  k4[8] = h * (inv_m * (thrust_dir4[2] * F) - 9.81);
  k4[9] = h * ((control.tau_phi - s4[10] * s4[11] * (params.Izz - params.Iyy)) / params.Ixx);
  k4[10] = h * ((control.tau_theta - s4[11] * s4[9] * (params.Ixx - params.Izz)) / params.Iyy);
  k4[11] = h * ((control.tau_psi - s4[9] * s4[10] * (params.Iyy - params.Ixx)) / params.Izz);
  k4[12] = h;
  /* Update state: state += (k1 + 2*k2 + 2*k3 + k4) / 6 */
  state.x += (k1[0] + 2.0*k2[0] + 2.0*k3[0] + k4[0]) / 6.0;
  state.y += (k1[1] + 2.0*k2[1] + 2.0*k3[1] + k4[1]) / 6.0;
  state.z += (k1[2] + 2.0*k2[2] + 2.0*k3[2] + k4[2]) / 6.0;
  state.roll += (k1[3] + 2.0*k2[3] + 2.0*k3[3] + k4[3]) / 6.0;
  state.pitch += (k1[4] + 2.0*k2[4] + 2.0*k3[4] + k4[4]) / 6.0;
  state.yaw += (k1[5] + 2.0*k2[5] + 2.0*k3[5] + k4[5]) / 6.0;
  state.vx += (k1[6] + 2.0*k2[6] + 2.0*k3[6] + k4[6]) / 6.0;
  state.vy += (k1[7] + 2.0*k2[7] + 2.0*k3[7] + k4[7]) / 6.0;
  state.vz += (k1[8] + 2.0*k2[8] + 2.0*k3[8] + k4[8]) / 6.0;
  state.wx += (k1[9] + 2.0*k2[9] + 2.0*k3[9] + k4[9]) / 6.0;
  state.wy += (k1[10] + 2.0*k2[10] + 2.0*k3[10] + k4[10]) / 6.0;
  state.wz += (k1[11] + 2.0*k2[11] + 2.0*k3[11] + k4[11]) / 6.0;
  state.time += (k1[12] + 2.0*k2[12] + 2.0*k3[12] + k4[12]) / 6.0;
  }  /* end substep loop */
  /* Sanity check: all fields must be finite. */
  if (!::_::IsFinite(state.x) || !::_::IsFinite(state.y) ||
      !::_::IsFinite(state.z) || !::_::IsFinite(state.roll) ||
      !::_::IsFinite(state.pitch) || !::_::IsFinite(state.yaw) ||
      !::_::IsFinite(state.vx) || !::_::IsFinite(state.vy) ||
      !::_::IsFinite(state.vz) || !::_::IsFinite(state.wx) ||
      !::_::IsFinite(state.wy) || !::_::IsFinite(state.wz) ||
      !::_::IsFinite(state.time)) return false;
  /* Clamp roll/pitch to reasonable ranges to avoid singularities */
  if (state.roll < -3.14159265358979) state.roll = -3.14159265358979;
  if (state.roll > 3.14159265358979) state.roll = 3.14159265358979;
  if (state.pitch < -1.5707963267949) state.pitch = -1.5707963267949;
  if (state.pitch > 1.5707963267949) state.pitch = 1.5707963267949;
  return true;
}

BOL DroneParamsValid(DroneParams& params) {
  return ::_::IsFinite(params.mass) && params.mass > 0 &&
      ::_::IsFinite(params.arm_length) && params.arm_length > 0 &&
      ::_::IsFinite(params.Ixx) && params.Ixx > 0 &&
      ::_::IsFinite(params.Iyy) && params.Iyy > 0 &&
      ::_::IsFinite(params.Izz) && params.Izz > 0 &&
      ::_::IsFinite(params.max_thrust) && params.max_thrust > 0 &&
      ::_::IsFinite(params.max_torque) && params.max_torque > 0 &&
      ::_::IsFinite(params.dt) && params.dt > 0 && params.dt < 0.1 &&
      ::_::IsFinite(params.half_step) && params.half_step > 0 &&
      params.half_step <= params.dt && params.dt / params.half_step <= 4096;
}

BOL DroneStateValid(DroneState& state) {
  return ::_::IsFinite(state.x) && ::_::IsFinite(state.y) && ::_::IsFinite(state.z) &&
      ::_::IsFinite(state.roll) && ::_::IsFinite(state.pitch) && ::_::IsFinite(state.yaw) &&
      ::_::IsFinite(state.vx) && ::_::IsFinite(state.vy) && ::_::IsFinite(state.vz) &&
      ::_::IsFinite(state.wx) && ::_::IsFinite(state.wy) && ::_::IsFinite(state.wz) &&
      ::_::IsFinite(state.time);
}
} //< namespace iGeek
#endif
#endif
