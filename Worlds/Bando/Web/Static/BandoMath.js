/* BandoWorld math: ENU/z-up physics to WebGL x-east/y-up/z-north. */
export const TAU = Math.PI * 2;
export const Clamp = (v, lo, hi) => Math.max(lo, Math.min(hi, v));
export const Lerp = (a, b, t) => a + (b - a) * t;
export const Add = (a, b) => [a[0] + b[0], a[1] + b[1], a[2] + b[2]];
export const Sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
export const Scale = (a, s) => [a[0] * s, a[1] * s, a[2] * s];
export const Dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
export const Cross = (a, b) => [
  a[1] * b[2] - a[2] * b[1],
  a[2] * b[0] - a[0] * b[2],
  a[0] * b[1] - a[1] * b[0],
];
export const Length = a => Math.hypot(a[0], a[1], a[2]);
export function Norm(a) {
  const n = Length(a) || 1;
  return [a[0] / n, a[1] / n, a[2] / n];
}
export const Mix3 = (a, b, t) => [
  Lerp(a[0], b[0], t), Lerp(a[1], b[1], t), Lerp(a[2], b[2], t),
];
export const Hex = (value, fallback = [0.65, 0.68, 0.70]) => {
  if (typeof value !== 'string' || !/^#[0-9a-f]{6}$/i.test(value)) return fallback;
  const n = parseInt(value.slice(1), 16);
  return [((n >> 16) & 255) / 255, ((n >> 8) & 255) / 255, (n & 255) / 255];
};
export const Fmt = (v, digits = 2) =>
  typeof v === 'number' && Number.isFinite(v) ? v.toFixed(digits) : '—';
export function M4Identity() {
  return [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];
}
export function M4Multiply(a, b) {
  const out = new Array(16);
  for (let c = 0; c < 4; c++) {
    for (let r = 0; r < 4; r++) {
      out[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] +
        a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3];
    }
  }
  return out;
}
export function M4Perspective(fovDeg, aspect, near, far) {
  const f = 1 / Math.tan(fovDeg * Math.PI / 360);
  const nf = 1 / (near - far);
  return [f / aspect, 0, 0, 0, 0, f, 0, 0,
    0, 0, (far + near) * nf, -1, 0, 0, 2 * far * near * nf, 0];
}
export function M4Ortho(left, right, bottom, top, near, far) {
  return [2 / (right - left), 0, 0, 0, 0, 2 / (top - bottom), 0, 0,
    0, 0, -2 / (far - near), 0, -(right + left) / (right - left),
    -(top + bottom) / (top - bottom), -(far + near) / (far - near), 1];
}
export function M4LookAt(eye, center, up) {
  const z = Norm(Sub(eye, center));
  let x = Cross(up, z);
  if (Length(x) < 1e-6) x = Cross([0, 0, 1], z);
  x = Norm(x);
  const y = Cross(z, x);
  return [x[0], y[0], z[0], 0, x[1], y[1], z[1], 0, x[2], y[2], z[2], 0,
    -Dot(x, eye), -Dot(y, eye), -Dot(z, eye), 1];
}
export function M4Transform(m, p, w = 1) {
  return [
    m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12] * w,
    m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13] * w,
    m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14] * w,
    m[3] * p[0] + m[7] * p[1] + m[11] * p[2] + m[15] * w,
  ];
}
export function QuatToR(q) {
  const w = q?.[0] ?? 1, x = q?.[1] ?? 0, y = q?.[2] ?? 0, z = q?.[3] ?? 0;
  return [
    [1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)],
    [2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)],
    [2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)],
  ];
}
export function RPhysicsToGl(r) {
  // G * R, with G mapping physics ENU (x,y,z) to WebGL (x,z,y).
  return [
    [r[0][0], r[0][1], r[0][2]],
    [r[2][0], r[2][1], r[2][2]],
    [r[1][0], r[1][1], r[1][2]],
  ];
}
export function PhysicsPoint(p, arena = [64, 64, 16]) {
  return [p[0] - arena[0] / 2, p[2] || 0, p[1] - arena[1] / 2];
}
export function PhysicsDirection(p) {
  return [p[0], p[2], p[1]];
}
export function PrimitiveRotation(o) {
  const yaw = o.yaw || 0, pitch = o.pitch || 0;
  const cy = Math.cos(yaw), sy = Math.sin(yaw);
  const cp = Math.cos(pitch), sp = Math.sin(pitch);
  return [[cy * cp, -sy, cy * sp], [sy * cp, cy, sy * sp], [-sp, 0, cp]];
}
export function ModelMatrix(center, rotation, size, arena) {
  const r = RPhysicsToGl(rotation);
  const c = PhysicsPoint(center, arena);
  return [
    r[0][0] * size[0], r[1][0] * size[0], r[2][0] * size[0], 0,
    r[0][1] * size[1], r[1][1] * size[1], r[2][1] * size[1], 0,
    r[0][2] * size[2], r[1][2] * size[2], r[2][2] * size[2], 0,
    c[0], c[1], c[2], 1,
  ];
}
export function BodyMatrix(state, arena, localCenter = [0, 0, 0], localRotation = null,
                          size = [1, 1, 1]) {
  const r = QuatToR(state.quat);
  const p = state.pos.map((v, i) => v + r[i][0] * localCenter[0] +
    r[i][1] * localCenter[1] + r[i][2] * localCenter[2]);
  const rr = localRotation ? Multiply3(r, localRotation) : r;
  return ModelMatrix(p, rr, size, arena);
}
export function Multiply3(a, b) {
  return a.map((row, i) => row.map((_, j) =>
    a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j]));
}
export function RotateX(a) {
  const c = Math.cos(a), s = Math.sin(a);
  return [[1, 0, 0], [0, c, -s], [0, s, c]];
}
export function RotateY(a) {
  const c = Math.cos(a), s = Math.sin(a);
  return [[c, 0, s], [0, 1, 0], [-s, 0, c]];
}
export function RotateZ(a) {
  const c = Math.cos(a), s = Math.sin(a);
  return [[c, -s, 0], [s, c, 0], [0, 0, 1]];
}
export function BodyPoint(state, local, arena) {
  const r = QuatToR(state.quat);
  return PhysicsPoint(state.pos.map((v, i) => v + r[i][0] * local[0] +
    r[i][1] * local[1] + r[i][2] * local[2]), arena);
}
export function BodyDirection(state, local) {
  const r = QuatToR(state.quat);
  return PhysicsDirection(r.map(row => Dot(row, local)));
}
export function AngleWrap(a) {
  while (a > Math.PI) a -= TAU;
  while (a < -Math.PI) a += TAU;
  return a;
}
export function Deadzone(v, threshold = 0.08) {
  const a = Math.abs(v);
  return a <= threshold ? 0 : Math.sign(v) * (a - threshold) / (1 - threshold);
}
export function SeededRandom(seed = 1) {
  let s = seed >>> 0;
  return () => {
    s = (Math.imul(s, 1664525) + 1013904223) >>> 0;
    return s / 4294967296;
  };
}
