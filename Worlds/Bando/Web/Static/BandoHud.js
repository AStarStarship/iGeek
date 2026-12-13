/* DOM HUD, RC/bore instruments, FPV symbology, recorder and iGeek Lab drawer. */
import {Clamp, Fmt, M4LookAt, M4Multiply, M4Perspective, M4Transform, PhysicsPoint, QuatToR} from './BandoMath.js';

const $ = id => document.getElementById(id);
function Text(id,value){const e=$(id);if(e&&e.textContent!==String(value))e.textContent=value;}
function Class(id,name,on){$(id)?.classList.toggle(name,!!on);}
export class BandoHud {
  constructor(callbacks){
    this.callbacks=callbacks;this.options={trajectory:true,clearance:false,forces:false,sensor:true};this.pip=true;this.lastOwner='';
    const bind=(id,event,fn)=>$(id)?.addEventListener(event,fn);
    bind('LoadScene','click',()=>callbacks.scene());
    bind('RandomScene','click',()=>callbacks.randomScene());
    document.querySelectorAll('[data-flight-mode]').forEach(b=>b.addEventListener('click',()=>callbacks.flightMode(b.dataset.flightMode)));
    document.querySelectorAll('[data-control-mode]').forEach(b=>b.addEventListener('click',()=>callbacks.controlMode(b.dataset.controlMode)));
    document.querySelectorAll('[data-rate]').forEach(b=>b.addEventListener('click',()=>callbacks.rate(Number(b.dataset.rate))));
    bind('ControlToggle','click',()=>callbacks.toggle());bind('CameraCycle','click',()=>callbacks.camera());
    bind('PipToggle','click',()=>{this.pip=!this.pip;this.SetPip(this.pip);});bind('SkyToggle','click',()=>callbacks.sky());
    bind('LabToggle','click',()=>{$('LabDrawer').classList.toggle('open');$('LabToggle').setAttribute('aria-expanded',$('LabDrawer').classList.contains('open'));});
    document.querySelectorAll('[data-overlay]').forEach(b=>b.addEventListener('change',()=>{this.options[b.dataset.overlay]=b.checked;callbacks.overlay?.(this.options);}));
    bind('RecordStart','click',()=>callbacks.record());bind('RecordStop','click',()=>callbacks.stop());bind('RecordDiscard','click',()=>callbacks.discard());
    bind('RecordSave','click',()=>callbacks.save());bind('RecordDownload','click',()=>callbacks.download());
    this.bore=$('BoreGauge')?.getContext('2d');this.rc=$('RcWidget')?.getContext('2d');
  }
  SetPip(on){this.pip=on;Text('PipToggle',`PiP ${on?'ON':'OFF'}`);Class('PipToggle','active',on);Class('PipLabel','hidden',!on);Class('PipFrame','hidden',!on);}
  SetCamera(name){Text('CameraName',name);Text('CameraCycle',`CAM ${name}`);Class('FpvHud','hidden',name!=='FPV');Class('PipLabel','hidden',name==='FPV'||!this.pip);Class('PipFrame','hidden',name==='FPV'||!this.pip);}
  SetRate(rate){document.querySelectorAll('[data-rate]').forEach(b=>b.classList.toggle('active',Number(b.dataset.rate)===rate));Text('SimRate',`${rate.toFixed(2)}×`);}
  SetControl(mode,owner){
    document.querySelectorAll('[data-control-mode]').forEach(b=>b.classList.toggle('active',b.dataset.controlMode===mode));
    const label=owner==='human'?'HUMAN':owner==='intervention'?'OVERRIDE':'AI';
    Text('OwnerBadge',label);Text('ControlToggle',owner==='human'?'AI ASSIST':'MANUAL');
    const badge=$('OwnerBadge');if(badge)badge.dataset.owner=owner;
    Text('BeaconLegend',owner==='intervention'?'AMBER · INTERVENTION':owner==='human'?'EMERALD · HUMAN':'MAGENTA · AUTOPILOT');
  }
  SetFlightMode(mode){document.querySelectorAll('[data-flight-mode]').forEach(b=>b.classList.toggle('active',b.dataset.flightMode===mode));Text('FlightMode',mode);}
  SetBusy(on){Class('Boot','hidden',!on);}
  Toast(message,error=false){const e=$('Toast');if(!e)return;e.textContent=message;e.classList.toggle('error',error);e.classList.add('show');
    clearTimeout(this.toastTimer);this.toastTimer=setTimeout(()=>e.classList.remove('show'),error?5200:2600);}
  Scene(scene){Text('SceneId',scene.scene_id||`${scene.map_id}:${scene.scene_version}`);Text('SeedLabel',scene.seed);
    Text('ModelCount',scene.bando_models?.length||0);Text('CourseType',scene.gates?.length?'COLLIDER GATES':'HOLOGRAM WAYPOINTS');
    $('CourseNotice').classList.toggle('hidden',!scene.course_visual_only);}
  Update({state,scene,control,input,rate,fps,metrics,gate,recorder,rendererMs,camera}){
    if(!state)return;
    Text('HudSpeed',Fmt(Math.hypot(...state.vel),2));Text('HudAltitude',Fmt(state.pos[2],2));
    Text('HudVertical',Fmt(state.vel[2],2));Text('HudPosition',`${Fmt(state.pos[0],1)} · ${Fmt(state.pos[1],1)}`);
    Text('HudFps',Number.isFinite(fps)?Math.round(fps):'—');Text('HudFrame',state.frame??Math.round(state.t*100));
    Text('HudTick',state.t.toFixed(2));Text('HudStep',rendererMs?Fmt(rendererMs,2):'—');
    Text('GateProgress',`${Math.min(gate.next+1,gate.course.gates.length)}/${gate.course.gates.length}`);
    Text('LapTimer',Fmt(gate.elapsed,1));Text('Clearance',state.clearance_m===undefined?'—':Fmt(state.clearance_m,2));
    Text('Gamepad',input.connected?'CONNECTED':'KEYBOARD');Class('Gamepad','connected',input.connected);
    Text('DrawCalls',metrics?.drawCalls??'—');Text('Triangles',metrics?.triangles?.toLocaleString()??'—');
    Text('Backend',metrics?.backend||'WebGL2');Text('Handback',control.owner==='intervention'?`${Math.round(control.handback*100)}%`:'READY');
    this.SetControl(control.sessionMode,control.owner);this.DrawRc(control.human);this.DrawBore(state,scene);
    const r=QuatToR(state.quat),roll=Math.atan2(r[2][1],r[2][2]),pitch=Math.asin(Clamp(-r[2][0],-1,1));
    const horizon=$('Horizon');if(horizon)horizon.style.transform=`translate(-50%,-50%) rotate(${-roll}rad) translateY(${pitch*150}px)`;
    if(camera?.name==='FPV')this.VelocityMarker(state,scene,camera);
    Class('CrashOverlay','hidden',!state.crashed);Text('CrashReason',state.crash?.reason||state.crash_reason?.reason||'collision');
    const rs=recorder.Stats();Text('RecFrames',rs.frames);Text('RecInterventions',rs.interventions);Text('EpisodeCounter',recorder.episodeCounter);
    Text('RecState',rs.recording?'RECORDING':rs.frames?rs.outcome.toUpperCase():'IDLE');Class('RecDot','recording',rs.recording);
    $('RecordStart').disabled=rs.recording;$('RecordStop').disabled=!rs.recording;
    $('RecordSave').disabled=!rs.frames||rs.recording;$('RecordDownload').disabled=!rs.frames||rs.recording;$('RecordDiscard').disabled=!rs.frames&&!rs.recording;
  }
  DrawRc(action){
    const c=this.rc;if(!c)return;const w=c.canvas.width,h=c.canvas.height;c.clearRect(0,0,w,h);
    c.fillStyle='rgba(4,11,18,.72)';c.fillRect(0,0,w,h);
    const draw=(cx,cy,x,y)=>{c.strokeStyle='rgba(143,192,214,.25)';c.lineWidth=2;c.beginPath();c.arc(cx,cy,34,0,Math.PI*2);c.stroke();
      c.beginPath();c.moveTo(cx-34,cy);c.lineTo(cx+34,cy);c.moveTo(cx,cy-34);c.lineTo(cx,cy+34);c.stroke();
      c.fillStyle='#7cecff';c.shadowColor='#38dfff';c.shadowBlur=9;c.beginPath();c.arc(cx+x*29,cy-y*29,5,0,Math.PI*2);c.fill();c.shadowBlur=0;};
    draw(48,h/2,action.yaw,action.thr*2-1);draw(w-48,h/2,action.roll,action.pitch);
  }
  DrawBore(state,scene){
    const c=this.bore;if(!c)return;const w=c.canvas.width,h=c.canvas.height;c.clearRect(0,0,w,h);
    c.fillStyle='rgba(4,11,18,.55)';c.fillRect(0,0,w,h);
    const hollow=(scene.objects||[]).filter(o=>o.hollow);if(!hollow.length){Text('BoreReadout','NO BORE');return;}
    let best=hollow[0],d=Infinity;hollow.forEach(o=>{const n=Math.hypot(o.center[0]-state.pos[0],o.center[1]-state.pos[1]);if(n<d){d=n;best=o;}});
    const r=best.inner_radius||best.dims?.inner_r||1.1,cx=w/2,cy=h/2,scale=Math.min(w,h)*0.34/r;
    c.strokeStyle='#41d9ff';c.lineWidth=2;c.beginPath();c.arc(cx,cy,r*scale,0,Math.PI*2);c.stroke();
    c.strokeStyle='rgba(65,217,255,.2)';c.beginPath();c.arc(cx,cy,r*scale+7,0,Math.PI*2);c.stroke();
    const dx=(state.pos[0]-best.center[0])*scale,dy=-(state.pos[1]-best.center[1])*scale;
    c.fillStyle=d<r?'#75ffc0':'#ff8b64';c.beginPath();c.arc(cx+dx,cy+dy,5,0,Math.PI*2);c.fill();
    c.fillStyle='#a6bfcc';c.font='10px ui-monospace,monospace';c.fillText(`BORE Ø ${(r*2).toFixed(1)}m`,8,14);
    Text('BoreReadout',`${d.toFixed(2)} m radial · ${(best.center[2]+(best.dims?.h||best.size[2])/2-state.pos[2]).toFixed(1)} m to lip`);
  }
  VelocityMarker(state,scene,camera){
    const marker=$('VelocityVector'),canvas=$('View');if(!marker||!canvas)return;
    const aspect=canvas.clientWidth/canvas.clientHeight,proj=M4Perspective(camera.fov||96,aspect,0.035,240);
    const vp=M4Multiply(proj,M4LookAt(camera.eye,camera.target,camera.up));
    const point=PhysicsPoint([state.pos[0]+state.vel[0]*0.35,state.pos[1]+state.vel[1]*0.35,state.pos[2]+state.vel[2]*0.35],scene.arena);
    const clip=M4Transform(vp,point);if(clip[3]<=0){marker.classList.add('hidden');return;}
    const x=Clamp((clip[0]/clip[3]*0.5+0.5)*100,3,97),y=Clamp((-clip[1]/clip[3]*0.5+0.5)*100,4,96);
    marker.classList.remove('hidden');marker.style.left=`${x}%`;marker.style.top=`${y}%`;
  }
  Episodes(data){
    Text('SavedEpisodes',data.episodes??0);Text('SavedFrames',data.frames??0);Text('SaveDirectory',data.directory||'BANDO_HITL_DIR');
    const list=$('EpisodeList');if(!list)return;list.replaceChildren();
    (data.recent||[]).slice(0,5).forEach(e=>{const li=document.createElement('li');li.textContent=`${e.episode_id} · ${e.frames}f · ${e.outcome}`;list.appendChild(li);});
  }
}
