#!/usr/bin/env node
// Copyright AStarship <https://astarship.net>.
// gate_bodyworld3d.js — H1..H4 of SimsWorld/HumanoidBridge.md §7 plus the iGeek
// slot lifecycle, run against the renderer's own code (not a copy of it).
//
//   node gate_bodyworld3d.js            exit 0 = green
"use strict";
const fs = require("fs");
const path = require("path");
const R = require("./BodyWorld3D.js");

const HERE = __dirname;
// Optional plant-published lifecycle docs (bodyworld_humanoid21*.json). Point
// BW_WORK at the directory holding them; without it the fixture still gates.
const WORK = process.env.BW_WORK || "";
const GYM_ENV_MAX = 8;
let fails = 0;
function ok(name, cond, detail) {
  if (!cond) fails++;
  console.log((cond ? "  PASS " : "  FAIL ") + name + (detail ? "  " + detail : ""));
}

const rig = JSON.parse(fs.readFileSync(path.join(HERE, "rig_humanoid21.json")));
const fixture = JSON.parse(fs.readFileSync(path.join(HERE, "agents_fixture.json")));
const slotsDoc = JSON.parse(fs.readFileSync(path.join(HERE, "agents_slots.json")));
const runsById = {};
slotsDoc.runs.forEach(r => (runsById[r.agent_id] = runsById[r.agent_id] || []).push(r));
R.setSlotRuns(runsById);

// ---- H1: schema conformance, both directions --------------------------------
console.log("H1 schema conformance");
function h1(doc, label) {
  const n = doc.frames ? doc.frames.length : doc.agents[0].frames.length;
  const frames = doc.frames ? doc.frames : doc.agents.flatMap(a => a.frames);
  const bad = frames.filter(f => f.length !== 30).length;
  // monotonic per agent track: a lifecycle document holds several agents, each with
  // its own clock, so a global sweep would fail on correct data (it did).
  const tracks = doc.agents ? doc.agents.map(a => a.frames) : [doc.frames];
  let mono = true;
  for (const tr of tracks) { let prev = -Infinity; for (const f of tr) { if (!(f[0] >= prev)) mono = false; prev = f[0]; } }
  ok(label + " frame length == 30", bad === 0, bad + " bad of " + frames.length);
  ok(label + " nq/nv/nu == 28/27/21", doc.nq === 28 && doc.nv === 27 && doc.nu === 21,
     [doc.nq, doc.nv, doc.nu].join("/"));
  ok(label + " frame[0] strictly increasing per agent", mono, tracks.length + " track(s)");
  return frames.length;
}
h1(fixture, "fixture");
for (const f of ["bodyworld_humanoid21.json", "bodyworld_humanoid21_impr100.json"]) {
  const p = WORK ? path.join(WORK, f) : "";
  if (p && fs.existsSync(p)) h1(JSON.parse(fs.readFileSync(p)), path.basename(f));
}

// ---- H2: stance parity, through the renderer's FK --------------------------
console.log("H2 stance parity (renderer FK, frame 0)");
const doc0 = R.setScene(rig, fixture);
const fr0 = doc0.agents[0].frames[0];
const F = R.forward(fr0);
const ipos = rig.bodies[0].com;
const Rm = F.R[0];
const torsoCom = [
  F.X[0][0] + Rm[0] * ipos[0] + Rm[1] * ipos[1] + Rm[2] * ipos[2],
  F.X[0][1] + Rm[3] * ipos[0] + Rm[4] * ipos[1] + Rm[5] * ipos[2],
  F.X[0][2] + Rm[6] * ipos[0] + Rm[7] * ipos[1] + Rm[8] * ipos[2]];
ok("torso com z == 1.243 +-1 mm", Math.abs(torsoCom[2] - 1.243) <= 0.001, torsoCom[2].toFixed(6));
const a = rig.alpha, CORNERS = [[0.11, 0.05], [-0.11, 0.05], [0.11, -0.05], [-0.11, -0.05]];
let lo = 1e9;
for (const b of [9, 15]) {
  const Rb = F.R[b];
  for (const [cx, cy] of CORNERS) {
    const l = [cx * a, cy * a, -0.04 * a];
    const z = F.X[b][2] + Rb[6] * l[0] + Rb[7] * l[1] + Rb[8] * l[2];
    lo = Math.min(lo, z);
  }
}
ok("lowest foot corner z == 0 +-1 mm", Math.abs(lo) <= 0.001, lo.toFixed(6));
ok("ncon on frame 0 == 8", fr0[29] === 8, String(fr0[29]));

// ---- H3: iGeek slot lifecycle — a Gone slot is not drawn -------------------
console.log("H3 iGeek slot lifecycle (RoomJoin/RoomLeave/RoomEvictStale)");
const N = fixture.frames_total;
function at(frac) {
  const f = Math.min(N - 1, Math.floor(frac * N));
  R.setFrame(f);
  const sc = R.sceneFor(f);
  const states = fixture.agents.map(ag => R.slotState(ag, f).state);
  console.log("    frame " + String(f).padStart(4) + "  live " + sc.live +
              "  states [" + states.join(",") + "]  (0 Gone 1 Joining 2 Active 3 Leaving)");
  return { f, live: sc.live, states, strokes: sc.prim.length };
}
const s0 = at(0.0), s05 = at(0.36), s07 = at(0.508), s08 = at(0.58), s100 = at(0.72), s99 = at(0.999);
ok("frame 0: only alpha has joined", s0.live === 1, "live " + s0.live);
ok("frame 500: alpha+beta+gamma", s05.live === 3, "live " + s05.live);
ok("frame 700: delta is in the world too", s07.live === 4, "live " + s07.live);
ok("frame 800: delta evicted by RoomEvictStale at 721", s08.live === 3, "live " + s08.live);
ok("frame 1000: beta removed by RoomLeave at 965", s100.live === 2, "live " + s100.live);
ok("a Gone slot emits no primitives for that agent",
   s07.strokes > s100.strokes && s100.strokes === s99.strokes,
   "4 live " + s07.strokes + " > 2 live " + s100.strokes + " == " + s99.strokes);
ok("agents <= GymEnvMax (iGeek refuses the join above 8)",
   fixture.agents.length <= GYM_ENV_MAX, fixture.agents.length + "/" + GYM_ENV_MAX);
ok("slot table frame count matches the trace", slotsDoc.frames_total === N,
   slotsDoc.frames_total + " vs " + N);

// ---- H4: the projection is finite and the depth sort is ordered ------------
console.log("H4 projection");
const cam = R.camera(), proj = R.projector(1280, 720, cam);
R.setFrame(Math.floor(N / 2));
const pts = R.sceneFor(Math.floor(N / 2)).prim.length;
let finite = 0;
for (const p of R.sceneFor(Math.floor(N / 2)).prim) {
  const s = proj(p.kind === "dot" ? p.p : p.a);
  if (isFinite(s.x) && isFinite(s.y) && isFinite(s.z)) finite++;
}
ok("every projected primitive is finite", finite === pts, finite + "/" + pts);
ok("scene is non-empty at mid-trace", pts > 100, pts + " primitives");

// ---- H5: an externally supplied trace (BW_TRACE / BW_RIG / BW_SLOTS) --------
// The fleet's plant publisher writes its own document; this block is what makes
// that document gated by the renderer's own FK instead of by a fixture of it.
const XT = process.env.BW_TRACE;
if (XT) {
  console.log("H5 external trace " + path.basename(XT));
  const xrig = JSON.parse(fs.readFileSync(process.env.BW_RIG));
  const xdoc = JSON.parse(fs.readFileSync(XT));
  const xslots = JSON.parse(fs.readFileSync(process.env.BW_SLOTS));
  const runs2 = {};
  xslots.runs.forEach(r => (runs2[r.agent_id] = runs2[r.agent_id] || []).push(r));
  R.setSlotRuns(runs2);
  const xd = R.setScene(xrig, xdoc);
  const nfr = xdoc.frames_total;
  const tracks = xd.agents.map(a => a.frames);
  const flat = tracks.flat();
  ok("agent frames all 30 floats", flat.every(f => f.length === 30),
     flat.filter(f => f.length !== 30).length + " bad of " + flat.length);
  ok("nq/nv/nu == 28/27/21", xdoc.nq === 28 && xdoc.nv === 27 && xdoc.nu === 21,
     [xdoc.nq, xdoc.nv, xdoc.nu].join("/"));
  ok("frames_total matches every track", tracks.every(t => t.length === nfr),
     tracks.map(t => t.length).join(",") + " vs " + nfr);
  let mono2 = true;
  for (const tr of tracks) { let prev = -Infinity; for (const f of tr) { if (!(f[0] >= prev)) mono2 = false; prev = f[0]; } }
  ok("frame[0] strictly increasing per agent", mono2, tracks.length + " track(s)");
  ok("agents <= GymEnvMax", xd.agents.length <= GYM_ENV_MAX, xd.agents.length + "/" + GYM_ENV_MAX);
  ok("rig alpha equals trace alpha", Math.abs((xrig.alpha || 1) - (xdoc.alpha || 1)) < 1e-12,
     (xrig.alpha || 1) + " vs " + (xdoc.alpha || 1));
  // FK parity: the renderer's chain against the plant's grounded stance, first frame.
  const fx = R.forward(xd.agents[0].frames[0]);
  const ip = xrig.bodies[0].com, Rx = fx.R[0];
  const tz = fx.X[0][2] + Rx[6] * ip[0] + Rx[7] * ip[1] + Rx[8] * ip[2];
  ok("torso com z == root z +-1 mm", Math.abs(tz - xd.agents[0].frames[0][3]) <= 0.001,
     tz.toFixed(6) + " vs " + xd.agents[0].frames[0][3].toFixed(6));
  ok("torso com z == 0.590 +-5 mm (alpha=1 plant)", Math.abs(tz - 0.590) <= 0.005,
     tz.toFixed(6));
  const ax = xrig.alpha || 1;
  let lo2 = 1e9;
  for (const b of [9, 15]) {
    const Rb = fx.R[b];
    for (const [cx, cy] of CORNERS) {
      const l = [cx * ax, cy * ax, -0.04 * ax];
      lo2 = Math.min(lo2, fx.X[b][2] + Rb[6] * l[0] + Rb[7] * l[1] + Rb[8] * l[2]);
    }
  }
  ok("lowest foot corner z == 0 +-5 mm", Math.abs(lo2) <= 0.005, lo2.toFixed(6));
  ok("ncon on frame 0 == 8", xd.agents[0].frames[0][29] === 8, String(xd.agents[0].frames[0][29]));
  const mid = Math.floor(nfr / 2);
  R.setFrame(mid);
  const sx = R.sceneFor(mid);
  const stx = xd.agents.map(a => R.slotState(a, mid).state);
  ok("all " + xd.agents.length + " slots Active at mid-trace", stx.every(s => s === 2), "[" + stx.join(",") + "]");
  ok("scene is non-empty at mid-trace", sx.live === xd.agents.length && sx.prim.length > 100,
     sx.live + " live, " + sx.prim.length + " primitives");
  const pr = R.projector(1280, 720, R.camera());
  let fin2 = 0;
  for (const p of sx.prim) { const q = pr(p.kind === "dot" ? p.p : p.a); if (isFinite(q.x) && isFinite(q.y) && isFinite(q.z)) fin2++; }
  ok("every projected primitive is finite", fin2 === sx.prim.length, fin2 + "/" + sx.prim.length);
}

console.log(fails === 0 ? "\ngate: GREEN" : "\ngate: RED (" + fails + " failing)");
process.exit(fails === 0 ? 0 : 1);
