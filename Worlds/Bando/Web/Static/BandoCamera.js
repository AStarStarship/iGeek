/* Spring cameras, FPV PiP, trail ribbons, and educational vector overlays. */
import {
  Add, BodyDirection, BodyPoint, Clamp, Cross, Mix3, Norm, PhysicsDirection, PhysicsPoint,
  QuatToR, Scale, Sub, TAU,
} from './BandoMath.js';

function SegmentFraction(a,b,collider,pad=0.10){
  let start,end;const center=collider.center,yaw=collider.yaw||0;
  if(collider.type==='box'&&yaw){
    const co=Math.cos(-yaw),si=Math.sin(-yaw);
    const turn=p=>{const d=Sub(p,center);return [co*d[0]-si*d[1],si*d[0]+co*d[1],d[2]];};
    start=turn(a);end=turn(b);
  }else{start=Sub(a,center);end=Sub(b,center);}
  const half=collider.type==='box'?collider.half:[collider.radius,collider.radius,(collider.height||0)*0.5];
  if(!half)return 1;
  const d=Sub(end,start);let lo=0,hi=1;
  for(let k=0;k<3;k++){
    const h=half[k]+pad;
    if(Math.abs(d[k])<1e-8){if(Math.abs(start[k])>h)return 1;continue;}
    let t0=(-h-start[k])/d[k],t1=(h-start[k])/d[k];
    if(t0>t1)[t0,t1]=[t1,t0];lo=Math.max(lo,t0);hi=Math.min(hi,t1);
    if(lo>hi)return 1;
  }
  return hi>=0&&lo<=1?Clamp(lo,0,1):1;
}
function UnobstructedEye(target,desired,colliders){
  let fraction=1;for(const c of colliders)fraction=Math.min(fraction,SegmentFraction(target,desired,c));
  if(fraction>.28)return Mix3(target,desired,Math.max(.12,fraction-.06));
  const overhead=Add(target,[0,1.35,0]);let overheadFraction=1;
  for(const c of colliders)overheadFraction=Math.min(overheadFraction,SegmentFraction(target,overhead,c));
  return overheadFraction>.55?Mix3(target,overhead,overheadFraction-.08):null;
}

export const CameraModes = ['CHASE','FPV','ORBIT','TACTICAL'];
export class CameraSuite {
  constructor(){
    this.index=0;this.orbitYaw=0.65;this.orbitPitch=0.40;this.orbitDistance=5.5;
    this.chaseEye=null;this.chaseTarget=null;this.lastMode='CHASE';
  }
  Cycle(){this.index=(this.index+1)%CameraModes.length;this.lastMode=this.Name;return this.Name;}
  get Name(){return CameraModes[this.index];}
  Drag(dx,dy){if(this.Name!=='ORBIT')this.index=2;this.orbitYaw-=dx*0.006;
    this.orbitPitch=Clamp(this.orbitPitch+dy*0.005,-0.1,1.35);}
  Zoom(delta){this.orbitDistance=Clamp(this.orbitDistance*Math.exp(delta*0.001),1.6,18);}
  Fpv(state,scene){const eye=BodyPoint(state,[0.112,0,0.038],scene.arena);
    return {name:'FPV',eye,target:Add(eye,BodyDirection(state,[1,0,-0.055])),
      up:BodyDirection(state,[0,0,1]),fov:96};}
  Update(dt,state,scene){
    if(this.sceneId!==scene.scene_id){this.sceneId=scene.scene_id;this.chaseEye=null;this.chaseTarget=null;}
    const p=PhysicsPoint(state.pos,scene.arena),mode=this.Name;let camera;
    if(mode==='FPV')camera=this.Fpv(state,scene);
    else if(mode==='ORBIT'){
      const cp=Math.cos(this.orbitPitch),offset=[Math.cos(this.orbitYaw)*cp*this.orbitDistance,
        Math.sin(this.orbitPitch)*this.orbitDistance,Math.sin(this.orbitYaw)*cp*this.orbitDistance];
      const eye=Add(p,offset);eye[1]=Math.max(0.28,eye[1]);camera={name:mode,eye,target:p,up:[0,1,0],fov:65};
    }else if(mode==='TACTICAL'){
      camera={name:mode,eye:[p[0],Math.max(25,p[1]+24),p[2]+0.01],target:p,up:[0,0,-1],fov:58};
    }else{
      const desired=BodyPoint(state,[-1.25,0,0.46],scene.arena);desired[1]=Math.max(0.3,desired[1]);
      const target=BodyPoint(state,[0.24,0,0.03],scene.arena);
      const safe=UnobstructedEye(target,desired,scene.colliders||[]);
      if(!safe){camera=this.Fpv(state,scene);camera.name='CHASE';this.chaseEye=camera.eye;this.chaseTarget=camera.target;}
      else{
        if(!this.chaseEye){this.chaseEye=safe;this.chaseTarget=target;}
        const a=1-Math.exp(-dt*8.5),b=1-Math.exp(-dt*12);
        this.chaseEye=Mix3(this.chaseEye,safe,a);this.chaseTarget=Mix3(this.chaseTarget,target,b);
      }
      if(!camera)camera={name:mode,eye:this.chaseEye,target:this.chaseTarget,up:[0,1,0],fov:72};
    }
    this.lastMode=mode;return {main:camera,pip:mode==='FPV'?null:this.Fpv(state,scene)};
  }
}
export class TrailRibbons {
  constructor(){this.trails=[[],[],[],[]];this.elapsed=0;}
  Reset(){this.trails.forEach(t=>t.length=0);this.elapsed=0;}
  Update(dt,state,scene,rotorPositions){
    this.elapsed+=dt;if(this.elapsed<0.025)return;this.elapsed=0;
    rotorPositions.forEach((local,i)=>{
      const trail=this.trails[i];trail.push({p:BodyPoint(state,local,scene.arena),age:0});
      if(trail.length>72)trail.shift();
    });
    this.trails.forEach(trail=>trail.forEach(x=>x.age+=0.025));
  }
  Lines(){const out=[];this.trails.forEach(trail=>{
    for(let i=1;i<trail.length;i++){
      const f=i/trail.length;out.push({a:trail[i-1].p,b:trail[i].p,color:[0.12,0.68,0.90,f*0.24]});
    }
  });return out;}
}
function Segment(a,b,color){return {a,b,color};}
function Ring(center,radius,color,plane=0){
  const lines=[];let prev=null;
  for(let i=0;i<=32;i++){
    const a=i/32*TAU,u=Math.cos(a)*radius,v=Math.sin(a)*radius;
    const p=plane===0?[center[0]+u,center[1]+v,center[2]]:
      plane===1?[center[0]+u,center[1],center[2]+v]:[center[0],center[1]+u,center[2]+v];
    if(prev)lines.push(Segment(prev,p,color));prev=p;
  }
  return lines;
}
function GateChevron(gate,arena){
  const n=[Math.cos(gate.yaw),Math.sin(gate.yaw),0],side=[-n[1],n[0],0];
  const c=[gate.center[0],gate.center[1],gate.center[2]+gate.height*0.27];
  const tip=Add(c,Scale(n,0.42)),back=Add(c,Scale(n,-0.22));
  const left=Add(back,Scale(side,0.26)),right=Add(back,Scale(side,-0.26));
  const color=[0.12,0.90,1.0,0.85];
  return [[left,tip],[right,tip],[Add(c,Scale(n,-0.50)),tip]].map(([a,b])=>
    Segment(PhysicsPoint(a,arena),PhysicsPoint(b,arena),color));
}
export function OverlayLines({scene,state,course,nextGate,options,nearest,trails,appliedAction,sensor}){
  const out=[],arena=scene.arena;
  const line=(a,b,color)=>out.push(Segment(PhysicsPoint(a,arena),PhysicsPoint(b,arena),color));
  if(options.trajectory){
    for(let i=1;i<course.path.length;i++)line(course.path[i-1],course.path[i],[0.20,0.72,0.76,0.25]);
    if(nextGate<course.gates.length){
      const g=course.gates[nextGate];line(state.pos,g.center,[0.90,0.18,1.0,0.85]);
      out.push(...GateChevron(g,arena));
    }
  }
  (scene.objects||[]).filter(o=>o.hollow).forEach(o=>{
    const r=o.inner_radius||o.dims?.inner_r||0,h=o.dims?.h||o.size[2];
    [o.center[2]-h/2+0.03,o.center[2],o.center[2]+h/2+0.025].forEach(z=>{
      for(let i=0;i<32;i++){
        const a=i/32*TAU,b=(i+1)/32*TAU;
        line([o.center[0]+Math.cos(a)*r,o.center[1]+Math.sin(a)*r,z],
          [o.center[0]+Math.cos(b)*r,o.center[1]+Math.sin(b)*r,z],[0.12,0.75,0.95,0.42]);
      }
    });
  });
  if(options.clearance&&nearest){
    const color=nearest.distance<0.65?[1,0.16,0.08,0.9]:[0.1,0.95,0.58,0.65];
    line(state.pos,nearest.point,color);
    if(nearest.distance<8){const c=PhysicsPoint(state.pos,arena),r=Math.max(0.04,nearest.distance);
      out.push(...Ring(c,r,color,0),...Ring(c,r,color,1),...Ring(c,r,color,2));}
  }
  if(options.forces){
    const center=PhysicsPoint(state.pos,arena),thrust=Norm(BodyDirection(state,[0,0,1]));
    out.push(Segment(center,Add(center,Scale(thrust,0.25+(appliedAction?.thr||0)*1.1)),[1.0,0.72,0.10,0.92]));
    out.push(Segment(center,Add(center,Scale(PhysicsDirection(state.vel),0.18)),[0.18,0.85,1.0,0.9]));
  }
  if(trails)out.push(...trails.Lines());
  if(sensor?.points){
    sensor.points.slice(0,2048).forEach(p=>{const q=PhysicsPoint(p,arena),d=0.035;
      out.push(Segment([q[0]-d,q[1],q[2]],[q[0]+d,q[1],q[2]],[0.85,0.25,1.0,0.75]));
      out.push(Segment([q[0],q[1]-d,q[2]],[q[0],q[1]+d,q[2]],[0.85,0.25,1.0,0.75]));});
  }
  return out;
}
