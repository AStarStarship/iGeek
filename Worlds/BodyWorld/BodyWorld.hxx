// Copyright AStarship <https://astarship.net>.
#include "BodyWorld.h"
#if _Seam >= _iGeekBodyWorldCore
namespace iGeek {
namespace {
const ISC kParent[BodyBodies] = {-1, 0, 1, 2, 0, 4, 5};
const ISC kJoint[BodyBodies] = {-1, 0, 1, 2, 3, 4, 5};
/* Points: 0 pelvis, 1 hipL, 2 kneeL, 3 ankleL, 4 toeL, 5 hipR, 6 kneeR, 7 ankleR, 8 toeR. */
const ISC kAnkle[2] = {3, 7}, kToe[2] = {4, 8};
inline void Up(FPD a, FPD* out) { out[0] = Sine(a); out[1] = Cosine(a); }
inline void Down(FPD a, FPD* out) { out[0] = Sine(a); out[1] = -Cosine(a); }
}  //< namespace

void BodyFk(const BodyState& s, const BodyParams& p,
                FPD points[9][2], FPD angles[BodyBodies]) {
  FPD d[2];
  angles[0] = s.q[2];
  angles[1] = angles[0] + s.q[3];
  angles[2] = angles[1] + s.q[4];
  angles[3] = angles[2] + s.q[5];
  angles[4] = angles[0] + s.q[6];
  angles[5] = angles[4] + s.q[7];
  angles[6] = angles[5] + s.q[8];
  points[0][0] = s.q[0];
  points[0][1] = s.q[1];
  Up(angles[0], d);
  points[1][0] = points[0][0] - p.hip_offset;
  points[1][1] = points[0][1];
  points[5][0] = points[0][0] + p.hip_offset;
  points[5][1] = points[0][1];
  Down(angles[1], d);
  points[2][0] = points[1][0] + p.length[1] * d[0];
  points[2][1] = points[1][1] + p.length[1] * d[1];
  Down(angles[2], d);
  points[3][0] = points[2][0] + p.length[2] * d[0];
  points[3][1] = points[2][1] + p.length[2] * d[1];
  Up(angles[3], d);
  points[4][0] = points[3][0] + p.length[3] * d[0];
  points[4][1] = points[3][1] + p.length[3] * d[1];
  Down(angles[4], d);
  points[6][0] = points[5][0] + p.length[4] * d[0];
  points[6][1] = points[5][1] + p.length[4] * d[1];
  Down(angles[5], d);
  points[7][0] = points[6][0] + p.length[5] * d[0];
  points[7][1] = points[6][1] + p.length[5] * d[1];
  Up(angles[6], d);
  points[8][0] = points[7][0] + p.length[6] * d[0];
  points[8][1] = points[7][1] + p.length[6] * d[1];
}

namespace {
inline void BodyCom(ISC b, const FPD points[9][2], const FPD* a,
                    const BodyParams& p, FPD* out) {
  FPD d[2];
  FPD len = p.length[b], f = p.com[b];
  if (b == 0) {
    Up(a[0], d);
    out[0] = points[0][0] + f * len * d[0];
    out[1] = points[0][1] + f * len * d[1];
    return;
  }
  ISC start = b == 3 ? 3 : (b == 6 ? 7 : (b == 1 ? 1 : (b == 2 ? 2 : (b == 4 ? 5 : 6))));
  if (b == 3 || b == 6) Up(a[b], d); else Down(a[b], d);
  out[0] = points[start][0] + f * len * d[0];
  out[1] = points[start][1] + f * len * d[1];
}
}  //< namespace

void BodyCom(const BodyState& s, const BodyParams& p, FPD com[2]) {
  FPD points[9][2], a[BodyBodies], c[7][2], total = 0, sum[2] = {0, 0};
  BodyFk(s, p, points, a);
  for (ISC b = 0; b < BodyBodies; ++b) {
    BodyCom(b, points, a, p, c[b]);
    sum[0] += p.mass[b] * c[b][0];
    sum[1] += p.mass[b] * c[b][1];
    total += p.mass[b];
  }
  com[0] = sum[0] / total;
  com[1] = sum[1] / total;
}

FPD BodyPotential(const BodyState& s, const BodyParams& p) {
  FPD points[9][2], a[BodyBodies], c[2], u = 0;
  BodyFk(s, p, points, a);
  for (ISC b = 0; b < BodyBodies; ++b) {
    BodyCom(b, points, a, p, c);
    u += p.mass[b] * p.gravity * c[1];
  }
  return u;
}

/* Numeric central-difference derivatives of every point, COM and body angle
   with respect to the nine generalized coordinates. */
namespace {
enum { BodyPointCount = 9, BodyDof = BodyDofs };
struct BodyDerivs {
  FPD pt[BodyPointCount][BodyDof][2];
  FPD com[BodyBodies][BodyDof][2];
  FPD ang[BodyBodies][BodyDof];
};
void BodyDerive(const BodyState& s, const BodyParams& p, BodyDerivs& d) {
  const FPD h = 1e-6;
  BodyState m = s, q = s;
  for (ISC k = 0; k < BodyDof; ++k) {
    FPD p0[9][2], a0[7], p1[9][2], a1[7], c0[2], c1[2];
    m.q[k] = s.q[k] - h;
    q.q[k] = s.q[k] + h;
    BodyFk(m, p, p0, a0);
    BodyFk(q, p, p1, a1);
    for (ISC i = 0; i < BodyPointCount; ++i) {
      d.pt[i][k][0] = (p1[i][0] - p0[i][0]) / (2 * h);
      d.pt[i][k][1] = (p1[i][1] - p0[i][1]) / (2 * h);
    }
    for (ISC b = 0; b < BodyBodies; ++b) {
      BodyCom(b, p0, a0, p, c0);
      BodyCom(b, p1, a1, p, c1);
      d.com[b][k][0] = (c1[0] - c0[0]) / (2 * h);
      d.com[b][k][1] = (c1[1] - c0[1]) / (2 * h);
      d.ang[b][k] = (a1[b] - a0[b]) / (2 * h);
    }
  }
}
}  //< namespace

void BodyMass(const BodyState& s, const BodyParams& p,
                  FPD M[BodyDofs][BodyDofs]) {
  BodyDerivs d;
  BodyDerive(s, p, d);
  for (ISC i = 0; i < BodyDofs; ++i)
    for (ISC j = 0; j < BodyDofs; ++j) {
      FPD v = 0;
      for (ISC b = 0; b < BodyBodies; ++b)
        v += p.mass[b] * (d.com[b][i][0] * d.com[b][j][0] +
                          d.com[b][i][1] * d.com[b][j][1]) +
             p.spin[b] * d.ang[b][i] * d.ang[b][j];
      M[i][j] = v;
    }
}

BOL BodySolve(FPD M[BodyDofs][BodyDofs], FPD b[BodyDofs],
                   FPD x[BodyDofs]) {
  FPD a[BodyDofs][BodyDofs + 1];
  for (ISC i = 0; i < BodyDofs; ++i) {
    for (ISC j = 0; j < BodyDofs; ++j) a[i][j] = M[i][j];
    a[i][BodyDofs] = b[i];
  }
  for (ISC c = 0; c < BodyDofs; ++c) {
    ISC piv = c;
    FPD best = Absolute(a[c][c]);
    for (ISC r = c + 1; r < BodyDofs; ++r)
      if (Absolute(a[r][c]) > best) { best = Absolute(a[r][c]); piv = r; }
    if (!(best > 1e-12)) return false;
    if (piv != c)
      for (ISC j = c; j <= BodyDofs; ++j) {
        FPD t = a[c][j]; a[c][j] = a[piv][j]; a[piv][j] = t;
      }
    for (ISC r = c + 1; r < BodyDofs; ++r) {
      FPD f = a[r][c] / a[c][c];
      if (f == 0) continue;
      for (ISC j = c; j <= BodyDofs; ++j) a[r][j] -= f * a[c][j];
    }
  }
  for (ISC i = BodyDofs - 1; i >= 0; --i) {
    FPD v = a[i][BodyDofs];
    for (ISC j = i + 1; j < BodyDofs; ++j) v -= a[i][j] * x[j];
    x[i] = v / a[i][i];
  }
  return true;
}

BOL BodyStateValid(const BodyState& s) {
  for (ISC i = 0; i < BodyDofs; ++i) {
    if (!IsFinite(s.q[i]) || !IsFinite(s.qd[i])) return false;
    if (Absolute(s.qd[i]) > 1e4) return false;
  }
  return true;
}

BOL BodyStep(BodyState& s, const BodyParams& p,
                 const FPD torque[BodyJoints], BodyMetrics* metrics) {
  const FPD h = p.dt / (p.substeps > 0 ? p.substeps : 1);
  BodyDerivs d;
  FPD M[BodyDofs][BodyDofs], rhs[BodyDofs], qdd[BodyDofs];
  for (ISC sub = 0; sub < (p.substeps > 0 ? p.substeps : 1); ++sub) {
    BodyDerive(s, p, d);
    FPD points[9][2], a[BodyBodies];
    BodyFk(s, p, points, a);
    for (ISC i = 0; i < BodyDofs; ++i) {
      FPD v = 0;
      for (ISC b = 0; b < BodyBodies; ++b)
        v -= p.mass[b] * p.gravity * d.com[b][i][1];
      rhs[i] = v;
    }
    for (ISC j = 0; j < BodyJoints; ++j) rhs[3 + j] += torque[j];
    /* Penalty ground contact at both ankles and both toes. */
    BOL touched = false;
    for (ISC f = 0; f < 2; ++f) {
      for (ISC k = 0; k < 2; ++k) {
        ISC pt = k == 0 ? kAnkle[f] : kToe[f];
        FPD z = points[pt][1];
        if (z >= 0) continue;
        FPD vx = 0, vz = 0;
        for (ISC i = 0; i < BodyDofs; ++i) {
          vx += d.pt[pt][i][0] * s.qd[i];
          vz += d.pt[pt][i][1] * s.qd[i];
        }
        FPD fn = p.ground_stiffness * (-z) - p.ground_damping * vz;
        if (fn < 0) fn = 0;
        FPD ft = -p.friction * fn * (vx > 0 ? 1.0 : (vx < 0 ? -1.0 : 0.0));
        touched = true;
        for (ISC i = 0; i < BodyDofs; ++i)
          rhs[i] += d.pt[pt][i][0] * ft + d.pt[pt][i][1] * fn;
      }
    }
    if (metrics && touched) ++metrics->contact_steps;
    BodyMass(s, p, M);
    for (ISC i = 0; i < BodyDofs; ++i) M[i][i] += 1e-6;
    if (!BodySolve(M, rhs, qdd)) return false;
    for (ISC i = 0; i < BodyDofs; ++i) {
      s.qd[i] += qdd[i] * h;
      s.q[i] += s.qd[i] * h;
    }
    if (metrics) ++metrics->physics_steps;
  }
  return BodyStateValid(s);
}

ABodyEnv::ABodyEnv() : Environment("bodyworld", BodyDofs) {
  TSPrint(manifest_.name, ISW(ManifestNameLen), "bodyworld");
  TSPrint(manifest_.version, ISW(ManifestVersionLen), "1.0");
  manifest_.kind = ManifestKindEnv;
  manifest_.domain = ManifestDomainRobotics;
  TSPrint(manifest_.description, ISW(ManifestDescriptionLen),
          "Sagittal 7-body biped, penalty ground contact, PD servos");
  TSPrint(manifest_.modality, ISW(ManifestModalityLen), "vector");
  manifest_.reward_low = FPC(-10.0);
  manifest_.reward_high = FPC(10.0);
  manifest_.reward_higher_is_better = true;
  manifest_.determinism = ManifestDeterminismSeeded;
  manifest_.observation_count = ISC(BodyObservation);
  manifest_.action_count = ISC(BodyActions);
  manifest_.max_episode_steps = ISC(BodyMaxFrames);
  manifest_.environment_count_max = ISC(1);
  TSPrint(manifest_.world_name, ISW(ManifestWorldLen), "BodyWorld");
  manifest_.seam_number = _iGeekBodyWorldCore;
  manifest_.manifest_version = ISC(1);
  Reset();
}

ABodyEnv::ABodyEnv(const BodyParams& params, IUD seed)
    : ABodyEnv() {
  params_ = params;
  seed_ = seed;
  Reset();
}

void ABodyEnv::Reset() {
  for (ISC i = 0; i < BodyDofs; ++i) {
    state_.q[i] = 0;
    state_.qd[i] = 0;
  }
  state_.q[0] = 0;
  state_.q[1] = 1.05;
  for (ISC j = 0; j < BodyJoints; ++j) {
    state_.q[3 + j] = params_.stand[j];
    target_[j] = params_.stand[j];
  }
  /* Deterministic seeded perturbation, no silent RNG advance. */
  IUD mix = seed_ * 2654435761u;
  state_.q[2] = 0.00002 * (FPD)((ISC)(mix % 2001) - 1000);
  state_.q[0] = 0.00002 * (FPD)((ISC)((mix >> 8) % 2001) - 1000);
  metrics_ = BodyMetrics();
  status_ = BodyRunning;
  Observe();
}

void ABodyEnv::HoldTorque(FPD torque[BodyJoints]) {
  for (ISC j = 0; j < BodyJoints; ++j) {
    FPD t = params_.kp[j] * (target_[j] - state_.q[3 + j]) -
            params_.kd[j] * state_.qd[3 + j];
    if (t > params_.torque_limit[j]) t = params_.torque_limit[j];
    if (t < -params_.torque_limit[j]) t = -params_.torque_limit[j];
    torque[j] = t;
  }
}

FPC ABodyEnv::StepControl(const FPD torque[BodyJoints]) {
  if (status_ != BodyRunning) return 0;
  FPD t[BodyJoints];
  for (ISC j = 0; j < BodyJoints; ++j) {
    FPD v = torque[j];
    if (v > params_.torque_limit[j]) v = params_.torque_limit[j];
    if (v < -params_.torque_limit[j]) v = -params_.torque_limit[j];
    t[j] = v;
  }
  if (!BodyStep(state_, params_, t, &metrics_)) {
    status_ = BodyInvalid;
    return -1;
  }
  ++metrics_.frames;
  FPD pz = state_.q[1];
  FPD pitch = Absolute(state_.q[2]);
  if (pz < metrics_.min_z) metrics_.min_z = pz;
  if (pitch > metrics_.max_abs_pitch) metrics_.max_abs_pitch = pitch;
  metrics_.final_pelvis_z = pz;
  metrics_.final_pitch = state_.q[2];
  for (ISC j = 0; j < BodyJoints; ++j) {
    FPD at = Absolute(t[j]);
    if (at > metrics_.max_torque) metrics_.max_torque = at;
    metrics_.rms_torque += at * at;
  }
  if (pitch > 1.2 || pz < 0.55) {
    status_ = BodyFallen;
  } else if (metrics_.frames >= (IUD)BodyMaxFrames) {
    status_ = BodyTimeout;
  }
  if (metrics_.frames > 0)
    metrics_.rms_torque = (FPD)SquareRoot(metrics_.rms_torque / (metrics_.frames * BodyJoints));
  Observe();
  return (FPC)(pz);
}

FPC ABodyEnv::Step(ISC action) {
  switch (action) {
    case BodyCrouch:
      target_[1] = -0.45;
      target_[4] = -0.45;
      break;
    case BodyStepForward:
      target_[0] = 0.35;
      target_[3] = -0.35;
      break;
    case BodyRecover:
      for (ISC j = 0; j < BodyJoints; ++j) target_[j] = params_.stand[j];
      break;
    default:
      break;
  }
  FPD t[BodyJoints];
  HoldTorque(t);
  return StepControl(t);
}

void ABodyEnv::Observe() {
  observation_[0] = (FPC)state_.q[0];
  observation_[1] = (FPC)state_.q[1];
  observation_[2] = (FPC)state_.q[2];
  for (ISC j = 0; j < BodyJoints; ++j) {
    observation_[3 + j] = (FPC)state_.q[3 + j];
    observation_[9 + j] = (FPC)state_.qd[3 + j];
  }
  observation_[15] = (FPC)state_.qd[0];
  observation_[16] = (FPC)state_.qd[1];
  observation_[17] = (FPC)state_.qd[2];
}
}  //< namespace iGeek
#endif
