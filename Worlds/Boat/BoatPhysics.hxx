// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekBoatWorldPhysicsHXX
#define _iGeekBoatWorldPhysicsHXX
#include "BoatPhysics.h"
#include "BoatIsland.hxx"
#include "../../CrabsTK/Math/Blas.h"
using namespace ::_;
#if _Seam >= _iGeekBoatWorldCore
namespace iGeek {

/** Explicit packing: never reinterpret the struct as an array. */
inline void TBoatPack(const TBoatState& s, FPD* v) {
  v[0] = s.x; v[1] = s.y; v[2] = s.heading;
  v[3] = s.u; v[4] = s.v; v[5] = s.r; v[6] = s.time;
}

inline BOL TBoatParamsValid(const TBoatParams& p) {
  const FPD positive[] = {p.mass, p.yaw_inertia, p.drag_surge_linear,
      p.drag_surge_quad, p.drag_sway_linear, p.drag_sway_quad,
      p.drag_yaw_linear, p.drag_yaw_quad, p.thrust_max, p.thrust_reverse,
      p.rudder_yaw, p.rudder_sway, p.draft_flat, p.draft_min,
      p.reverse_speed_cap};
  for (FPD v : positive) if (!IsFinite(v) || v <= 0) return false;
  const FPD nonnegative[] = {p.added_surge, p.added_sway, p.added_yaw,
      p.wave_force, p.wave_yaw, p.planing_lift, p.shallow_drag, p.ground_drag};
  for (FPD v : nonnegative) if (!IsFinite(v) || v < 0) return false;
  if (p.draft_min > p.draft_flat) return false;
  return true;
}

/** Water depth at a hull position: free surface minus seabed. */
inline FPD TBoatDepth(const TBoatOcean& ocean, FPD x, FPD y, FPD t,
                      TBoatWater* out_water = _NilP, FPD* out_seabed = _NilP) {
  const FPD seabed = TBoatSeabed(x, y);
  const TBoatWater water = TBoatOceanAt(ocean, x, y, t, seabed);
  if (out_water) *out_water = water;
  if (out_seabed) *out_seabed = seabed;
  return water.height - seabed;
}

inline void TBoatDerivative(const FPD* v, TBoatParams& p, FPD throttle,
                            FPD rudder, const TBoatOcean& ocean, FPD* d) {
  const FPD x = v[0], y = v[1], heading = v[2];
  const FPD u = v[3], sw = v[4], r = v[5], t = v[6];
  TBoatWater water;
  const FPD depth = TBoatDepth(ocean, x, y, t, &water, _NilP);
  const FPD draft = BoatClamp(p.draft_flat - p.planing_lift * u * u,
                              p.draft_min, p.draft_flat);
  // Shallow-water drag rises as the keel closes on the bottom.
  const FPD shallow = depth > 0.20
      ? BoatClamp(1.0 + p.shallow_drag * (draft / depth) * (draft / depth),
                  1.0, 8.0)
      : 8.0;
  const FPD penetration = BoatMax(0.0, draft - depth);

  // Propulsion: throttle fraction of rated thrust, astern capped by speed.
  FPD thrust = 0;
  if (throttle > 0) {
    thrust = throttle * p.thrust_max;
  } else if (throttle < 0) {
    const FPD headroom = BoatClamp(1.0 + u / p.reverse_speed_cap, 0.0, 1.0);
    thrust = throttle * p.thrust_reverse * headroom;
  }
  // Keel friction when aground: opposes motion, proportional to penetration.
  FPD ground_u = 0, ground_v = 0, ground_r = 0;
  if (penetration > 0) {
    ground_u = p.ground_drag * penetration * tanh(3.0 * u);
    ground_v = 0.5 * p.ground_drag * penetration * tanh(3.0 * sw);
    ground_r = 0.25 * p.ground_drag * penetration * tanh(3.0 * r);
  }
  const FPD surge_drag = (p.drag_surge_linear * u +
      p.drag_surge_quad * u * Absolute(u)) * shallow;
  const FPD sway_drag = (p.drag_sway_linear * sw +
      p.drag_sway_quad * sw * Absolute(sw)) * shallow;
  const FPD yaw_drag = (p.drag_yaw_linear * r +
      p.drag_yaw_quad * r * Absolute(r)) * shallow;

  // Body-frame wave slope drives a small drift force and yaw disturbance.
  const FPD ch = cos(heading), sh = sin(heading);
  const FPD slope_forward = water.slope_x * ch + water.slope_y * sh;
  const FPD slope_lateral = -water.slope_x * sh + water.slope_y * ch;
  const FPD wave_force_forward = p.mass * BoatGravity * p.wave_force *
      slope_forward;
  const FPD wave_force_lateral = p.mass * BoatGravity * p.wave_force *
      slope_lateral;

  const FPD m_u = p.mass * (1.0 + p.added_surge);
  const FPD m_v = p.mass * (1.0 + p.added_sway);
  const FPD i_r = p.yaw_inertia * (1.0 + p.added_yaw);

  const FPD force_u = thrust - surge_drag - ground_u + wave_force_forward;
  const FPD force_v = -sway_drag - ground_v + wave_force_lateral -
      p.rudder_sway * rudder * u * Absolute(u) * 0.05;
  const FPD yaw = p.rudder_yaw * rudder * u * Absolute(u) +
      p.sway_yaw * sw - yaw_drag - ground_r +
      p.wave_yaw * (slope_lateral - slope_forward);

  d[0] = u * ch - sw * sh;
  d[1] = u * sh + sw * ch;
  d[2] = r;
  d[3] = force_u / m_u + (m_v / m_u) * sw * r;
  d[4] = force_v / m_v - (m_u / m_v) * u * r;
  d[5] = yaw / i_r;
  d[6] = 1.0;
}

BOL TBoatStep(TBoatState& boat, TBoatParams& p, TBoatControl& c,
              const TBoatOcean& ocean, FPD dt) {
  FPD values[7], work[7], k1[7], k2[7], k3[7], k4[7];
  TBoatPack(boat, values);
  for (ISC i = 0; i < 7; ++i) if (!IsFinite(values[i])) return false;
  if (!IsFinite(boat.distance) || boat.distance < 0) return false;
  if (!TBoatParamsValid(p)) return false;
  if (!IsFinite(dt) || dt <= 0 || dt > 0.02) return false;
  if (!IsFinite(c.throttle) || !IsFinite(c.rudder)) return false;
  const FPD throttle = BoatClamp(c.throttle, -1.0, 1.0);
  const FPD rudder = BoatClamp(c.rudder, -1.0, 1.0);

  TBoatDerivative(values, p, throttle, rudder, ocean, k1);
  for (ISC i = 0; i < 7; ++i) work[i] = values[i] + 0.5 * dt * k1[i];
  TBoatDerivative(work, p, throttle, rudder, ocean, k2);
  for (ISC i = 0; i < 7; ++i) work[i] = values[i] + 0.5 * dt * k2[i];
  TBoatDerivative(work, p, throttle, rudder, ocean, k3);
  for (ISC i = 0; i < 7; ++i) work[i] = values[i] + dt * k3[i];
  TBoatDerivative(work, p, throttle, rudder, ocean, k4);
  const FPD old_x = boat.x, old_y = boat.y;
  for (ISC i = 0; i < 7; ++i) {
    values[i] += dt / 6.0 * (k1[i] + 2.0 * k2[i] + 2.0 * k3[i] + k4[i]);
    if (!IsFinite(values[i])) return false;
  }
  const FPD new_x = values[0], new_y = values[1];
  if (!TBoatInWorld(new_x, new_y)) return false;
  boat.distance += hypot(new_x - old_x, new_y - old_y);
  boat.x = new_x; boat.y = new_y;
  boat.heading = BoatWrapAngle(values[2]);
  boat.u = values[3]; boat.v = values[4]; boat.r = values[5];
  boat.time = values[6];
  return true;
}

FPD TBoatPlaningSpeed(FPD depth) {
  const FPD lift = BoatDraftFlat - depth;
  if (lift <= 0) return 0;
  return SquareRoot(lift / 0.02);
}

}  //< namespace iGeek
#endif
#endif
