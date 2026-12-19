// Headless execution of the real draw() path: a recording 2D context, no browser.
const fs = require("fs");
let strokes = 0, fills = 0, arcs = 0, polys = 0, lastAlpha = 1;
const ctx = {
  setTransform(){}, clearRect(){}, fillRect(){}, beginPath(){}, closePath(){},
  moveTo(){}, lineTo(){ strokes++; }, stroke(){}, fill(){ fills++; },
  arc(){ arcs++; }, fillText(){}, save(){}, restore(){},
  set globalAlpha(v){ lastAlpha = v; }, get globalAlpha(){ return lastAlpha; }
};
function elem(id){
  return { id, style:{}, textContent:"", innerHTML:"", value:"0", max:"0",
           clientWidth:900, clientHeight:620, width:900, height:620,
           getContext(){ return ctx; }, addEventListener(){}, setAttribute(){},
           oninput:null, onclick:null, onmousedown:null, onwheel:null,
           getBoundingClientRect(){ return {left:0,top:0,width:900,height:620}; } };
}
const nodes = {};
global.document = { getElementById(id){ return nodes[id] || (nodes[id] = elem(id)); },
                    createElement(){ return elem("x"); }, addEventListener(){} };
global.window = { devicePixelRatio:1, addEventListener(){}, onmouseup:null, onmousemove:null };
global.setTimeout = () => 0;                       // stop the animation loop
global.location = { search: "" };
global.fetch = () => Promise.reject(new Error("smoke: offline"));

const R = require("./BodyWorld3D.js");
const rig = JSON.parse(fs.readFileSync("rig_humanoid21.json"));
const doc = JSON.parse(fs.readFileSync("agents_fixture.json"));
const slotsDoc = JSON.parse(fs.readFileSync("agents_slots.json"));
const by = {}; slotsDoc.runs.forEach(r => (by[r.agent_id] = by[r.agent_id] || []).push(r));
R.setSlotRuns(by);
R.bind();                                          // real bind(), real canvas path
R.setScene(rig, doc);

function at(f){
  strokes = fills = arcs = polys = 0;
  R.setFrame(f); R.draw();
  return { strokes, fills, arcs, alpha: lastAlpha, hud: nodes["hud"].textContent };
}
const a = at(0), b = at(689), c = at(1033);
console.log("frame    0 : lineTo", String(a.strokes).padStart(4), " fills", String(a.fills).padStart(3), " arcs", String(a.arcs).padStart(3), " |", a.hud);
console.log("frame  689 : lineTo", String(b.strokes).padStart(4), " fills", String(b.fills).padStart(3), " arcs", String(b.arcs).padStart(3), " |", b.hud);
console.log("frame 1033 : lineTo", String(c.strokes).padStart(4), " fills", String(c.fills).padStart(3), " arcs", String(c.arcs).padStart(3), " |", c.hud);
let fails = 0;
function ok(n, cond, d){ if(!cond) fails++; console.log((cond?"  PASS ":"  FAIL ")+n+(d?"  "+d:"")); }
// exact budget, not a threshold: 22 grid lines + per live agent (21 bones + 3 boxes x 12 edges)
const GRID = 22, PER_AGENT = 21 + 3*12;
function expect(live){ return GRID + live*PER_AGENT; }
ok("frame   0 segments == 22 + 1*57", a.strokes === expect(1), a.strokes + " vs " + expect(1));
ok("frame 689 segments == 22 + 4*57", b.strokes === expect(4), b.strokes + " vs " + expect(4));
ok("frame1033 segments == 22 + 2*57", c.strokes === expect(2), c.strokes + " vs " + expect(2));
ok("3 agents draw more than 1", b.strokes > a.strokes, b.strokes + " > " + a.strokes);
ok("a Gone slot reduces the draw", c.strokes < b.strokes, c.strokes + " < " + b.strokes);
ok("joint discs: 22 per agent + 1 shadow", b.arcs === 4*(22+1), b.arcs + " arcs");
ok("HUD counts match the slot table", /active 4/.test(b.hud) && /active 2/.test(c.hud), b.hud.slice(0,46));
process.exit(fails ? 1 : 0);
