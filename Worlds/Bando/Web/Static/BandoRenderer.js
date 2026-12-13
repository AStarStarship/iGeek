/* WebGL2 instanced renderer: local PBR arrays, one PCF shadow map, procedural sky. */
import {
  M4LookAt, M4Multiply, M4Ortho, M4Perspective, M4Identity, ModelMatrix, Norm,
  PhysicsPoint, Scale,
} from './BandoMath.js';
import {CreatePbrTextures} from './BandoTextures.js';
import {DroneInstances, EnsureHollowMesh, GateInstances, MeshLibrary, SceneInstances} from './BandoAssets.js';

const InstanceFloats = 25;
const VertexShader = `#version 300 es
precision highp float;
layout(location=0) in vec3 aPosition;
layout(location=1) in vec3 aNormal;
layout(location=2) in vec2 aUV;
layout(location=3) in mat4 iModel;
layout(location=7) in vec4 iColor;
layout(location=8) in vec4 iParams;
layout(location=9) in float iFlags;
uniform mat4 uVP;
uniform mat4 uLightVP;
out vec3 vWorld;
out vec3 vNormal;
out vec2 vUV;
out vec4 vColor;
out vec4 vParams;
out float vFlags;
out vec4 vShadow;
void main(){
  vec4 world=iModel*vec4(aPosition,1.0);
  vWorld=world.xyz;
  vNormal=normalize(mat3(iModel)*aNormal);
  vUV=aUV*max(1.0,max(length(iModel[0].xyz),length(iModel[2].xyz))*0.42);
  vColor=iColor; vParams=iParams; vFlags=iFlags; vShadow=uLightVP*world;
  gl_Position=uVP*world;
}`;
const FragmentShader = `#version 300 es
precision highp float;
precision highp sampler2DArray;
precision highp sampler2DShadow;
in vec3 vWorld; in vec3 vNormal; in vec2 vUV; in vec4 vColor;
in vec4 vParams; in float vFlags; in vec4 vShadow;
uniform sampler2DArray uAlbedo;
uniform sampler2DArray uRoughness;
uniform sampler2DArray uNormal;
uniform sampler2DShadow uShadow;
uniform vec3 uCamera;
uniform vec3 uSunDir;
uniform vec3 uFogColor;
uniform vec2 uArena;
uniform float uOvercast;
uniform float uShadowEnabled;
uniform float uDetail;
uniform float uSoftShadow;
out vec4 outColor;
float Ggx(vec3 n,vec3 v,vec3 l,float rough){
  vec3 h=normalize(v+l); float a=max(0.08,rough*rough); float a2=a*a;
  float nh=max(dot(n,h),0.0); float den=nh*nh*(a2-1.0)+1.0;
  float d=a2/(3.14159265*den*den);
  float nv=max(dot(n,v),0.001),nl=max(dot(n,l),0.001);
  float k=a*0.5; float gv=nv/(nv*(1.0-k)+k),gl=nl/(nl*(1.0-k)+k);
  return d*gv*gl/(4.0*nv*nl);
}
vec3 Perturb(vec3 n){
  if(uDetail<0.5)return n;
  vec3 map=texture(uNormal,vec3(vUV,vParams.x)).xyz*2.0-1.0;
  vec3 q0=dFdx(vWorld),q1=dFdy(vWorld); vec2 s0=dFdx(vUV),s1=dFdy(vUV);
  vec3 t=normalize(q0*s1.y-q1*s0.y); vec3 b=normalize(-q0*s1.x+q1*s0.x);
  return normalize(mat3(t,b,n)*map);
}
float Shadow(vec3 n){
  if(uShadowEnabled<0.5)return 1.0;
  vec3 p=vShadow.xyz/vShadow.w*0.5+0.5;
  if(p.x<=0.001||p.x>=0.999||p.y<=0.001||p.y>=0.999||p.z>=1.0)return 1.0;
  float bias=max(0.00018,0.0012*(1.0-dot(n,uSunDir)));
  vec2 texel=1.0/vec2(textureSize(uShadow,0)); float sum=0.0;
  if(uSoftShadow<0.5){sum=texture(uShadow,vec3(p.xy,p.z-bias))*2.0;
    sum+=texture(uShadow,vec3(p.xy+vec2(texel.x,0.0),p.z-bias));
    sum+=texture(uShadow,vec3(p.xy-vec2(texel.x,0.0),p.z-bias));
    sum+=texture(uShadow,vec3(p.xy+vec2(0.0,texel.y),p.z-bias));
    sum+=texture(uShadow,vec3(p.xy-vec2(0.0,texel.y),p.z-bias));return sum/6.0;}
  for(int y=-1;y<=1;y++)for(int x=-1;x<=1;x++)
    sum+=texture(uShadow,vec3(p.xy+vec2(x,y)*texel,p.z-bias));
  return sum/9.0;
}
void main(){
  vec4 albedo=texture(uAlbedo,vec3(vUV,vParams.x))*vColor;
  if(vFlags>2.5){outColor=vec4(vColor.rgb,vColor.a);return;}
  if(vFlags>1.5){float r=length(vUV*2.0-1.0);float a=(1.0-smoothstep(0.12,1.0,r))*vColor.a;outColor=vec4(0.008,0.012,0.016,a);return;}
  if(albedo.a<0.008)discard;
  vec3 n=Perturb(normalize(vNormal)); vec3 v=normalize(uCamera-vWorld);
  float rough=clamp(texture(uRoughness,vec3(vUV,vParams.x)).r*vParams.y,0.08,1.0);
  float metal=vParams.z, nl=max(dot(n,uSunDir),0.0),nv=max(dot(n,v),0.0);
  vec3 f0=mix(vec3(0.04),albedo.rgb,metal);
  vec3 fres=f0+(1.0-f0)*pow(1.0-max(dot(normalize(v+uSunDir),v),0.0),5.0);
  float shadow=Shadow(n);
  vec3 sun=mix(vec3(1.0,0.73,0.48),vec3(0.76,0.84,0.92),uOvercast);
  vec3 hemi=mix(vec3(0.23,0.27,0.32),vec3(0.43,0.53,0.65),n.y*0.5+0.5);
  vec3 direct=(albedo.rgb*(1.0-metal)*nl+fres*Ggx(n,v,uSunDir,rough)*nl)*sun*shadow*2.5;
  float cameraFill=max(dot(n,normalize(uCamera-vWorld)),0.0);
  vec3 color=albedo.rgb*hemi*(0.9+0.25*(1.0-metal))+direct+albedo.rgb*cameraFill*0.32+albedo.rgb*vParams.w;
  if(vFlags>0.5&&vFlags<1.5){
    vec2 coord=vWorld.xz+uArena*0.5;
    vec2 w=fwidth(coord); vec2 grid=abs(fract(coord-0.5)-0.5)/max(w,vec2(0.0001));
    float line=1.0-min(min(grid.x,grid.y),1.0);
    float fade=1.0-smoothstep(18.0,85.0,length(vWorld-uCamera));
    color=mix(color,vec3(0.23,0.52,0.56),line*fade*0.32);
    float macro=sin(vWorld.x*0.19+sin(vWorld.z*0.11))*sin(vWorld.z*0.17);
    color*=0.94+0.06*macro;
    vec2 major=abs(fract(coord/5.0-0.5)-0.5)/max(fwidth(coord/5.0),vec2(0.0001));
    float majorLine=1.0-min(min(major.x,major.y),1.0);
    color=mix(color,vec3(0.30,0.47,0.48),majorLine*fade*0.18);
  }
  float dist=length(vWorld-uCamera); float density=mix(0.0085,0.014,uOvercast);
  float fog=1.0-exp(-density*density*dist*dist);
  color=mix(color,uFogColor,clamp(fog,0.0,0.92));
  color=color/(color+vec3(0.58));
  color=pow(color,vec3(0.86));
  outColor=vec4(color,albedo.a);
}`;
const ShadowVertex = `#version 300 es
precision highp float;
layout(location=0) in vec3 aPosition;
layout(location=3) in mat4 iModel;
uniform mat4 uLightVP;
void main(){gl_Position=uLightVP*iModel*vec4(aPosition,1.0);}`;
const ShadowFragment = `#version 300 es
precision highp float;
void main(){}`;
const SkyVertex = `#version 300 es
precision highp float;
layout(location=0) in vec3 aPosition;
uniform mat4 uVP; uniform vec3 uEye;
out vec3 vDir;
void main(){vDir=normalize(aPosition);vec4 p=uVP*vec4(aPosition*180.0+uEye,1.0);gl_Position=p;}`;
const SkyFragment = `#version 300 es
precision highp float;
in vec3 vDir; uniform vec3 uSunDir; uniform float uOvercast; uniform float uTime;
out vec4 outColor;
void main(){
  float h=clamp(vDir.y*0.5+0.5,0.0,1.0);
  vec3 horizon=mix(vec3(0.65,0.43,0.29),vec3(0.40,0.48,0.55),uOvercast);
  vec3 zenith=mix(vec3(0.12,0.28,0.46),vec3(0.18,0.25,0.32),uOvercast);
  vec3 color=mix(horizon,zenith,pow(h,0.72));
  float sun=pow(max(dot(normalize(vDir),uSunDir),0.0),650.0);
  float glow=pow(max(dot(normalize(vDir),uSunDir),0.0),12.0);
  color+=mix(vec3(1.0,0.60,0.24)*sun*3.0+vec3(0.42,0.20,0.07)*glow,vec3(0.08)*glow,uOvercast);
  float cloud=sin(vDir.x*29.0+sin(vDir.z*17.0))*sin(vDir.z*23.0-vDir.x*7.0);
  cloud=smoothstep(0.05,0.65,cloud)*smoothstep(-0.1,0.35,vDir.y);
  color=mix(color,color+vec3(0.17,0.18,0.19),cloud*uOvercast*0.55);
  outColor=vec4(color,1.0);
}`;
const LineVertex = `#version 300 es
precision highp float;
layout(location=0) in vec3 aPosition;layout(location=1) in vec4 aColor;
uniform mat4 uVP;out vec4 vColor;
void main(){gl_Position=uVP*vec4(aPosition,1.0);vColor=aColor;}`;
const LineFragment = `#version 300 es
precision highp float;
in vec4 vColor;out vec4 outColor;void main(){outColor=vColor;}`;

function Compile(gl, type, source) {
  const shader = gl.createShader(type); gl.shaderSource(shader,source); gl.compileShader(shader);
  if (!gl.getShaderParameter(shader,gl.COMPILE_STATUS))
    throw new Error(`Shader compile: ${gl.getShaderInfoLog(shader)}`);
  return shader;
}
function Program(gl, vs, fs) {
  const p = gl.createProgram();
  gl.attachShader(p,Compile(gl,gl.VERTEX_SHADER,vs));
  gl.attachShader(p,Compile(gl,gl.FRAGMENT_SHADER,fs)); gl.linkProgram(p);
  if (!gl.getProgramParameter(p,gl.LINK_STATUS)) throw new Error(`Shader link: ${gl.getProgramInfoLog(p)}`);
  const uniforms = {};
  const count = gl.getProgramParameter(p,gl.ACTIVE_UNIFORMS);
  for (let i=0;i<count;i++) {const info=gl.getActiveUniform(p,i);uniforms[info.name]=gl.getUniformLocation(p,info.name);}
  return {p,u:uniforms};
}
function MeshVao(gl, mesh) {
  const vao=gl.createVertexArray();gl.bindVertexArray(vao);
  const vertices=new Float32Array(mesh.positions.length/3*8);
  for(let i=0;i<mesh.positions.length/3;i++){
    vertices.set(mesh.positions.subarray(i*3,i*3+3),i*8);
    vertices.set(mesh.normals.subarray(i*3,i*3+3),i*8+3);
    vertices.set(mesh.uvs.subarray(i*2,i*2+2),i*8+6);
  }
  const vbo=gl.createBuffer();gl.bindBuffer(gl.ARRAY_BUFFER,vbo);gl.bufferData(gl.ARRAY_BUFFER,vertices,gl.STATIC_DRAW);
  gl.enableVertexAttribArray(0);gl.vertexAttribPointer(0,3,gl.FLOAT,false,32,0);
  gl.enableVertexAttribArray(1);gl.vertexAttribPointer(1,3,gl.FLOAT,false,32,12);
  gl.enableVertexAttribArray(2);gl.vertexAttribPointer(2,2,gl.FLOAT,false,32,24);
  const ibo=gl.createBuffer();gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER,ibo);
  gl.bufferData(gl.ELEMENT_ARRAY_BUFFER,mesh.indices,gl.STATIC_DRAW);
  gl.bindVertexArray(null);
  return {vao,vbo,ibo,count:mesh.indices.length};
}
class Batch {
  constructor(gl,mesh){
    this.gl=gl;this.mesh=MeshVao(gl,mesh);this.instance=gl.createBuffer();
    gl.bindVertexArray(this.mesh.vao);gl.bindBuffer(gl.ARRAY_BUFFER,this.instance);
    const stride=InstanceFloats*4;
    for(let i=0;i<4;i++){const loc=3+i;gl.enableVertexAttribArray(loc);gl.vertexAttribPointer(loc,4,gl.FLOAT,false,stride,i*16);gl.vertexAttribDivisor(loc,1);}
    gl.enableVertexAttribArray(7);gl.vertexAttribPointer(7,4,gl.FLOAT,false,stride,64);gl.vertexAttribDivisor(7,1);
    gl.enableVertexAttribArray(8);gl.vertexAttribPointer(8,4,gl.FLOAT,false,stride,80);gl.vertexAttribDivisor(8,1);
    gl.enableVertexAttribArray(9);gl.vertexAttribPointer(9,1,gl.FLOAT,false,stride,96);gl.vertexAttribDivisor(9,1);
    gl.bindVertexArray(null);this.capacity=0;
  }
  Draw(items){
    if(!items.length)return;const gl=this.gl;
    if(this.capacity<items.length){this.capacity=Math.ceil(items.length*1.4);
      gl.bindBuffer(gl.ARRAY_BUFFER,this.instance);gl.bufferData(gl.ARRAY_BUFFER,this.capacity*InstanceFloats*4,gl.DYNAMIC_DRAW);}
    const data=new Float32Array(items.length*InstanceFloats);let k=0;
    items.forEach(o=>{data.set(o.matrix,k);k+=16;data.set(o.color,k);k+=4;data.set(o.params,k);k+=4;data[k++]=o.flags||0;});
    gl.bindBuffer(gl.ARRAY_BUFFER,this.instance);gl.bufferSubData(gl.ARRAY_BUFFER,0,data);
    gl.bindVertexArray(this.mesh.vao);gl.drawElementsInstanced(gl.TRIANGLES,this.mesh.count,gl.UNSIGNED_SHORT,0,items.length);
  }
}
export class BandoRenderer {
  constructor(canvas){
    this.canvas=canvas;
    const gl=canvas.getContext('webgl2',{antialias:true,alpha:false,depth:true,powerPreference:'high-performance'});
    if(!gl)throw new Error('WebGL2 is required for the iGeek renderer.');
    this.gl=gl;this.meshes=MeshLibrary();this.batches=new Map();this.sceneKey='';this.staticInstances=[];
    this.program=Program(gl,VertexShader,FragmentShader);this.shadowProgram=Program(gl,ShadowVertex,ShadowFragment);
    this.skyProgram=Program(gl,SkyVertex,SkyFragment);this.lineProgram=Program(gl,LineVertex,LineFragment);
    this.textures=CreatePbrTextures(gl);this.skyMesh=MeshVao(gl,this.meshes.sky);
    this.lineVao=gl.createVertexArray();this.lineBuffer=gl.createBuffer();
    gl.bindVertexArray(this.lineVao);gl.bindBuffer(gl.ARRAY_BUFFER,this.lineBuffer);
    gl.enableVertexAttribArray(0);gl.vertexAttribPointer(0,3,gl.FLOAT,false,28,0);
    gl.enableVertexAttribArray(1);gl.vertexAttribPointer(1,4,gl.FLOAT,false,28,12);gl.bindVertexArray(null);
    const debug=gl.getExtension('WEBGL_debug_renderer_info');
    const rendererName=debug?gl.getParameter(debug.UNMASKED_RENDERER_WEBGL):gl.getParameter(gl.RENDERER);
    this.softwareRenderer=/SwiftShader|llvmpipe|Software/i.test(rendererName);
    this.shadowSize=this.softwareRenderer?1024:2048;this.shadowTarget=null;this.shadowEnabled=true;this.CreateShadowTarget();
    this.sunDir=Norm([-0.55,0.78,-0.42]);this.frameIndex=0;this.drawCalls=0;this.triangles=0;
    this.info={backend:'WebGL2',renderer:rendererName,textureLayers:this.textures.layers,shadowSize:this.shadowSize};
    gl.enable(gl.DEPTH_TEST);gl.depthFunc(gl.LEQUAL);gl.disable(gl.CULL_FACE);
    gl.clearColor(0.12,0.17,0.22,1);
  }
  CreateShadowTarget(){
    const gl=this.gl;this.shadowTexture=gl.createTexture();gl.bindTexture(gl.TEXTURE_2D,this.shadowTexture);
    gl.texImage2D(gl.TEXTURE_2D,0,gl.DEPTH_COMPONENT24,this.shadowSize,this.shadowSize,0,gl.DEPTH_COMPONENT,gl.UNSIGNED_INT,null);
    gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MIN_FILTER,gl.LINEAR);gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MAG_FILTER,gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_S,gl.CLAMP_TO_BORDER);gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_T,gl.CLAMP_TO_BORDER);
    gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_COMPARE_MODE,gl.COMPARE_REF_TO_TEXTURE);gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_COMPARE_FUNC,gl.LEQUAL);
    this.shadowFbo=gl.createFramebuffer();gl.bindFramebuffer(gl.FRAMEBUFFER,this.shadowFbo);
    gl.framebufferTexture2D(gl.FRAMEBUFFER,gl.DEPTH_ATTACHMENT,gl.TEXTURE_2D,this.shadowTexture,0);
    gl.drawBuffers([gl.NONE]);gl.readBuffer(gl.NONE);
    this.shadowEnabled=gl.checkFramebufferStatus(gl.FRAMEBUFFER)===gl.FRAMEBUFFER_COMPLETE;
    gl.bindFramebuffer(gl.FRAMEBUFFER,null);
  }
  Resize(){
    const dpr=Math.min(window.devicePixelRatio||1,1.5),w=this.canvas.clientWidth,h=this.canvas.clientHeight;
    if(!w||!h)return false;const width=Math.round(w*dpr),height=Math.round(h*dpr);
    if(this.canvas.width!==width||this.canvas.height!==height){this.canvas.width=width;this.canvas.height=height;return true;}return false;
  }
  Batch(key){if(!this.batches.has(key)){EnsureHollowMesh(this.meshes,key);this.batches.set(key,new Batch(this.gl,this.meshes[key]));}return this.batches.get(key);}
  SetScene(scene){const key=scene.scene_id||`${scene.map_id}:${scene.scene_version}:${scene.seed}`;
    if(key===this.sceneKey)return;this.sceneKey=key;this.staticInstances=SceneInstances(scene);}
  Group(instances){const groups=new Map();instances.forEach(o=>{if(!groups.has(o.mesh))groups.set(o.mesh,[]);groups.get(o.mesh).push(o);});return groups;}
  DrawInstances(program,instances,vp,shadowOnly=false){
    const gl=this.gl,groups=this.Group(instances);
    groups.forEach((items,key)=>{
      const filtered=shadowOnly?items.filter(x=>x.castShadow):items;if(!filtered.length)return;
      const batch=this.Batch(key);batch.Draw(filtered);this.drawCalls++;
      this.triangles+=batch.mesh.count/3*filtered.length;
    });
  }
  LightMatrix(state){
    const target=PhysicsPoint(state.pos,this.scene.arena),eye=target.map((v,i)=>v+this.sunDir[i]*42);
    return M4Multiply(M4Ortho(-27,27,-27,27,1,100),M4LookAt(eye,target,[0,1,0]));
  }
  DrawSky(camera,vp,time,overcast){
    const gl=this.gl,p=this.skyProgram;gl.useProgram(p.p);gl.disable(gl.DEPTH_TEST);gl.depthMask(false);
    // The camera is inside the sphere: draw only back faces, never both hemispheres on top of each other.
    gl.enable(gl.CULL_FACE);gl.cullFace(gl.FRONT);
    gl.uniformMatrix4fv(p.u.uVP,false,new Float32Array(vp));gl.uniform3fv(p.u.uEye,new Float32Array(camera.eye));
    gl.uniform3fv(p.u.uSunDir,new Float32Array(this.sunDir));gl.uniform1f(p.u.uOvercast,overcast);gl.uniform1f(p.u.uTime,time);
    gl.bindVertexArray(this.skyMesh.vao);gl.drawElements(gl.TRIANGLES,this.skyMesh.count,gl.UNSIGNED_SHORT,0);
    gl.depthMask(true);gl.enable(gl.DEPTH_TEST);gl.disable(gl.CULL_FACE);this.drawCalls++;this.triangles+=this.skyMesh.count/3;
  }
  DrawLines(lines,vp){
    if(!lines?.length)return;const gl=this.gl,data=new Float32Array(lines.length*14);let k=0;
    lines.forEach(line=>{data.set(line.a,k);k+=3;data.set(line.color,k);k+=4;data.set(line.b,k);k+=3;data.set(line.color,k);k+=4;});
    const p=this.lineProgram;gl.useProgram(p.p);gl.uniformMatrix4fv(p.u.uVP,false,new Float32Array(vp));
    gl.bindVertexArray(this.lineVao);gl.bindBuffer(gl.ARRAY_BUFFER,this.lineBuffer);
    gl.bufferData(gl.ARRAY_BUFFER,data,gl.DYNAMIC_DRAW);gl.enable(gl.BLEND);gl.blendFunc(gl.SRC_ALPHA,gl.ONE_MINUS_SRC_ALPHA);gl.depthMask(false);
    gl.drawArrays(gl.LINES,0,lines.length*2);gl.depthMask(true);gl.disable(gl.BLEND);this.drawCalls++;
  }
  BindMain(program,vp,camera,overcast){
    const gl=this.gl,u=program.u;gl.useProgram(program.p);
    gl.uniformMatrix4fv(u.uVP,false,new Float32Array(vp));gl.uniformMatrix4fv(u.uLightVP,false,new Float32Array(this.lightVp));
    gl.uniform3fv(u.uCamera,new Float32Array(camera.eye));gl.uniform3fv(u.uSunDir,new Float32Array(this.sunDir));
    gl.uniform3fv(u.uFogColor,new Float32Array(overcast?[0.40,0.47,0.52]:[0.55,0.40,0.30]));
    gl.uniform2fv(u.uArena,new Float32Array([this.scene.arena[0],this.scene.arena[1]]));
    gl.uniform1f(u.uOvercast,overcast);gl.uniform1f(u.uShadowEnabled,this.shadowEnabled?1:0);
    gl.uniform1f(u.uDetail,this.softwareRenderer?0:1);gl.uniform1f(u.uSoftShadow,this.softwareRenderer?0:1);
    gl.uniform1i(u.uAlbedo,0);gl.uniform1i(u.uRoughness,1);gl.uniform1i(u.uNormal,2);gl.uniform1i(u.uShadow,3);
    gl.activeTexture(gl.TEXTURE0);gl.bindTexture(gl.TEXTURE_2D_ARRAY,this.textures.albedo);
    gl.activeTexture(gl.TEXTURE1);gl.bindTexture(gl.TEXTURE_2D_ARRAY,this.textures.roughness);
    gl.activeTexture(gl.TEXTURE2);gl.bindTexture(gl.TEXTURE_2D_ARRAY,this.textures.normal);
    gl.activeTexture(gl.TEXTURE3);gl.bindTexture(gl.TEXTURE_2D,this.shadowTexture);
  }
  DrawView(frame,camera,x,y,width,height,showDrone,lines){
    const gl=this.gl;gl.viewport(x,y,width,height);gl.scissor(x,y,width,height);gl.enable(gl.SCISSOR_TEST);
    gl.clear(gl.COLOR_BUFFER_BIT|gl.DEPTH_BUFFER_BIT);
    const aspect=width/height,projection=M4Perspective(camera.fov||72,aspect,0.035,240);
    const vp=M4Multiply(projection,M4LookAt(camera.eye,camera.target,camera.up||[0,1,0]));
    this.DrawSky(camera,vp,frame.time,frame.overcast?1:0);
    const opaque=[...this.staticInstances,...frame.gates.opaque];
    if(showDrone)opaque.push(...frame.drone.opaque);
    gl.disable(gl.BLEND);gl.depthMask(true);this.BindMain(this.program,vp,camera,frame.overcast?1:0);
    this.DrawInstances(this.program,opaque,vp);
    const transparent=[...frame.gates.transparent];if(showDrone)transparent.push(...frame.drone.transparent);
    transparent.push(frame.contactShadow);
    gl.enable(gl.BLEND);gl.blendFunc(gl.SRC_ALPHA,gl.ONE_MINUS_SRC_ALPHA);gl.depthMask(false);
    this.DrawInstances(this.program,transparent,vp);gl.depthMask(true);gl.disable(gl.BLEND);
    this.DrawLines(lines,vp);gl.disable(gl.SCISSOR_TEST);
  }
  Render(frame){
    this.scene=frame.scene;this.SetScene(frame.scene);this.Resize();this.frameIndex++;this.drawCalls=0;this.triangles=0;
    const gl=this.gl;const nextLightVp=this.LightMatrix(frame.state);
    if(!this.lastShadowScene||this.lastShadowScene!==this.sceneKey||this.frameIndex%3===0||!this.shadowRenderedVp)this.lightVp=nextLightVp;
    else this.lightVp=this.shadowRenderedVp;
    frame.gates=GateInstances(frame.course,frame.nextGate,frame.time,frame.flashes,frame.scene.arena);
    frame.drone=DroneInstances(frame.state,frame.scene,frame.owner,frame.rotorAngles);
    const alt=Math.max(0,frame.state.pos[2]),radius=0.19+alt*0.018;
    frame.contactShadow={mesh:'disc',matrix:ModelMatrix([frame.state.pos[0],frame.state.pos[1],-0.012],
      [[1,0,0],[0,1,0],[0,0,1]],[radius*2,radius*2,0.002],frame.scene.arena),
      color:[0,0,0,Math.max(0.02,0.19/(1+alt*0.22))],params:[0,1,0,0],flags:2,castShadow:false};
    if(this.shadowEnabled&&(!this.lastShadowScene||this.lastShadowScene!==this.sceneKey||this.frameIndex%3===0)){
      this.lastShadowScene=this.sceneKey;this.shadowRenderedVp=this.lightVp;
      gl.bindFramebuffer(gl.FRAMEBUFFER,this.shadowFbo);gl.viewport(0,0,this.shadowSize,this.shadowSize);gl.disable(gl.SCISSOR_TEST);
      gl.clear(gl.DEPTH_BUFFER_BIT);gl.enable(gl.DEPTH_TEST);gl.depthMask(true);gl.disable(gl.BLEND);
      gl.useProgram(this.shadowProgram.p);gl.uniformMatrix4fv(this.shadowProgram.u.uLightVP,false,new Float32Array(this.lightVp));
      this.DrawInstances(this.shadowProgram,[...this.staticInstances,...frame.gates.opaque,...frame.drone.opaque],this.lightVp,true);
      gl.bindFramebuffer(gl.FRAMEBUFFER,null);
    }
    const w=this.canvas.width,h=this.canvas.height,main=frame.mainCamera;
    this.DrawView(frame,main,0,0,w,h,main.name!=='FPV',frame.lines);
    if(frame.pipCamera&&main.name!=='FPV'){
      const pw=Math.round(Math.min(420,w*0.29)),ph=Math.round(pw*9/16);
      this.DrawView(frame,frame.pipCamera,w-pw-18,18,pw,ph,false,[]);
    }
    frame.metrics={...this.info,drawCalls:this.drawCalls,triangles:Math.round(this.triangles),instances:
      this.staticInstances.length+frame.gates.opaque.length+frame.drone.opaque.length};
    return frame.metrics;
  }
}
