// Copyright AStarship <https://astarship.net>.
// BodyWorld3D.js — 3D wireframe renderer for humanoids admitted through iGeek.
//
// The renderer draws an agent because an AgentSlot says it is Active, and stops
// drawing it when the slot goes Gone. It reads the 30-float frame schema of
// SimsWorld/HumanoidBridge.md §2 — [t, x,y,z, qw,qx,qy,qz, q0..q20, ncon] — plus
// the rig sidecar for forward kinematics (the frame carries qpos, not the tree).
// No library, no build step, no network beyond the two local JSON files.
"use strict";

var PAL = {
  page: "#0d1117", bg: "#161b22", ground: "#21262d", grid: "#30363d",
  torso: "#7ee787", head: "#e6edf3", arm: "#8b949e",
  left: "#58a6ff", left2: "#9ecbff", right: "#f778ba", right2: "#ffb3d9",
  joint: "#c9d1d9", accent: "#ffc857", gone: "#484f58"
};
var GYM_ENV_MAX = 8;                  // iGeek GymEnvMax / AgentSlotMax
var JOIN_FADE = 30, LEAVE_FADE = 30;  // frames of fade at the edges of a slot's life

var rig = null, doc = null, agents = [], frame = 0, playing = true;
// The deck is data: deck.json next to the trace (BenchPlantWalk --patrol writes it).
// The renderer draws what the file says and never invents a deck number.
var deck = null;
// "follow" keeps a 22-body humanoid large enough to read; "deck" frames the whole
// 330 x 78 m hull and draws each android as a marker, because at ship scale a 1.7 m
// figure is a couple of pixels.
var viewMode = "follow";
var slotRuns = {};   // agent_id -> [{from,state,to}] written by iGeek, not by us
var cam = { az: -0.9, el: 0.18, dist: 3.4, target: [0, 0, 1.2], fov: 0.95 };
var cv = null, ctx = null;

function $(id) { return document.getElementById(id); }

// ------------------------------------------------------------------ loading
function fetchJson(url) {
  return fetch(url, { cache: "no-store" }).then(function (r) {
    if (!r.ok) throw new Error(url + ": HTTP " + r.status);
    return r.json();
  });
}

// A bare trace (Prime's reference file) is one always-active agent; a lifecycle
// document carries an agents[] array. Both end up in the same shape here.
function normalize(d) {
  if (d.agents && d.agents.length) return d;
  return { alpha: d.alpha, frames_total: d.frames.length,
           source: d.source || "bare trace", adapter: "single",
           agents: [{ agent_id: 0, name: "trace", join_frame: 0, leave_frame: -1,
                      frames: d.frames }] };
}

function load() {
  // Every input is addressable so one static directory can serve several rigs:
  // ?trace=walk_trace.json&rig=walk_rig.json&slots=walk_slots.json. Defaults are
  // unchanged, so the checked-in fixture page behaves exactly as before.
  var qs = new URLSearchParams(location.search);
  return Promise.all([fetchJson(qs.get("rig") || "rig_humanoid21.json"),
                      fetchJson(qs.get("trace") || "agents_fixture.json"),
                      fetchJson(qs.get("slots") || "agents_slots.json").catch(function () { return null; }),
                      fetchJson(qs.get("deck") || "deck.json").catch(function () { return null; })])
    .then(function (r) {
      deck = r[3];   // null when there is no deck.json: the fixture page is unchanged
      if (qs.get("view") === "deck") viewMode = "deck";
      rig = r[0]; doc = normalize(r[1]); agents = doc.agents;
      // the slot table is authoritative: an agent is drawn while its slot is live
      slotRuns = {};
      if (r[2] && r[2].runs) r[2].runs.forEach(function (run) {
        (slotRuns[run.agent_id] = slotRuns[run.agent_id] || []).push(run); });
      $("src").textContent = (doc.source || "?") +
        (doc.adapter ? " · single-agent adapter" : "") +
        " · " + agents.length + " slot(s) of " + GYM_ENV_MAX;
      $("tick").max = String(doc.frames_total - 1);
      if (deck) {
        $("hud").textContent += " · deck z " + deck.z_world.toFixed(3) + " world" +
          " · walkway y " + deck.walk[1] + ".." + deck.walk[3] +
          " · turn x ±" + deck.turn_x.toFixed(0) + " · beat " + deck.beat.toFixed(1) + " m" +
          (deck.launch ? " · launch " + deck.launch[0] + ".." + deck.launch[2] + " × ±" + deck.launch[1] : "") +
          (deck.landing ? " · landing " + deck.landing[3] + "×" + deck.landing[4] + " @" +
                          (deck.landing[2] * 180 / Math.PI).toFixed(0) + "°" : "");
      }
      if (agents.length > GYM_ENV_MAX)
        $("src").textContent += "  — OVER GymEnvMax, iGeek would refuse the join";
      draw();
    }).catch(function (e) {
      $("src").textContent = "load failed: " + e.message;
    });
}

// --------------------------------------------------------------------- FK
// The plant's tree: body b sits at parent + R_parent * r[b] and turns about its
// own origin by the hinge angle q[b-1]. Verified against the grounded stance in
// gate_bodyworld3d.mjs (torso 1.243 m, lowest foot corner 0.000 m).
function rotAxis(ax, ang) {
  var x = ax[0], y = ax[1], z = ax[2], n = Math.hypot(x, y, z);
  if (n < 1e-12) return [1, 0, 0, 0, 1, 0, 0, 0, 1];
  x /= n; y /= n; z /= n;
  var c = Math.cos(ang), s = Math.sin(ang), t = 1 - c;
  return [t * x * x + c, t * x * y - s * z, t * x * z + s * y,
          t * x * y + s * z, t * y * y + c, t * y * z - s * x,
          t * x * z - s * y, t * y * z + s * x, t * z * z + c];
}
function quatMat(w, x, y, z) {
  var n = Math.hypot(w, x, y, z) || 1; w /= n; x /= n; y /= n; z /= n;
  return [1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y),
          2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x),
          2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)];
}
function mul9(a, b) {
  var o = new Array(9);
  for (var r = 0; r < 3; r++) for (var c = 0; c < 3; c++)
    o[r * 3 + c] = a[r * 3] * b[c] + a[r * 3 + 1] * b[3 + c] + a[r * 3 + 2] * b[6 + c];
  return o;
}
function mv(m, v) {
  return [m[0] * v[0] + m[1] * v[1] + m[2] * v[2],
          m[3] * v[0] + m[4] * v[1] + m[5] * v[2],
          m[6] * v[0] + m[7] * v[1] + m[8] * v[2]];
}
function forward(f) {
  var B = rig.bodies, n = B.length, X = new Array(n), R = new Array(n);
  X[0] = [f[1], f[2], f[3]];
  R[0] = quatMat(f[4], f[5], f[6], f[7]);
  for (var b = 1; b < n; b++) {
    var p = B[b].parent, off = mv(R[p], B[b].r);
    X[b] = [X[p][0] + off[0], X[p][1] + off[1], X[p][2] + off[2]];
    R[b] = mul9(R[p], rotAxis(B[b].axis, f[8 + b - 1]));
  }
  return { X: X, R: R };
}

// ---------------------------------------------------------------- lifecycle
// state: 0 Gone, 1 Joining, 2 Active, 3 Leaving — the iGeek AgentState values.
function slotState(ag, f) {
  // iGeek's admission table wins when present: state comes from AgentSlot, and a
  // Gone slot is not drawn whatever the trace file contains.
  var runs = slotRuns[ag.agent_id];
  if (runs && runs.length) {
    for (var i = 0; i < runs.length; i++) {
      var r = runs[i];
      if (f >= r.from && f < r.to) {
        if (r.state === 2) {
          var since = f - r.from, until = r.to - f;
          if (since < JOIN_FADE) return { state: 1, alpha: (since + 1) / JOIN_FADE, from: r.from };
          if (until < LEAVE_FADE) return { state: 3, alpha: (until + 1) / LEAVE_FADE, from: r.from };
          return { state: 2, alpha: 1, from: r.from };
        }
        return { state: r.state, alpha: r.state === 1 ? 0.4 : 0.6, from: r.from };
      }
    }
    return { state: 0, alpha: 0 };
  }
  var jf = ag.join_frame || 0;
  if (f < jf) return { state: 0, alpha: 0 };
  var leave = (ag.leave_frame === undefined || ag.leave_frame < 0) ? Infinity : ag.leave_frame;
  if (f >= leave) return { state: 0, alpha: 0 };
  var since = f - jf, until = leave - f;
  if (since < JOIN_FADE) return { state: 1, alpha: (since + 1) / JOIN_FADE, from: jf };
  if (until < LEAVE_FADE) return { state: 3, alpha: (until + 1) / LEAVE_FADE, from: jf };
  return { state: 2, alpha: 1, from: jf };
}

// chain colour: which of the root's two subtrees a body belongs to (leg L/R)
function chainOf() {
  var B = rig.bodies, n = B.length, rootKids = [];
  for (var b = 1; b < n; b++) if (B[b].parent === 0) rootKids.push(b);
  var chain = new Array(n);
  chain[0] = -1;
  for (var i = 0; i < rootKids.length; i++) {
    var stack = [rootKids[i]];
    while (stack.length) { var k = stack.pop(); chain[k] = i; for (var c = 1; c < n; c++) if (B[c].parent === k) stack.push(c); }
  }
  return chain;
}

// ------------------------------------------------------------------ camera
function camera() {
  var ce = Math.cos(cam.el), se = Math.sin(cam.el);
  var ca = Math.cos(cam.az), sa = Math.sin(cam.az);
  var dir = [ce * ca, ce * sa, se];
  var pos = [cam.target[0] + cam.dist * dir[0],
             cam.target[1] + cam.dist * dir[1],
             cam.target[2] + cam.dist * dir[2]];
  var view = [-dir[0], -dir[1], -dir[2]];
  var right = [-sa, ca, 0];
  var up = [right[1] * view[2] - right[2] * view[1],
            right[2] * view[0] - right[0] * view[2],
            right[0] * view[1] - right[1] * view[0]];
  return { pos: pos, view: view, right: right, up: up };
}
function dot(a, b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
function projector(W, H, c) {
  var focal = cam.fov * H;
  return function (p) {
    var v = [p[0] - c.pos[0], p[1] - c.pos[1], p[2] - c.pos[2]];
    var z = dot(v, c.view);
    var s = focal / (z || 1e-6);
    return { x: W / 2 + dot(v, c.right) * s, y: H / 2 - dot(v, c.up) * s, z: z };
  };
}

// -------------------------------------------------------------- primitives
function boxEdges(x, R, h, c, out) {
  var P = [];
  for (var i = 0; i < 8; i++) {
    var lx = (i & 1 ? 1 : -1) * h[0], ly = (i & 2 ? 1 : -1) * h[1], lz = (i & 4 ? 1 : -1) * h[2];
    var d = mv(R, [lx, ly, lz]);
    P.push([x[0] + d[0], x[1] + d[1], x[2] + d[2]]);
  }
  var E = [[0,1],[1,3],[3,2],[2,0],[4,5],[5,7],[7,6],[6,4],[0,4],[1,5],[2,6],[3,7]];
  for (var e = 0; e < E.length; e++) out.push({ kind: "line", a: P[E[e][0]], b: P[E[e][1]], w: 0.0022, c: c });
}

// The deck under the androids, every coordinate taken from deck.json. Drawn at the
// plant-frame z the trace carries; the world deck is a pure translation of it
// (17.400 m, flat), which is why z_world is printed rather than added.
function deckPrim(out) {
  var o = deck.outline, i, a, b;
  var k = (viewMode === "deck") ? 28 : 1;   // a 0.05 m line is sub-pixel at 260 m
  for (i = 0; i < o.length; i++) {
    a = o[i]; b = o[(i + 1) % o.length];
    out.push({ kind: "line", a: [a[0], a[1], 0], b: [b[0], b[1], 0], w: 0.05 * k, c: PAL.accent, alpha: 0.8 });
  }
  var s = deck.island;   // [x0,y0,x1,y1] -- solid
  var P = [[s[0], s[1]], [s[2], s[1]], [s[2], s[3]], [s[0], s[3]]];
  for (i = 0; i < 4; i++) {
    a = P[i]; b = P[(i + 1) % 4];
    out.push({ kind: "line", a: [a[0], a[1], 0], b: [b[0], b[1], 0], w: 0.05 * k, c: "#f85149", alpha: 0.9 });
  }
  var w = deck.walk;     // [x0,y0,x1,y1] walkable strip
  for (i = 0; i < 2; i++) {
    var y = i ? w[3] : w[1];
    out.push({ kind: "line", a: [w[0], y, 0], b: [w[2], y, 0], w: 0.03 * k, c: PAL.ground, alpha: 0.95 });
  }
  out.push({ kind: "line", a: [w[0], w[1], 0], b: [w[0], w[3], 0], w: 0.03 * k, c: PAL.ground, alpha: 0.95 });
  out.push({ kind: "line", a: [w[2], w[1], 0], b: [w[2], w[3], 0], w: 0.03 * k, c: PAL.ground, alpha: 0.95 });
  // the two plane surfaces, straight from the record: launch run and, rotated by its
  // own axis heading, the 180 x 30 m landing area. Nothing here is a literal.
  if (deck.launch) {
    var L4 = deck.launch, Q4 = [[L4[0], L4[1]], [L4[2], L4[1]], [L4[2], L4[3]], [L4[0], L4[3]]];
    for (i = 0; i < 4; i++) {
      a = Q4[i]; b = Q4[(i + 1) % 4];
      out.push({ kind: "line", a: [a[0], a[1], 0], b: [b[0], b[1], 0], w: 0.03 * k, c: PAL.left, alpha: 0.75 });
    }
  }
  if (deck.landing) {
    var G5 = deck.landing, ca = Math.cos(G5[2]), sa = Math.sin(G5[2]);
    var cn = function (ss, tt) { return [G5[0] + ss * ca - tt * sa, G5[1] + ss * sa + tt * ca, 0]; };
    var R4 = [cn(0, -0.5 * G5[4]), cn(G5[3], -0.5 * G5[4]), cn(G5[3], 0.5 * G5[4]), cn(0, 0.5 * G5[4])];
    for (i = 0; i < 4; i++) {
      a = R4[i]; b = R4[(i + 1) % 4];
      out.push({ kind: "line", a: [a[0], a[1], 0], b: [b[0], b[1], 0], w: 0.03 * k, c: PAL.right, alpha: 0.7 });
    }
  }
  var cy = 0.5 * (w[1] + w[3]);
  for (var x = Math.ceil(w[0] / 10) * 10; x <= w[2]; x += 10)          // 10 m ticks: readable scale
    out.push({ kind: "line", a: [x, cy - 0.9, 0], b: [x, cy + 0.9, 0], w: 0.02, c: PAL.grid });
  if (deck.turn_x !== undefined) {
    [-deck.turn_x, deck.turn_x].forEach(function (tx) {
      out.push({ kind: "line", a: [tx, w[1], 0], b: [tx, w[3], 0], w: 0.045, c: PAL.accent, alpha: 0.6 });
    });
  }
}

function sceneFor(f) {
  var prim = [], roots = [];
  var g = 0.45, a = rig.alpha || 1;
  if (deck) { deckPrim(prim); }
  else for (var i = -5; i <= 5; i++) {
    prim.push({ kind: "line", a: [i * g, -2.6, 0], b: [i * g, 2.6, 0], w: 0.004, c: PAL.grid });
    prim.push({ kind: "line", a: [-2.6, i * g, 0], b: [2.6, i * g, 0], w: 0.004, c: PAL.grid });
  }
  var chain = chainOf();
  var live = 0;
  for (var k = 0; k < agents.length; k++) {
    var ag = agents[k], st = slotState(ag, f);
    if (st.state === 0) continue;                     // slot Gone: not drawn, not counted
    live++;
    // the trace starts when the slot started: elapsed frames, not global frames
    var t0 = st.from || 0;
    var fr = ag.frames[Math.max(0, Math.min(f - t0, ag.frames.length - 1))];
    if (!fr) continue;
    var F = forward(fr), X = F.X, R = F.R;
    roots.push(X[0]);
    var col = chain[k % chain.length] === 0 ? PAL.left : PAL.right;
    var col2 = chain[k % chain.length] === 0 ? PAL.left2 : PAL.right2;
    // bones, thicker toward the root
    for (var b = 1; b < X.length; b++) {
      var p = rig.bodies[b].parent;
      var c = b === 0 ? PAL.torso : (chain[b] === 0 ? col : (chain[b] === 1 ? PAL.right : PAL.arm));
      if (chain[b] === 0) c = PAL.left; else if (chain[b] === 1) c = PAL.right;
      if (b === X.length - 1) c = col2;
      prim.push({ kind: "line", a: X[p], b: X[b], w: 0.010, c: c, alpha: st.alpha });
    }
    // joint discs where the plant has bodies
    for (var j = 0; j < X.length; j++)
      prim.push({ kind: "dot", p: X[j], r: 0.014, c: PAL.joint, alpha: st.alpha });
    // torso box: half-extents from the offset to its farthest child, not invented
    var hx = 0, hy = 0, hz = 0;
    for (var c2 = 1; c2 < X.length; c2++) if (rig.bodies[c2].parent === 0) {
      hx = Math.max(hx, Math.abs(rig.bodies[c2].r[0]));
      hy = Math.max(hy, Math.abs(rig.bodies[c2].r[1]));
      hz = Math.max(hz, Math.abs(rig.bodies[c2].r[2]));
    }
    boxEdges(X[0], R[0], [Math.max(hx, 0.05) * 1.6, Math.max(hy, 0.05) * 1.8, Math.max(hz, 0.12) * 1.2],
             PAL.torso, prim);
    // foot boxes from the documented corner table (±0.11, ±0.05, −0.04)·alpha
    for (var fb = 1; fb < X.length; fb++) {
      var kids = 0;
      for (var q = 1; q < X.length; q++) if (rig.bodies[q].parent === fb) kids++;
      if (kids === 0 && Math.abs(X[fb][2] - 0) < 0.30 * a) {
        boxEdges(X[fb], R[fb], [0.11 * a, 0.05 * a, 0.02 * a], col2, prim);
      }
    }
    // ground shadow: honest projection of the root, no fake physics
    prim.push({ kind: "dot", p: [X[0][0], X[0][1], 0.002], r: 0.09 * (st.alpha), c: "#2b3340", alpha: st.alpha });
  }
  if (deck && viewMode === "deck") {
    for (var m = 0; m < roots.length; ++m) {
      prim.push({ kind: "dot", p: [roots[m][0], roots[m][1], 0.1], r: 3.0, c: PAL.accent });
      prim.push({ kind: "line", a: [roots[m][0], roots[m][1], 0],
                  b: [roots[m][0], roots[m][1], 22.0], w: 0.9, c: PAL.accent, alpha: 0.9 });
    }
  }
  return { prim: prim, live: live, roots: roots };
}

// Frame the walkers, not the ship: at 330 x 78 m of deck an android is a speck.
function fitCamera(roots) {
  var n = roots.length, cx = 0, cy = 0, i, sp = 0;
  for (i = 0; i < n; i++) { cx += roots[i][0]; cy += roots[i][1]; }
  cx /= n; cy /= n;
  for (i = 0; i < n; i++)
    sp = Math.max(sp, Math.hypot(roots[i][0] - cx, roots[i][1] - cy));
  cam.target = [cx, cy, 0.85];
  cam.dist = Math.max(3.0, Math.min(9.0, 2.6 * Math.max(sp, 1.6)));
}

// The whole hull: 330 m long, 78 m abeam, island on the starboard side.
function fitDeckView() {
  cam.target = [0, 0, 2.0];
  cam.dist = 330;
  if (cam.el < 0.5) cam.el = 0.62;
}

// -------------------------------------------------------------------- draw
function draw() {
  if (!ctx) return;
  var dpr = window.devicePixelRatio || 1;
  var W = cv.clientWidth, H = cv.clientHeight;
  if (cv.width !== Math.round(W * dpr) || cv.height !== Math.round(H * dpr)) {
    cv.width = Math.round(W * dpr); cv.height = Math.round(H * dpr);
  }
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
  ctx.fillStyle = PAL.bg; ctx.fillRect(0, 0, W, H);

  var sc = sceneFor(frame);
  if (deck && viewMode === "deck") fitDeckView();
  else if (deck && sc.roots.length) fitCamera(sc.roots);
  var c = camera(), proj = projector(W, H, c), items = [];
  sc.prim.forEach(function (p) {
    var al = p.alpha === undefined ? 1 : p.alpha;
    if (p.kind === "line") {
      var A = proj(p.a), B = proj(p.b);
      if (A.z < 0.08 && B.z < 0.08) return;
      items.push({ z: (A.z + B.z) / 2, f: function () {
        ctx.globalAlpha = al; ctx.strokeStyle = p.c; ctx.lineCap = "round";
        ctx.lineWidth = Math.max(0.6, p.w * 2 * (cam.fov * H) / ((A.z + B.z) / 2));
        ctx.beginPath(); ctx.moveTo(A.x, A.y); ctx.lineTo(B.x, B.y); ctx.stroke();
      } });
    } else if (p.kind === "dot") {
      var C = proj(p.p);
      if (C.z < 0.08) return;
      items.push({ z: C.z, f: function () {
        ctx.globalAlpha = al; ctx.fillStyle = p.c;
        ctx.beginPath(); ctx.arc(C.x, C.y, Math.max(1.2, p.r * (cam.fov * H) / C.z), 0, 6.2832); ctx.fill();
      } });
    }
  });
  items.sort(function (x, y) { return y.z - x.z; }).forEach(function (it) { it.f(); });
  ctx.globalAlpha = 1;

  // HUD: slot table, driven by the same lifecycle the draw used
  var rows = "", na = 0, nj = 0, nl = 0;
  agents.forEach(function (ag) {
    var s = slotState(ag, frame);
    if (s.state === 2) na++; else if (s.state === 1) nj++; else if (s.state === 3) nl++;
    var nm = ["Gone", "Joining", "Active", "Leaving"][s.state];
    rows += "<tr><td>" + ag.agent_id + "</td><td>" + ag.name + "</td><td>" +
            nm + "</td><td>" + (s.alpha).toFixed(2) + "</td></tr>";
  });
  $("slots").innerHTML = "<tr><th>id</th><th>name</th><th>state</th><th>α</th></tr>" + rows;
  $("hud").textContent = "frame " + (frame + 1) + "/" + doc.frames_total +
    " · active " + na + " · joining " + nj + " · leaving " + nl +
    " · drawing " + sc.live + " · capacity " + GYM_ENV_MAX;
  $("tick").value = String(frame);
}

// ---------------------------------------------------------------- controls
function bind() {
  cv = $("cv"); ctx = cv.getContext("2d");
  $("tick").oninput = function (e) { frame = parseInt(e.target.value, 10); draw(); };
  var vb = $("view");
  if (vb) vb.onclick = function () {
    viewMode = (viewMode === "deck") ? "follow" : "deck";
    vb.textContent = (viewMode === "deck") ? "follow view" : "deck view";
    draw();
  };
  $("play").onclick = function () {
    playing = !playing; $("play").textContent = playing ? "pause" : "play";
  };
  var drag = null;
  cv.onmousedown = function (e) { drag = { x: e.clientX, y: e.clientY, az: cam.az, el: cam.el }; };
  window.onmouseup = function () { drag = null; };
  window.onmousemove = function (e) {
    if (!drag) return;
    cam.az = drag.az - (e.clientX - drag.x) * 0.008;
    cam.el = Math.max(-1.2, Math.min(1.2, drag.el + (e.clientY - drag.y) * 0.006));
    draw();
  };
  cv.onwheel = function (e) { e.preventDefault(); cam.dist = Math.max(1.2, Math.min(12, cam.dist * (1 + e.deltaY * 0.001))); draw(); };
  window.addEventListener("resize", draw);
  (function tickLoop() {
    if (playing && doc) { frame = (frame + 1) % doc.frames_total; draw(); }
    setTimeout(tickLoop, 33);
  })();
}

// Node loads this file for the gate (gate_bodyworld3d.mjs); the browser boots it.
if (typeof document !== "undefined" && typeof location !== "undefined") { bind(); load(); }
if (typeof module !== "undefined" && module.exports) {
  module.exports = {
    forward: forward, slotState: slotState, chainOf: chainOf, normalize: normalize,
    sceneFor: sceneFor, camera: camera, projector: projector, PAL: PAL,
    setScene: function (r, d) { rig = r; doc = normalize(d); agents = doc.agents; return doc; },
    setFrame: function (f) { frame = f; return frame; },
    setSlotRuns: function (o) { slotRuns = o || {}; },
    draw: draw, bind: bind, load: load,
    setDeck: function (d) { deck = d || null; return deck; },
    fitCamera: function (roots) { fitCamera(roots); return cam; },
    camState: function () { return cam; }
  };
}
