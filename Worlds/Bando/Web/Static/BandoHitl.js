/* HG-DAgger control ownership and synchronized, NPZ-ready HITL episode capture. */
import {AngleWrap, Clamp, Deadzone, Dot, Lerp, Norm, QuatToR, Sub} from './BandoMath.js';

const Typing = target => target && (target.tagName==='INPUT'||target.tagName==='SELECT'||target.tagName==='TEXTAREA'||target.isContentEditable);
export class InputController {
  constructor(){
    this.keys=new Set();this.throttle=0.36;this.roll=0;this.pitch=0;this.yaw=0;
    this.connected=false;this.gamepadId='';this.previousPadThrottle=null;this.padActive=false;
    window.addEventListener('keydown',e=>{if(!Typing(e.target))this.keys.add(e.code);});
    window.addEventListener('keyup',e=>{if(!Typing(e.target))this.keys.delete(e.code);});
    window.addEventListener('blur',()=>{this.keys.clear();this.roll=this.pitch=this.yaw=0;});
    window.addEventListener('gamepadconnected',e=>{this.connected=true;this.gamepadId=e.gamepad.id;this.previousPadThrottle=null;});
    window.addEventListener('gamepaddisconnected',()=>{this.connected=false;this.gamepadId='';this.previousPadThrottle=null;});
  }
  Down(...codes){return codes.some(c=>this.keys.has(c));}
  Read(dt){
    let activity=false,pad=null;
    const pads=navigator.getGamepads?navigator.getGamepads():[];
    for(const p of pads||[])if(p){pad=p;break;}
    let padRoll=0,padPitch=0,padYaw=0,padThrottle=this.throttle,padMotion=false;
    if(pad){
      this.connected=true;this.gamepadId=pad.id;
      padYaw=Deadzone(pad.axes[0]||0,0.10);padRoll=Deadzone(pad.axes[2]||0,0.10);
      padPitch=Deadzone(-(pad.axes[3]||0),0.10);padThrottle=Clamp((1-(pad.axes[1]||0))/2,0,1);
      if(this.previousPadThrottle===null)this.previousPadThrottle=padThrottle;
      padMotion=Math.abs(padThrottle-this.previousPadThrottle)>0.006;this.previousPadThrottle=padThrottle;
      if(Math.abs(padRoll)>0.02||Math.abs(padPitch)>0.02||Math.abs(padYaw)>0.02||padMotion)activity=true;
    }else{this.connected=false;this.gamepadId='';this.previousPadThrottle=null;}
    const throttleDirection=(this.Down('KeyW')?1:0)-(this.Down('KeyS')?1:0);
    if(throttleDirection){this.throttle=Clamp(this.throttle+throttleDirection*dt*0.48,0,1);activity=true;}
    const keyRoll=(this.Down('ArrowRight')?1:0)-(this.Down('ArrowLeft')?1:0);
    const keyPitch=(this.Down('ArrowUp')?1:0)-(this.Down('ArrowDown')?1:0);
    const keyYaw=(this.Down('KeyD','ShiftRight')?1:0)-(this.Down('KeyA','ShiftLeft')?1:0);
    if(keyRoll||keyPitch||keyYaw)activity=true;
    const blend=1-Math.exp(-dt*13);
    this.roll=Lerp(this.roll,keyRoll*0.78,blend);this.pitch=Lerp(this.pitch,keyPitch*0.78,blend);
    this.yaw=Lerp(this.yaw,keyYaw*0.72,blend);
    if(pad&&(Math.abs(padRoll)>0.01||Math.abs(padPitch)>0.01||Math.abs(padYaw)>0.01||padMotion)){
      this.roll=padRoll;this.pitch=padPitch;this.yaw=padYaw;this.throttle=padThrottle;
    }
    const action={thr:this.throttle,yaw:this.yaw,roll:this.roll,pitch:this.pitch};
    return {human:action,activity,connected:this.connected,gamepad:this.gamepadId,pad};
  }
  Reset(state=null){this.throttle=0.36;this.roll=this.pitch=this.yaw=0;this.keys.clear();}
}
function CloneAction(a){return {thr:+a.thr,yaw:+a.yaw,roll:+a.roll,pitch:+a.pitch};}
function MixAction(a,b,t){return {thr:Lerp(a.thr,b.thr,t),yaw:Lerp(a.yaw,b.yaw,t),roll:Lerp(a.roll,b.roll,t),pitch:Lerp(a.pitch,b.pitch,t)};}
function ArrayAction(a){return [a.thr,a.yaw,a.roll,a.pitch].map(v=>Math.round(v*100000)/100000);}
export class WaypointAutopilot {
  constructor(){this.path=[];this.index=0;this.completed=false;this.target=null;}
  Reset(course,state=null){this.path=course?.path||[];this.index=0;this.completed=false;this.target=null;
    if(state&&this.path.length>1){let best=Infinity;for(let i=0;i<this.path.length;i++){
      const d=Math.hypot(...Sub(this.path[i],state.pos).slice(0,2));if(d<best){best=d;this.index=Math.min(i,this.path.length-1);}}}}
  Counterfactual(state){const saved={index:this.index,completed:this.completed,target:this.target};
    const action=this.Control(state,0.01);this.index=saved.index;this.completed=saved.completed;this.target=saved.target;return action;}
  Control(state,dt){
    if(!this.path.length)return {thr:0.5,yaw:0,roll:0,pitch:0,mode:'AltHold'};
    while(this.index<this.path.length-1){
      const d=Math.hypot(...Sub(this.path[this.index+1],state.pos).slice(0,2));if(d>1.15)break;this.index++;
    }
    const target=this.path[Math.min(this.index+2,this.path.length-1)];this.target=target;
    const delta=Sub(target,state.pos),distance=Math.hypot(delta[0],delta[1]);
    const final=this.path[this.path.length-1],finalDistance=Math.hypot(...Sub(final,state.pos).slice(0,2));
    if(finalDistance<0.85&&this.index>=this.path.length-2)this.completed=true;
    const speed=this.completed?0:Math.min(2.5,0.65+distance*0.75);
    const desired=distance>0.001?[delta[0]/distance*speed,delta[1]/distance*speed]:[0,0];
    let ax=(delta[0]*0.62+(desired[0]-state.vel[0])*0.95);
    let ay=(delta[1]*0.62+(desired[1]-state.vel[1])*0.95);
    const r=QuatToR(state.quat),yaw=Math.atan2(r[1][0],r[0][0]),co=Math.cos(yaw),si=Math.sin(yaw);
    const bodyX=co*ax+si*ay,bodyY=-si*ax+co*ay;
    const heading=distance>0.25?Math.atan2(delta[1],delta[0]):yaw;
    const yawError=AngleWrap(heading-yaw);
    return {
      thr:Clamp(0.5+(target[2]-state.pos[2])*0.20-state.vel[2]*0.095,0.18,0.82),
      yaw:Clamp(yawError*1.25-state.ang_vel[2]*0.24,-0.65,0.65),
      roll:Clamp(-bodyY/9.81,-0.48,0.48),pitch:Clamp(bodyX/9.81,-0.48,0.48),mode:'AltHold',
    };
  }
}
export class HitlControl {
  constructor(course){this.mode='assist';this.flightMode='Angle';this.owner='autopilot';this.intervention=false;this.idle=0;this.handback=0;
    this.autopilot=new WaypointAutopilot();this.autopilot.Reset(course);this.lastInput=null;}
  Reset(course,state){this.autopilot.Reset(course,state);this.idle=0;this.handback=0;
    this.owner=this.mode==='manual'?'human':'autopilot';this.intervention=false;}
  SetFlightMode(mode){if(['Acro','Angle','AltHold'].includes(mode))this.flightMode=mode;}
  SetMode(mode,state,course){if(!['manual','autopilot','assist'].includes(mode))return;this.mode=mode;
    this.owner=mode==='manual'?'human':'autopilot';this.intervention=false;this.idle=0;this.handback=0;this.autopilot.Reset(course,state);}
  Toggle(state,course){this.SetMode(this.owner==='human'?'assist':'manual',state,course);}
  Update(input,state,dt,course){
    this.lastInput=input;const human=input.human,auto=this.autopilot.Control(state,dt);
    if(this.mode==='manual'){this.owner='human';this.intervention=false;this.handback=0;
      return {human,autopilot:auto,applied:human,mode:this.flightMode,owner:this.owner,intervention:false};}
    if(this.mode==='autopilot'){this.owner='autopilot';this.intervention=false;this.handback=0;
      return {human,autopilot:auto,applied:auto,mode:'AltHold',owner:this.owner,intervention:false};}
    if(input.activity){if(this.owner!=='intervention')this.handback=0;this.owner='intervention';this.intervention=true;this.idle=0;}
    else if(this.owner==='intervention'){this.idle+=dt;if(this.idle>1.1)this.handback=Clamp(this.handback+dt/0.65,0,1);}
    if(this.owner==='intervention'){
      const applied=this.handback>0?MixAction(human,auto,this.handback):human;
      if(this.handback>=1){this.owner='autopilot';this.intervention=false;this.idle=0;this.handback=0;
        return {human,autopilot:auto,applied:auto,mode:'AltHold',owner:this.owner,intervention:false};}
      return {human,autopilot:auto,applied,mode:this.handback>0?'AltHold':this.flightMode,owner:this.owner,intervention:true};
    }
    this.owner='autopilot';this.intervention=false;
    return {human,autopilot:auto,applied:auto,mode:'AltHold',owner:this.owner,intervention:false};
  }
}
export class GateProgress {
  constructor(course){this.Reset(course);}
  Reset(course){this.course=course;this.next=0;this.flashes={};this.completed=false;this.lapStart=performance.now();this.elapsed=0;}
  Update(state,previous,time){
    this.elapsed=(performance.now()-this.lapStart)/1000;
    if(this.completed||this.next>=this.course.gates.length)return null;
    const i=this.next,g=this.course.gates[i],n=[Math.cos(g.yaw),Math.sin(g.yaw),0];
    const previousPos=previous.pos||previous;
    const before=Dot(Sub(previousPos,g.center),n),after=Dot(Sub(state.pos,g.center),n);
    if(before>0.05||after< -0.05||Math.abs(after-before)<1e-8)return null;
    const t=Clamp((0-before)/(after-before),0,1),p=previousPos.map((v,k)=>v+(state.pos[k]-v)*t);
    const d=Sub(p,g.center),lateral=-n[1]*d[0]+n[0]*d[1],vertical=d[2];
    const inside=Math.abs(lateral)<g.width/2-0.08&&Math.abs(vertical)<g.height/2-0.08;
    const nearFrame=Math.abs(lateral)<g.width/2+0.22&&Math.abs(vertical)<g.height/2+0.22;
    if(!inside&&!nearFrame)return null;
    const clean=inside;this.flashes[i]={clean,until:time+0.85};
    if(clean){this.next++;if(this.next>=this.course.gates.length)this.completed=true;}
    return {gate:i,clean,next:this.next,completed:this.completed};
  }
}
export class HitlRecorder {
  constructor(){this.recording=false;this.frames=[];this.manifest=null;this.episodeCounter=0;this.lastOutcome='aborted';this.wasIntervention=false;}
  Start(scene,mode){
    if(this.recording)return false;
    const stamp=new Date(),episode=`hitl_${stamp.toISOString().replace(/[-:.]/g,'').replace('T','_').slice(0,16)}_${scene.seed}_${Math.random().toString(36).slice(2,8)}`;
    this.frames=[];this.episodeCounter++;this.recording=true;this.lastOutcome='aborted';this.wasIntervention=false;
    this.manifest={record_type:'manifest',schema:'igeek.bando.hitl.v1',episode_id:episode,
      created_at:stamp.toISOString(),scene_id:scene.scene_id,seed:scene.seed,archetype:scene.archetype,
      dt_s:0.01,action_layout:['thr','yaw','roll','pitch'],
      state_layout:{pos:'xyz_m',quat:'wxyz_body_to_world',vel:'xyz_mps',ang_vel:'body_xyz_radps',rotors:'radps'},
      initial_mode:mode,frame_count:0,intervention_count:0,outcome:'recording'};
    return true;
  }
  Capture({state,scene,control,nearest,gate,stepMs}){
    if(!this.recording)return;
    const intervention=control.intervention;
    if(intervention&&!this.wasIntervention)this.manifest.intervention_count++;
    this.wasIntervention=intervention;
    const frame={record_type:'frame',episode_id:this.manifest.episode_id,tick:this.frames.length,
      timestamp:Date.now()/1000,sim_time:state.t,dt_s:0.01,scene_id:scene.scene_id,seed:scene.seed,
      pos:[...state.pos],quat:[...state.quat],vel:[...state.vel],ang_vel:[...state.ang_vel],rotors:[...state.rotors],
      control_mode:control.owner,session_mode:control.sessionMode,flight_mode:control.flightMode,
      human_action:ArrayAction(control.human),autopilot_action:ArrayAction(control.autopilot),
      applied_action:ArrayAction(control.applied),intervention,
      clearance_m:nearest?.distance??null,gate_next:gate.next,gate_total:gate.course.gates.length,
      gates_passed:gate.next,crashed:!!state.crashed,episode_outcome:null,step_ms:stepMs??null};
    this.frames.push(frame);this.manifest.frame_count=this.frames.length;
    this.manifest.duration_s=this.frames.length*0.01;
    this.manifest.min_clearance_m=this.frames.reduce((m,f)=>f.clearance_m===null?m:Math.min(m,f.clearance_m),Infinity);
    if(!Number.isFinite(this.manifest.min_clearance_m))this.manifest.min_clearance_m=null;
    this.manifest.gates_passed=gate.next;this.manifest.outcome='recording';
  }
  Stop(outcome='aborted'){
    if(this.recording){this.recording=false;this.lastOutcome=outcome;}
    if(!this.frames.length)return false;
    this.manifest.outcome=outcome;this.manifest.completed_at=new Date().toISOString();
    this.frames[this.frames.length-1].episode_outcome=outcome;return true;
  }
  Discard(){this.recording=false;this.frames=[];this.manifest=null;this.wasIntervention=false;}
  Jsonl(){
    if(!this.manifest||!this.frames.length)throw new Error('No recorded frames to save.');
    return [this.manifest,...this.frames].map(x=>JSON.stringify(x)).join('\n')+'\n';
  }
  async Save(){
    if(this.recording)this.Stop('aborted');
    const response=await fetch('/api/bandoWorld/hitl/save',{method:'POST',headers:{'Content-Type':'application/json'},
      body:JSON.stringify({manifest:this.manifest,frames:this.frames})});
    const data=await response.json();if(!response.ok)throw new Error(data.error||`Save failed (${response.status})`);return data;
  }
  Download(){const blob=new Blob([this.Jsonl()],{type:'application/x-ndjson'});const url=URL.createObjectURL(blob);
    const a=document.createElement('a');a.href=url;a.download=`${this.manifest.episode_id}.jsonl`;a.click();setTimeout(()=>URL.revokeObjectURL(url),1000);}
  Stats(){return {recording:this.recording,frames:this.frames.length,interventions:this.manifest?.intervention_count||0,
    episode:this.manifest?.episode_id||'',outcome:this.manifest?.outcome||this.lastOutcome};}
}
