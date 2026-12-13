/* Primitive-exact asset kit and readable hero quad. Geometry stays on collider bounds. */
import {
  Add, BodyMatrix, Clamp, Hex, ModelMatrix, Multiply3, PhysicsPoint, PrimitiveRotation,
  QuatToR, RotateY, RotateZ, Scale, Sub, TAU, Norm,
} from './BandoMath.js';
import {Material} from './BandoTextures.js';

function MeshFromTriangles(triangles, indices = null) {
  return {
    positions: new Float32Array(triangles.positions),
    normals: new Float32Array(triangles.normals),
    uvs: new Float32Array(triangles.uvs),
    indices: new Uint16Array(indices || Array.from({length: triangles.positions.length / 3}, (_, i) => i)),
  };
}
function Builder() {
  return {positions: [], normals: [], uvs: []};
}
function Vertex(b, p, n, uv) {
  b.positions.push(...p); b.normals.push(...n); b.uvs.push(...uv);
}
function Face(b, points, normal) {
  const uv = [[0, 0], [1, 0], [1, 1], [0, 1]];
  const order = [0, 1, 2, 0, 2, 3];
  order.forEach(i => Vertex(b, points[i], normal, uv[i]));
}
export function BoxMesh() {
  const b = Builder(), x = 0.5, y = 0.5, z = 0.5;
  const faces = [
    [[-x,-y,z],[x,-y,z],[x,y,z],[-x,y,z]], [[x,-y,-z],[-x,-y,-z],[-x,y,-z],[x,y,-z]],
    [[x,-y,z],[x,-y,-z],[x,y,-z],[x,y,z]], [[-x,-y,-z],[-x,-y,z],[-x,y,z],[-x,y,-z]],
    [[-x,y,z],[x,y,z],[x,y,-z],[-x,y,-z]], [[-x,-y,-z],[x,-y,-z],[x,-y,z],[-x,-y,z]],
  ];
  const normals = [[0,0,1],[0,0,-1],[1,0,0],[-1,0,0],[0,1,0],[0,-1,0]];
  faces.forEach((f, i) => Face(b, f, normals[i]));
  return MeshFromTriangles(b);
}
export function CylinderMesh(segments = 16, innerRatio = 0, cone = false) {
  const b = Builder();
  const ring = (r, z) => Array.from({length: segments}, (_, i) => {
    const a = i / segments * TAU;
    return [Math.cos(a) * r, Math.sin(a) * r, z];
  });
  const bottom = ring(0.5, -0.5), top = cone ? ring(0.015, 0.5) : ring(0.5, 0.5);
  for (let i = 0; i < segments; i++) {
    const j = (i + 1) % segments, a = (i + 0.5) / segments * TAU;
    const n = [Math.cos(a), Math.sin(a), cone ? 0.5 : 0];
    Face(b, [bottom[i], bottom[j], top[j], top[i]], n);
    if (!cone) Face(b, [[0,0,-0.5], bottom[j], bottom[i], bottom[i]], [0,0,-1]);
    if (!cone && !innerRatio) Face(b, [[0,0,0.5], top[i], top[j], top[j]], [0,0,1]);
  }
  if (innerRatio > 0 && !cone) {
    const bi = ring(innerRatio * 0.5, -0.5), ti = ring(innerRatio * 0.5, 0.5);
    for (let i = 0; i < segments; i++) {
      const j = (i + 1) % segments, a = (i + 0.5) / segments * TAU;
      Face(b, [bi[j], bi[i], ti[i], ti[j]], [-Math.cos(a),-Math.sin(a),0]);
      Face(b, [top[i], top[j], ti[j], ti[i]], [0,0,1]);
      Face(b, [bottom[j], bottom[i], bi[i], bi[j]], [0,0,-1]);
    }
  }
  return MeshFromTriangles(b);
}
export function DiscMesh(segments = 32) {
  const b = Builder();
  for (let i=0;i<segments;i++) {
    const a=i/segments*TAU, c=(i+1)/segments*TAU;
    const points=[[0,0,0.5],[Math.cos(a)*0.5,Math.sin(a)*0.5,0.5],[Math.cos(c)*0.5,Math.sin(c)*0.5,0.5]];
    const uv=[[0.5,0.5],[0.5+Math.cos(a)*0.5,0.5+Math.sin(a)*0.5],[0.5+Math.cos(c)*0.5,0.5+Math.sin(c)*0.5]];
    points.forEach((point,j)=>Vertex(b,point,[0,0,1],uv[j]));
  }
  return MeshFromTriangles(b);
}
export function SphereMesh(rows = 10, columns = 16) {
  const b = Builder();
  const p = (r, c) => {
    const v = r / rows, u = c / columns, phi = v * Math.PI, a = u * TAU;
    return [0.5 * Math.sin(phi) * Math.cos(a), 0.5 * Math.sin(phi) * Math.sin(a), 0.5 * Math.cos(phi)];
  };
  for (let r = 0; r < rows; r++) {
    for (let c = 0; c < columns; c++) {
      const points = [p(r,c), p(r + 1,c), p(r + 1,c + 1), p(r,c + 1)];
      const uv = [[0,0],[0,1],[1,1],[1,0]], order = [0,1,2,0,2,3];
      order.forEach(i => Vertex(b, points[i], Norm(points[i]), uv[i]));
    }
  }
  return MeshFromTriangles(b);
}
export function SkyMesh(rows = 12, columns = 24) {
  const mesh = SphereMesh(rows, columns);
  return mesh;
}

function Instance(mesh, matrix, color, params, castShadow = true) {
  return {mesh, matrix, color, params, castShadow, flags: 0};
}
function ObjectMaterial(o) {
  const role = String(o.tags?.role || o.role || '').toLowerCase();
  const kind = String(o.kind || o.tags?.visual_kind || '').toLowerCase();
  if (kind === 'tree' || role.includes('trunk')) {
    return role.includes('canopy') || role.includes('crown') || role.includes('lobe') || kind === 'tree' && role === ''
      ? [Material.Foliage, 0.88, 0, 0] : [Material.Bark, 0.94, 0, 0];
  }
  if (role.includes('rock')) return [Material.Rock, 0.94, 0, 0];
  if (role.includes('parapet') || role.includes('hazard')) return [Material.Hazard, 0.65, 0.05, 0];
  if (role.includes('rebar') || role.includes('truss') || role.includes('cable') ||
      role.includes('beam') || role.includes('crossarm') || role.includes('tower_leg'))
    return [Material.Rust, 0.68, 0.58, 0];
  if (role.includes('tank') || role.includes('container')) return [Material.Container, 0.56, 0.45, 0];
  if (role.includes('pole')) return [Material.Bark, 0.93, 0, 0];
  return [Material.Concrete, 0.88, 0.03, 0];
}
function PrimitiveInstance(o, arena) {
  const shape = o.primitive || o.webgl_kind || 'box';
  const d = o.dims || {}, s = o.size || [1,1,1];
  let mesh = shape === 'rod' ? 'cylinder9' : shape;
  let size;
  if (shape === 'box') size = [d.x ?? s[0], d.y ?? s[1], d.z ?? s[2]];
  else {
    const r = d.r ?? s[0] * 0.5, h = d.h ?? s[2];
    size = [2*r, 2*r, h];
    if (shape === 'cylinder' && o.hollow) {
      const inner = o.inner_radius || d.inner_r || 0;
      mesh = `hollow${(inner / r).toFixed(3)}`;
    }
  }
  const params = ObjectMaterial(o);
  const hazard = params[0] === Material.Hazard;
  return Instance(mesh, ModelMatrix(o.center, PrimitiveRotation(o), size, arena),
    [...(hazard ? [1,1,1] : Hex(o.color)), 1], params);
}
export function SceneInstances(scene) {
  const out = [], arena = scene.arena || [64,64,16];
  // Physics ground plane, textured rather than a void grid.
  const ground = Instance('box', ModelMatrix([arena[0]/2,arena[1]/2,-0.10], [[1,0,0],[0,1,0],[0,0,1]],
    [arena[0] + 180, arena[1] + 180, 0.16], arena), [0.45,0.49,0.48,1],
    [Material.Asphalt,0.95,0,0], false);
  ground.flags = 1;
  out.push(ground);
  (scene.objects || []).forEach(o => {
    if (!o?.center) return;
    if (o.primitive || o.webgl_kind) {
      out.push(PrimitiveInstance(o, arena));
    } else if (o.kind === 'tree') {
      const h = o.height || o.size?.[2] || 6, cr = o.canopy_r || o.size?.[0] * 0.5 || 1.5;
      const tr = o.trunk_r || Math.max(0.16, cr * 0.12), cb = o.canopy_base ?? h * 0.35;
      // Exact scene_gen_v2 analytic tree colliders: one trunk + one canopy cylinder.
      if (cb > 0.02) out.push(Instance('cylinder', ModelMatrix([o.center[0],o.center[1],cb/2],
        [[1,0,0],[0,1,0],[0,0,1]], [2*tr,2*tr,cb], arena), [...Hex('#76573c'),1],
        [Material.Bark,0.94,0,0]));
      out.push(Instance('cylinder', ModelMatrix([o.center[0],o.center[1],(cb+h)/2],
        [[1,0,0],[0,1,0],[0,0,1]], [2*cr,2*cr,Math.max(0.001,h-cb)], arena),
        [...Hex(o.color || '#527d43'),1], [Material.Foliage,0.88,0,0]));
    } else {
      out.push(PrimitiveInstance({...o, primitive:'box', dims:{x:o.size[0],y:o.size[1],z:o.size[2]}}, arena));
    }
  });
  return out;
}
function PathLength(path) {
  let total = 0;
  for (let i = 1; i < path.length; i++) total += Math.hypot(...Sub(path[i], path[i-1]).slice(0,2));
  return total;
}
function SamplePath(path, fraction) {
  if (!path.length) return [4,32,1.5];
  if (path.length === 1) return path[0];
  const total = PathLength(path);
  let target = Clamp(fraction,0,1) * total;
  for (let i = 1; i < path.length; i++) {
    const a = path[i-1], b = path[i], len = Math.hypot(b[0]-a[0],b[1]-a[1]);
    if (target <= len || i === path.length-1) {
      const t = len ? Clamp(target/len,0,1) : 0;
      return [a[0]+(b[0]-a[0])*t,a[1]+(b[1]-a[1])*t,(a[2]??1.5)+((b[2]??1.5)-(a[2]??1.5))*t];
    }
    target -= len;
  }
  return path[path.length-1];
}
function NormalizeGate(g, i) {
  const center = g.center || g.position || g.pos || [0,0,1.5];
  const yaw = g.yaw ?? ((g.yaw_deg || 0) * Math.PI / 180);
  return {
    id: g.id || g.gate_id || `Gate${i+1}`, center: center.length === 2 ? [...center,1.5] : center,
    yaw, width: g.width || g.aperture_width || g.aperture?.width || 3.0,
    height: g.height || g.aperture_height || g.aperture?.height || 2.6,
    primitives: g.primitives || g.frame_primitives || null,
    visualOnly: g.visual_only !== false && !g.primitives && !g.frame_primitives,
    raw: g,
  };
}
export function NormalizeCourse(scene) {
  let path = scene.ground_reference || scene.reference_path || scene.waypoints || [];
  path = path.map(p => p.length === 2 ? [p[0],p[1],scene.flight_z || 1.5] : p);
  if (path.length < 2) path = [scene.start || [4,32,1.5], scene.goal || [60,32,1.5]];
  const source = scene.gates || scene.track?.gates || scene.track_bank?.gates || null;
  let gates;
  if (source?.length) gates = source.map(NormalizeGate);
  else {
    // The current physics server has point-to-point flight but no gate colliders.
    // These rings are deliberately translucent holograms, not implied solid geometry.
    gates = Array.from({length: 10}, (_, i) => {
      const f = (i + 1) / 10, c = SamplePath(path, f);
      const a = SamplePath(path, Math.max(0,f-0.01)), b = SamplePath(path, Math.min(1,f+0.01));
      return NormalizeGate({id:`Waypoint${i+1}`, center:c,
        yaw:Math.atan2(b[1]-a[1],b[0]-a[0]), width:3.0, height:2.6, visual_only:true}, i);
    });
  }
  return {path, gates, visualOnly: gates.every(g => g.visualOnly)};
}
function GateMatrix(g, offset, size, arena, tilt = 0) {
  const yaw = PrimitiveRotation({yaw:g.yaw});
  const co=Math.cos(tilt),si=Math.sin(tilt),r=Multiply3(yaw,[[1,0,0],[0,co,-si],[0,si,co]]);
  const c = g.center.map((v,i) => v + yaw[i][0]*offset[0] + yaw[i][1]*offset[1] + yaw[i][2]*offset[2]);
  return ModelMatrix(c, r, size, arena);
}
export function GateInstances(course, nextGate, time, flashes, arena) {
  const opaque = [], transparent = [];
  course.gates.forEach((g, i) => {
    const flash = flashes?.[i], active = i === nextGate;
    // Only non-collider fallback holograms are range-simplified. Published physical gates always render.
    if (!g.primitives?.length && (i < nextGate || i > nextGate + 2) && !(flash?.until > time)) return;
    const pulse = active ? 0.75 + Math.sin(time*4.5)*0.25 : 0.2;
    let rgb = active ? [0.05,0.75,1.0] : [0.12,0.29,0.36];
    if (flash && flash.until > time) rgb = flash.clean ? [0.1,1.0,0.38] : [1.0,0.12,0.08];
    const emissive = flash?.until > time ? 3.0 : (active ? 1.5 + pulse : 0.35);
    if (g.primitives?.length) {
      // Published gate primitives are rendered at their exact OBB/cylinder bounds.
      g.primitives.forEach(p => {
        const inst = PrimitiveInstance({...p, color:p.color || '#315d68'}, arena);
        inst.params = [Material.Metal,0.38,0.62,emissive];
        inst.color = [...rgb,1]; opaque.push(inst);
      });
    } else {
      const t=0.12, frame=[0.07,0.11,0.14,1], frameMat=[Material.Metal,0.38,0.65,0.04];
      [[0,-g.width/2,0],[0,g.width/2,0]].forEach(c=>opaque.push(Instance('box',
        GateMatrix(g,c,[0.16,t,g.height+t],arena),frame,frameMat,false)));
      [[0,0,-g.height/2],[0,0,g.height/2]].forEach(c=>opaque.push(Instance('box',
        GateMatrix(g,c,[0.16,g.width+t,t],arena),frame,frameMat,false)));
      // Thin emissive strips sit on the entry face, not outside a physical collider.
      [[-0.09,-g.width/2,0],[-0.09,g.width/2,0]].forEach(c=>opaque.push(Instance('box',
        GateMatrix(g,c,[0.018,0.026,g.height-0.06],arena),[...rgb,1],[Material.Lamp,0.2,0,emissive],false)));
      [[-0.09,0,-g.height/2],[-0.09,0,g.height/2]].forEach(c=>opaque.push(Instance('box',
        GateMatrix(g,c,[0.018,g.width-0.06,0.026],arena),[...rgb,1],[Material.Lamp,0.2,0,emissive],false)));
      const chevron=active?[1.0,0.62,0.08,1]:[...rgb,1];
      [[-0.105,-0.10,g.height/2,Math.PI/4],[-0.105,0.10,g.height/2,-Math.PI/4]].forEach(c=>opaque.push(Instance('box',
        GateMatrix(g,c.slice(0,3),[0.022,0.22,0.032],arena,c[3]),chevron,[Material.Lamp,0.2,0,active?1.8:0.3],false)));
      if(active)opaque.push(Instance('sphere',GateMatrix(g,[0,0,g.height/2+0.14],[0.16,0.16,0.16],arena),
        [0.08,0.82,1,1],[Material.Lamp,0.15,0,2.2+pulse*2],false));
    }
    const aperture = Instance('box', GateMatrix(g,[0,0,0],[0.008,g.width-0.12,g.height-0.12],arena),
      [...rgb,active ? 0.038 : 0.010], [Material.Lamp,0.2,0,emissive], false);
    aperture.flags = 3; transparent.push(aperture);
  });
  return {opaque, transparent};
}

export function DroneInstances(state, scene, owner, rotorAngles) {
  const arena = scene.arena || [64,64,16], arm = scene.drone?.arm_m || 0.18;
  const d = arm / Math.SQRT2, opaque = [], transparent = [];
  const add = (mesh, c, size, color, mat, rot = null, target = opaque) => target.push(
    Instance(mesh, BodyMatrix(state,arena,c,rot,size), color, mat, !color || color[3] === undefined || color[3] >= 1));
  add('box',[0,0,0.018],[0.13,0.095,0.014],[0.76,0.84,0.91,1],[Material.Carbon,0.3,0.25,0]);
  add('box',[0,0,-0.015],[0.12,0.085,0.012],[0.65,0.72,0.78,1],[Material.Carbon,0.34,0.2,0]);
  add('box',[-0.015,0,0.047],[0.09,0.055,0.032],[0.12,0.15,0.18,1],[Material.Container,0.58,0.1,0]);
  add('box',[-0.018,0,0.048],[0.018,0.061,0.036],[0.95,0.55,0.08,1],[Material.Hazard,0.58,0.05,0]);
  add('box',[0.005,0,0.058],[0.072,0.012,0.002],[0.15,0.82,0.95,1],[Material.Lamp,0.2,0,1.2]);
  add('box',[0.067,0,0.014],[0.047,0.052,0.04],[0.15,0.18,0.21,1],[Material.Carbon,0.35,0.3,0]);
  add('cylinder',[0.093,0,0.015],[0.027,0.027,0.019],[0.06,0.12,0.16,1],[Material.Metal,0.14,0.75,0],RotateY(Math.PI/2));
  add('sphere',[0.104,0,0.015],[0.018,0.018,0.018],[0.08,0.55,0.72,1],[Material.Lamp,0.08,0.25,0.8]);
  add('cylinder',[-0.02,0,0.076],[0.061,0.061,0.023],[0.22,0.29,0.33,1],[Material.Metal,0.27,0.75,0]);
  add('cylinder',[-0.02,0,0.089],[0.048,0.048,0.004],[0.06,0.72,0.86,1],[Material.Lamp,0.2,0.2,1.8]);
  const beacon = owner === 'intervention' ? [1.0,0.52,0.06,1] :
    owner === 'human' ? [0.08,1.0,0.48,1] : [0.85,0.12,1.0,1];
  add('sphere',[-0.055,0,0.082],[0.021,0.021,0.021],beacon,[Material.Lamp,0.2,0,3.5]);
  const rotorPositions = [];
  for (let i = 0; i < 4; i++) {
    const sx = i < 2 ? 1 : -1, sy = (i === 0 || i === 2) ? 1 : -1;
    const x = sx*d, y = sy*d, angle = Math.atan2(y,x), len = Math.hypot(x,y);
    rotorPositions.push([x,y,0.048]);
    add('box',[x*0.5,y*0.5,0.0],[len,0.018,0.012],[0.66,0.73,0.80,1],
      [Material.Carbon,0.34,0.2,0],RotateZ(angle));
    add('cylinder',[x,y,0.026],[0.043,0.043,0.032],[0.31,0.34,0.37,1],[Material.Metal,0.25,0.78,0]);
    const rpm = Clamp((state.rotors?.[i] || 0)/120,0,1);
    add('cylinder',[x,y,0.049],[0.21,0.21,0.002],[0.46,0.72,0.82,0.045+rpm*0.19],
      [Material.Lamp,0.18,0.1,0.3+rpm*0.3],null,transparent);
    add('box',[x,y,0.051],[0.197,0.010,0.002],[0.30,0.34,0.37,0.35+rpm*0.35],
      [Material.Carbon,0.3,0.3,0],RotateZ(rotorAngles[i]),transparent);
    const led = i < 2 ? (i === 0 ? [0.12,1.0,0.42,1] : [0.05,0.82,1.0,1]) : [1.0,0.08,0.055,1];
    add('sphere',[x*0.88,y*0.88,-0.012],[0.026,0.026,0.020],led,[Material.Lamp,0.2,0,3.0]);
  }
  return {opaque, transparent, rotorPositions};
}
export function MeshLibrary() {
  return {
    box: BoxMesh(), disc: DiscMesh(), cylinder: CylinderMesh(16), cylinder9: CylinderMesh(9),
    cone: CylinderMesh(9,0,true), sphere: SphereMesh(), sky: SkyMesh(),
  };
}
export function EnsureHollowMesh(library, key) {
  if (!library[key] && key.startsWith('hollow')) library[key] = CylinderMesh(24,Number(key.slice(6)));
  return library[key];
}
export function NearestColliderPoint(state, colliders) {
  if (!state || !colliders?.length) return null;
  const p = state.pos;
  let best = null, bestDistance = Infinity;
  colliders.forEach(c => {
    let q, dist;
    if (c.type === 'box') {
      const a = c.yaw || 0, co = Math.cos(a), si = Math.sin(a);
      const d = Sub(p,c.center), local = [co*d[0]+si*d[1],-si*d[0]+co*d[1],d[2]];
      const h = c.half || [0,0,0];
      const lq = local.map((v,i) => Clamp(v,-h[i],h[i]));
      const diff = Sub(local,lq); dist = Math.hypot(...diff);
      q = [c.center[0]+co*lq[0]-si*lq[1],c.center[1]+si*lq[0]+co*lq[1],c.center[2]+lq[2]];
    } else {
      const d = Sub(p,c.center), radial = Math.hypot(d[0],d[1]), r = c.radius || 0;
      const nx = radial > 1e-8 ? d[0]/radial : 1, ny = radial > 1e-8 ? d[1]/radial : 0;
      q = [c.center[0]+nx*r,c.center[1]+ny*r,Clamp(p[2],c.z0 ?? c.center[2]-c.height/2,c.z1 ?? c.center[2]+c.height/2)];
      dist = Math.hypot(...Sub(p,q));
    }
    if (dist < bestDistance) {bestDistance = dist; best = q;}
  });
  return best ? {point:best,distance:bestDistance} : null;
}
