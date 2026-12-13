/* BandoWorld application: shared physics state, fixed-step transport, presentation and HITL. */
import {BandoRenderer} from './BandoRenderer.js';
import {CameraSuite, OverlayLines, TrailRibbons} from './BandoCamera.js';
import {GateProgress, HitlControl, HitlRecorder, InputController} from './BandoHitl.js';
import {BandoHud} from './BandoHud.js';
import {NearestColliderPoint, NormalizeCourse} from './BandoAssets.js';

const $=id=>document.getElementById(id);
class BandoWorldApp {
  constructor(){
    this.scene=null;this.state=null;this.previousState=null;this.pending=false;this.resetting=false;this.accumulator=0;
    this.lastTime=performance.now();this.fps=60;this.renderMs=0;this.rotorAngles=[0,0,0,0];this.rate=1;
    this.overcast=false;this.completionNotified=false;this.lastPadButtons=[];this.colliders=[];
    this.renderer=new BandoRenderer($('View'));this.camera=new CameraSuite();this.trails=new TrailRibbons();
    this.input=new InputController();this.recorder=new HitlRecorder();this.course=null;this.control=null;this.gate=null;
    this.hud=new BandoHud({
      scene:()=>this.LoadScene(true),randomScene:()=>{ $('SeedInput').value=91000+Math.floor(Math.random()*900);this.LoadScene(true); },
      flightMode:mode=>{this.flightMode=mode;this.control?.SetFlightMode(mode);this.hud.SetFlightMode(mode);},controlMode:mode=>this.SetControlMode(mode),
      toggle:()=>this.ToggleControl(),rate:rate=>{this.rate=rate;this.hud.SetRate(rate);},
      camera:()=>this.CycleCamera(),sky:()=>{this.overcast=!this.overcast;this.hud.Toast(this.overcast?'Overcast atmosphere':'Golden-hour atmosphere');},
      record:()=>this.StartRecording(),stop:()=>this.StopRecording(),discard:()=>{this.recorder.Discard();this.hud.Toast('Episode discarded');},
      save:()=>this.SaveRecording(),download:()=>{try{this.recorder.Download();}catch(e){this.hud.Toast(e.message,true);}},
    });
    this.flightMode='Angle';this.hud.SetFlightMode(this.flightMode);this.hud.SetRate(1);this.BindEvents();
  }
  BindEvents(){
    const canvas=$('View');let dragging=false,lastX=0,lastY=0;
    canvas.addEventListener('pointerdown',e=>{dragging=true;lastX=e.clientX;lastY=e.clientY;canvas.setPointerCapture(e.pointerId);});
    canvas.addEventListener('pointermove',e=>{if(!dragging)return;this.camera.Drag(e.clientX-lastX,e.clientY-lastY);lastX=e.clientX;lastY=e.clientY;});
    canvas.addEventListener('pointerup',()=>dragging=false);canvas.addEventListener('pointercancel',()=>dragging=false);
    canvas.addEventListener('wheel',e=>{e.preventDefault();this.camera.Zoom(e.deltaY);},{passive:false});
    $('CrashReset')?.addEventListener('click',()=>this.LoadScene(true));
    window.addEventListener('keydown',e=>{
      if(e.target&&(e.target.tagName==='INPUT'||e.target.tagName==='SELECT'||e.target.tagName==='TEXTAREA'))return;
      if(e.code==='Space'){e.preventDefault();if(!e.repeat)this.ToggleControl();}
      else if(e.code==='KeyC'&&!e.repeat)this.CycleCamera();
      else if(e.code==='KeyP'&&!e.repeat){this.hud.SetPip(!this.hud.pip);}
      else if(e.code==='KeyL'&&!e.repeat)$('LabToggle').click();
      else if(e.code==='Digit1')this.hud.callbacks.flightMode('Acro');
      else if(e.code==='Digit2')this.hud.callbacks.flightMode('Angle');
      else if(e.code==='Digit3')this.hud.callbacks.flightMode('AltHold');
    });
    document.addEventListener('visibilitychange',()=>{this.lastTime=performance.now();this.accumulator=0;});
  }
  SceneParams(){return {seed:Number($('SeedInput').value)||91001,
    models:Array.from($('ModelSelect').selectedOptions).map(o=>o.value),archetype:$('ArchetypeSelect').value};}
  async LoadScene(reset=false){
    if(this.resetting)return;this.resetting=true;this.pending=false;this.hud.SetBusy(true);
    try{
      const params=this.SceneParams(),query=new URLSearchParams({seed:String(params.seed),archetype:params.archetype});
      if(params.models.length)query.set('models',params.models.join(','));
      const response=await fetch(reset?'/api/bandoWorld/reset':`/api/bandoWorld/scene?${query}`,reset?{
        method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(params)}:{});
      const data=await response.json();if(!response.ok)throw new Error(data.error||`Scene load failed (${response.status})`);
      this.InstallScene(data);this.hud.Toast(`Scene ${data.scene_id} · ${data.bando_models?.length||0} BANDO models`);
      await this.RefreshEpisodes();
    }catch(e){this.hud.Toast(e.message,true);$('BootMessage').textContent=e.message;throw e;
    }finally{this.resetting=false;this.hud.SetBusy(false);}
  }
  InstallScene(scene){
    if(this.recorder.recording)this.recorder.Stop('aborted');
    this.scene=scene;this.scene.scene_id=scene.scene_id||`${scene.map_id}:${scene.scene_version}`;
    this.state=scene.state||this.state;this.previousState=this.state;this.colliders=scene.colliders||[];
    this.course=NormalizeCourse(scene);this.scene.course_visual_only=this.course.visualOnly;
    this.gate=new GateProgress(this.course);
    if(!this.control)this.control=new HitlControl(this.course);else this.control.Reset(this.course,this.state);
    this.control.Reset(this.course,this.state);this.trails.Reset();this.accumulator=0;this.completionNotified=false;
    this.hud.Scene(scene);this.renderer.SetScene(scene);document.body.dataset.scene=scene.scene_id;
    if(!this.state)throw new Error('Scene response did not include the shared simulator state.');
    document.body.dataset.ready='true';
  }
  SetControlMode(mode){if(!this.control||!this.state)return;this.control.SetMode(mode,this.state,this.course);
    this.hud.SetControl(mode,this.control.owner);this.hud.Toast(mode==='manual'?'Manual control':mode==='autopilot'?'Autopilot engaged':'HITL assist · move a stick to take over');}
  ToggleControl(){if(!this.control||!this.state)return;this.control.Toggle(this.state,this.course);
    this.hud.SetControl(this.control.mode,this.control.owner);this.hud.Toast(this.control.owner==='human'?'MANUAL · human authority':'ASSIST · autopilot authority');}
  CycleCamera(){if(!this.camera)return;const name=this.camera.Cycle();this.hud.SetCamera(name);}
  StartRecording(){if(!this.scene||!this.state)return;if(this.recorder.Start(this.scene,this.control.mode))
    this.hud.Toast(`REC ${this.recorder.manifest.episode_id}`);}
  StopRecording(){const outcome=this.state?.crashed?'crashed':this.gate?.completed?'completed':'aborted';
    if(this.recorder.Stop(outcome))this.hud.Toast(`Episode stopped · ${this.recorder.frames.length} frames · ${outcome}`);}
  async SaveRecording(){try{const result=await this.recorder.Save();this.hud.Toast(`Saved ${result.file} · ${result.frames} frames`);
    await this.RefreshEpisodes();}catch(e){this.hud.Toast(e.message,true);}}
  async RefreshEpisodes(){try{const r=await fetch('/api/bandoWorld/hitl/stats');if(r.ok)this.hud.Episodes(await r.json());}catch(e){/* Status is non-critical. */}}
  Nearest(state){return NearestColliderPoint(state,this.colliders);}
  async Step(steps,control){
    const body={throttle:control.applied.thr,roll:control.applied.roll,pitch:control.applied.pitch,yaw:control.applied.yaw,
      mode:control.mode,steps,record:this.recorder.recording};
    const response=await fetch('/api/bandoWorld/step',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});
    const data=await response.json();if(!response.ok)throw new Error(data.error||`Step failed (${response.status})`);
    const history=this.recorder.recording&&data.history?.length?data.history:[data];
    let previous=this.state;
    for(const tick of history){
      this.state=tick;const event=this.gate.Update(tick,previous,performance.now()/1000);previous=tick;
      const nearest=this.Nearest(tick);tick.clearance_m=nearest?.distance;
      if(this.recorder.recording){this.recorder.Capture({state:tick,scene:this.scene,control:{
        ...control,autopilot:this.control.autopilot.Counterfactual(tick),sessionMode:this.control.mode,
        flightMode:control.mode,handback:this.control.handback,
      },nearest,gate:this.gate,stepMs:data.step_ms});
        if(tick.crashed)this.recorder.Stop('crashed');else if(this.gate.completed)this.recorder.Stop('completed');
      }
      if(event)this.hud.Toast(event.clean?`Gate ${event.gate+1} clean`:`Gate ${event.gate+1} frame clip`,!event.clean);
    }
    if(this.gate.completed&&!this.completionNotified){this.completionNotified=true;this.hud.Toast('Course completed · stop and save the episode');}
    if(this.state.crashed&&!this.previousState?.crashed)this.hud.Toast(`CRASH · ${this.state.crash?.reason||this.state.crash_reason?.reason||'collision'}`,true);
    this.previousState=this.state;
  }
  Frame(now){
    const elapsed=Math.max(0.001,(now-this.lastTime)/1000),rawDt=Math.min(0.05,elapsed);this.lastTime=now;
    this.fps=this.fps*0.93+(1/elapsed)*0.07;
    if(this.scene&&this.state){
      const input=this.input.Read(rawDt);
      const pad=input.pad;if(pad){const pressed=pad.buttons.map(b=>b.pressed);
        if(pressed[9]&&!this.lastPadButtons[9])this.ToggleControl();if(pressed[3]&&!this.lastPadButtons[3])this.CycleCamera();this.lastPadButtons=pressed;}
      this.accumulator=Math.min(0.12,this.accumulator+Math.min(0.12,elapsed)*this.rate);
      const steps=Math.min(8,Math.floor(this.accumulator/0.01));
      if(steps>0&&!this.pending&&!this.resetting){
        this.accumulator-=steps*0.01;
        const control=this.control.Update(input,this.state,steps*0.01,this.course);this.lastControl=control;
        this.pending=true;this.Step(steps,control).catch(e=>{console.error('BandoWorld step:',e);this.hud.Toast(e.message,true);this.pending=false;}).finally(()=>{this.pending=false;});
      }
      const dt=rawDt*this.rate;
      this.rotorAngles=this.rotorAngles.map((a,i)=>a+(this.state.rotors?.[i]||0)*dt*(i%2?1:-1));
      const cameras=this.camera.Update(rawDt,this.state,this.scene),nearest=this.Nearest(this.state);
      this.state.clearance_m=nearest?.distance;
      const lines=OverlayLines({scene:this.scene,state:this.state,course:this.course,nextGate:this.gate.next,
        options:this.hud.options,nearest,trails:this.trails,appliedAction:this.lastControl?.applied||{thr:0.5},sensor:this.scene.sensor});
      this.trails.Update(dt,this.state,this.scene,DroneLocalPositions(this.scene));
      const start=performance.now();const metrics=this.renderer.Render({scene:this.scene,state:this.state,time:now/1000,
        course:this.course,nextGate:this.gate.next,flashes:this.gate.flashes,owner:this.control.owner,rotorAngles:this.rotorAngles,
        overcast:this.overcast,mainCamera:cameras.main,pipCamera:this.hud.pip?cameras.pip:null,lines});
      this.renderMs=performance.now()-start;
      if(!this.lastHud||now-this.lastHud>90){this.lastHud=now;const control=this.lastControl||{human:input.human,autopilot:input.human,
        applied:input.human,owner:this.control.owner,sessionMode:this.control.mode,flightMode:this.flightMode,handback:0};
        this.hud.Update({state:this.state,scene:this.scene,control:{...control,sessionMode:this.control.mode,flightMode:this.flightMode,
          handback:this.control.handback},input,rate:this.rate,fps:this.fps,metrics,gate:this.gate,recorder:this.recorder,
          rendererMs:this.renderMs,camera:cameras.main});this.hud.SetCamera(cameras.main.name);}
    }
    requestAnimationFrame(t=>this.Frame(t));
  }
  async Boot(){await this.LoadScene(false);this.lastTime=performance.now();requestAnimationFrame(t=>this.Frame(t));
    window.__BANDO_IGEEK__={app:this,get state(){return this.app.state;},get scene(){return this.app.scene;},
      get diagnostics(){return {ready:!!this.app.state,fps:this.app.fps,renderMs:this.app.renderMs,
        frames:this.app.recorder.frames.length,owner:this.app.control?.owner,renderer:this.app.renderer.info,
        drawCalls:this.app.renderer.drawCalls,triangles:this.app.renderer.triangles,camera:this.app.camera.Name};},
      setMode:mode=>this.SetControlMode(mode),start:()=>this.StartRecording(),stop:()=>this.StopRecording(),save:()=>this.SaveRecording()};
  }
}
function DroneLocalPositions(scene){const d=(scene.drone?.arm_m||0.18)/Math.SQRT2;
  return [[d,d,0.048],[d,-d,0.048],[-d,d,0.048],[-d,-d,0.048]];}
function BootFailed(e){console.error(e);document.body.dataset.ready='error';$('BootMessage').textContent=e.message;$('Boot').classList.remove('hidden');}
try{const app=new BandoWorldApp();app.Boot().catch(BootFailed);}catch(e){BootFailed(e);}
