// IgeekWebGLWidget.cpp — true C++ WebGL2 flight-replay renderer for .igkt traces.
// Depends ONLY on <GLES3/gl3.h> + <emscripten/html5.h> + IgeekTrace.hpp. No CrabsTK/Exo.
#include <GLES3/gl3.h>
#include <emscripten/html5.h>
#include <emscripten/emscripten.h>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <vector>
#include "IgeekTrace.hpp"
using namespace iGeek::IgeekTrace;

namespace {
struct Mat4 { float m[16]; };  // column-major m[col*4+row]

inline void mat4Identity(Mat4& o) { std::memset(o.m, 0, sizeof(o.m)); o.m[0]=o.m[5]=o.m[10]=o.m[15]=1.0f; }
inline void mat4Mul(const Mat4& a, const Mat4& b, Mat4& o) {
  for (int c=0;c<4;++c) for (int r=0;r<4;++r) {
    float s=0.0f; for (int k=0;k<4;++k) s += a.m[k*4+r]*b.m[c*4+k]; o.m[c*4+r]=s;
  }
}
inline void mat4Perspective(Mat4& o, float fovY, float aspect, float n, float f) {
  const float t = std::tan(fovY*0.5f); std::memset(o.m,0,sizeof(o.m));
  o.m[0]=1.0f/(aspect*t); o.m[5]=1.0f/t; o.m[10]=(f+n)/(n-f); o.m[11]=-1.0f; o.m[14]=(2.0f*f*n)/(n-f);
}
inline void cross3(const float* a, const float* b, float* o){ o[0]=a[1]*b[2]-a[2]*b[1]; o[1]=a[2]*b[0]-a[0]*b[2]; o[2]=a[0]*b[1]-a[1]*b[0]; }
inline float dot3(const float* a, const float* b){ return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]; }
inline void norm3(float* v){ float l=std::sqrt(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]); if(l>1e-12f){v[0]/=l;v[1]/=l;v[2]/=l;} }
inline void mat4LookAt(Mat4& o, const float* eye, const float* center, const float* up) {
  float f[3]={center[0]-eye[0],center[1]-eye[1],center[2]-eye[2]}; norm3(f);
  float s[3]; cross3(f,up,s); norm3(s);
  float u[3]; cross3(s,f,u);
  std::memset(o.m,0,sizeof(o.m));
  o.m[0]=s[0]; o.m[1]=s[1]; o.m[2]=s[2];
  o.m[4]=u[0]; o.m[5]=u[1]; o.m[6]=u[2];
  o.m[8]=-f[0]; o.m[9]=-f[1]; o.m[10]=-f[2];
  o.m[12]=-dot3(s,eye); o.m[13]=-dot3(u,eye); o.m[14]=dot3(f,eye); o.m[15]=1.0f;
}
inline void mat4Translate(Mat4& o, float x, float y, float z){ mat4Identity(o); o.m[12]=x; o.m[13]=y; o.m[14]=z; }
inline void mat4FromQuat(Mat4& o, float w, float x, float y, float z) {
  const float R00=1-2*(y*y+z*z), R01=2*(x*y-w*z), R02=2*(x*z+w*y);
  const float R10=2*(x*y+w*z), R11=1-2*(x*x+z*z), R12=2*(y*z-w*x);
  const float R20=2*(x*z-w*y), R21=2*(y*z+w*x), R22=1-2*(x*x+y*y);
  std::memset(o.m,0,sizeof(o.m));
  o.m[0]=R00; o.m[1]=R10; o.m[2]=R20;
  o.m[4]=R01; o.m[5]=R11; o.m[6]=R21;
  o.m[8]=R02; o.m[9]=R12; o.m[10]=R22; o.m[15]=1.0f;
}
inline void quatToR(float w, float x, float y, float z, float R[9]) {
  R[0]=1-2*(y*y+z*z); R[1]=2*(x*y-w*z); R[2]=2*(x*z+w*y);
  R[3]=2*(x*y+w*z); R[4]=1-2*(x*x+z*z); R[5]=2*(y*z-w*x);
  R[6]=2*(x*z-w*y); R[7]=2*(y*z+w*x); R[8]=1-2*(x*x+y*y);
}
inline void mulMatVec3(const float R[9], const float* v, float* o){
  o[0]=R[0]*v[0]+R[1]*v[1]+R[2]*v[2];
  o[1]=R[3]*v[0]+R[4]*v[1]+R[5]*v[2];
  o[2]=R[6]*v[0]+R[7]*v[1]+R[8]*v[2];
}
inline void matColor(U32 mat, float* r, float* g, float* b) {
  switch (mat) {
    case kMatGateFrame: *r=0.0f; *g=1.0f; *b=1.0f; break;
    case kMatBuilding:  *r=0.60f; *g=0.60f; *b=0.65f; break;
    case kMatTree:      *r=0.20f; *g=0.65f; *b=0.20f; break;
    case kMatHazard:    *r=1.0f; *g=0.25f; *b=0.20f; break;
    case kMatGround:    *r=0.48f; *g=0.32f; *b=0.20f; break;
    default:            *r=0.9f; *g=0.9f; *b=0.9f; break;
  }
}
inline void rangeHeat(float t, float* r, float* g, float* b) {
  if (t<0.0f) t=0.0f; if (t>1.0f) t=1.0f;
  if (t<0.5f) { *r=1.0f; *g=2.0f*t; *b=0.0f; }
  else { *r=2.0f*(1.0f-t); *g=1.0f; *b=2.0f*(t-0.5f); }
}
inline void speedHeat(float s, float smax, float* r, float* g, float* b) {
  float t = smax>1e-6f ? s/smax : 0.0f; if (t>1.0f) t=1.0f;
  *r=t; *g=0.35f*(1.0f-t); *b=1.0f-t;
}

static const char* kVS = R"GLSL(#version 300 es
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aColor;
uniform mat4 uMVP;
uniform float uPointSize;
out vec3 vColor;
void main() {
  gl_Position = uMVP * vec4(aPos, 1.0);
  vColor = aColor;
  gl_PointSize = uPointSize;
}
)GLSL";
static const char* kFS = R"GLSL(#version 300 es
precision mediump float;
in vec3 vColor;
out vec4 fragColor;
void main() { fragColor = vec4(vColor, 1.0); }
)GLSL";

static GLuint gProg=0; static GLint g_uMVP=-1, g_uPointSize=-1;
static GLuint gVaoStatic=0, gVboStatic=0, gVaoActiveGate=0, gVboActiveGate=0;
static GLuint gVaoDrone=0, gVboDrone=0, gVaoLidar=0, gVboLidar=0, gVaoFan=0, gVboFan=0;
static int gW=800, gH=600; static bool gGlReady=false;
static int gCamMode=0; static float gYaw=-0.6f, gPitch=0.7f, gDist=90.0f, gTarget[3]={32,32,4};
static int gShowLidar=1, gLidarColorMode=0, gShowFan=0, gShowTrail=0, gTrailFrames=3;
static uint8_t* gTrace=nullptr; static size_t gTraceLen=0;
static const TraceHeader* gHdr=nullptr; static const SceneMeta* gScene=nullptr;
static const SceneCollider* gColliders=nullptr; static const SceneGate* gGates=nullptr;
static const FrameRecord* gFrames=nullptr; static const uint16_t* gRanges=nullptr;
static const uint8_t* gMaterials=nullptr; static const LidarMeta* gLidarMeta=nullptr;
static const float* gBeamAz=nullptr; static const float* gBeamEl=nullptr;
static uint32_t gNumFrames=0, gNumColliders=0, gNumGates=0, gNumBeams=0;
static float gRangeScale=0.001f, gMaxRange=40.0f;
static int gGridVerts=0, gColliderVerts=0, gGateVerts=0, gRibbonVerts=0, gCrashVerts=0;
static int gActiveGateVerts=0, gDroneVerts=0, gLidarVerts=0, gFanVerts=0;
static std::vector<float> gTrailPos, gTrailCol;

static GLuint compileShader(GLenum type, const char* src) {
  GLuint s = glCreateShader(type); glShaderSource(s,1,&src,nullptr); glCompileShader(s);
  GLint ok=0; glGetShaderiv(s,GL_COMPILE_STATUS,&ok);
  if (!ok) { char log[1024]; glGetShaderInfoLog(s,sizeof(log),nullptr,log);
    emscripten_console_log(("shader compile failed: "+std::string(log)).c_str()); glDeleteShader(s); return 0; }
  return s;
}
static bool buildProgram() {
  GLuint vs=compileShader(GL_VERTEX_SHADER,kVS), fs=compileShader(GL_FRAGMENT_SHADER,kFS);
  if(!vs||!fs) return false;
  gProg=glCreateProgram(); glAttachShader(gProg,vs); glAttachShader(gProg,fs); glLinkProgram(gProg);
  glDeleteShader(vs); glDeleteShader(fs);
  GLint ok=0; glGetProgramiv(gProg,GL_LINK_STATUS,&ok);
  if(!ok){ char log[1024]; glGetProgramInfoLog(gProg,sizeof(log),nullptr,log);
    emscripten_console_log(("program link failed: "+std::string(log)).c_str()); return false; }
  g_uMVP=glGetUniformLocation(gProg,"uMVP"); g_uPointSize=glGetUniformLocation(gProg,"uPointSize");
  return true;
}

struct V { float x,y,z,r,g,b; };
static void pushVertex(std::vector<V>& out, float x, float y, float z, float r, float g, float b){ out.push_back(V{x,y,z,r,g,b}); }
static void pushLine(std::vector<V>& out, float ax,float ay,float az,float bx,float by,float bz,float r,float g,float b){
  pushVertex(out,ax,ay,az,r,g,b); pushVertex(out,bx,by,bz,r,g,b);
}

static void buildGroundGrid(std::vector<V>& v) {
  float ax=gScene->arena_x, ay=gScene->arena_y; if(ax<=0)ax=64; if(ay<=0)ay=64;
  int g=(int)gScene->arena_grid; if(g<=0)g=64; float step=ax/(float)g;
  const float r=0.16f, gg=0.16f, b=0.18f;
  for(int i=0;i<=g;++i){ float c=(float)i*step;
    pushLine(v,c,0,0,c,ay,0,r,gg,b); pushLine(v,0,c,0,ax,c,0,r,gg,b); }
  pushLine(v,0,0,0,ax,0,0,0.35f,0.35f,0.4f); pushLine(v,ax,0,0,ax,ay,0,0.35f,0.35f,0.4f);
  pushLine(v,ax,ay,0,0,ay,0,0.35f,0.35f,0.4f); pushLine(v,0,ay,0,0,0,0,0.35f,0.35f,0.4f);
}
static void buildObb(std::vector<V>& v, const SceneCollider& c, float r, float g, float b) {
  const float ex=c.e0, ey=c.e1, ez=c.e2; const float cy=std::cos(c.yaw), sy=std::sin(c.yaw);
  float p[8][3]; int k=0;
  for(int i=0;i<2;++i) for(int j=0;j<2;++j) for(int l=0;l<2;++l){
    float lx=(i?ex:-ex), ly=(j?ey:-ey), lz=(l?ez:-ez);
    float wx=lx*cy-ly*sy, wy=lx*sy+ly*cy;
    p[k][0]=c.cx+wx; p[k][1]=c.cy+wy; p[k][2]=c.cz+lz; ++k; }
  const int E[12][2]={{0,1},{2,3},{4,5},{6,7},{0,2},{1,3},{4,6},{5,7},{0,4},{1,5},{2,6},{3,7}};
  for(int e=0;e<12;++e) pushLine(v,p[E[e][0]][0],p[E[e][0]][1],p[E[e][0]][2],p[E[e][1]][0],p[E[e][1]][1],p[E[e][1]][2],r,g,b);
}
static void buildCylinder(std::vector<V>& v, const SceneCollider& c, float r, float g, float b) {
  const float rad=c.e0; const int N=16;
  auto ring=[&](float z){ float prev[2]={c.cx+rad,c.cy};
    for(int i=1;i<=N;++i){ float a=2.0f*3.14159265f*(float)i/(float)N;
      float nx=c.cx+rad*std::cos(a), ny=c.cy+rad*std::sin(a);
      pushLine(v,prev[0],prev[1],z,nx,ny,z,r,g,b); prev[0]=nx; prev[1]=ny; } };
  ring(c.z0); ring(c.z1);
  for(int i=0;i<4;++i){ float a=2.0f*3.14159265f*(float)i/4.0f;
    float nx=c.cx+rad*std::cos(a), ny=c.cy+rad*std::sin(a); pushLine(v,nx,ny,c.z0,nx,ny,c.z1,r,g,b); }
}
static void buildSphere(std::vector<V>& v, const SceneCollider& c, float r, float g, float b) {
  const float rad=c.e0; const int N=20;
  for(int plane=0;plane<3;++plane){ float prev[3];
    for(int i=0;i<=N;++i){ float a=2.0f*3.14159265f*(float)i/(float)N; float ca=std::cos(a), sa=std::sin(a); float p[3];
      if(plane==0){p[0]=c.cx+rad*ca;p[1]=c.cy+rad*sa;p[2]=c.cz;}
      else if(plane==1){p[0]=c.cx+rad*ca;p[1]=c.cy;p[2]=c.cz+rad*sa;}
      else {p[0]=c.cx;p[1]=c.cy+rad*ca;p[2]=c.cz+rad*sa;}
      if(i>0) pushLine(v,prev[0],prev[1],prev[2],p[0],p[1],p[2],r,g,b);
      prev[0]=p[0];prev[1]=p[1];prev[2]=p[2]; } }
}
static void buildGate(std::vector<V>& v, const SceneGate& g, float r, float gg, float b) {
  const float hw=g.half_w, hh=g.half_h, th=g.thickness; const float cy=std::cos(g.yaw), sy=std::sin(g.yaw);
  auto corner=[&](float u, float z){ return std::pair<float,float>(g.cx+u*cy, g.cy+u*sy); };
  auto L=corner(-hw-th,-hh-th), R=corner(hw+th,-hh-th), TL=corner(-hw-th,hh+th), TR=corner(hw+th,hh+th);
  pushLine(v,L.first,L.second,g.cz-hh-th,R.first,R.second,g.cz-hh-th,r,gg,b);
  pushLine(v,R.first,R.second,g.cz-hh-th,TR.first,TR.second,g.cz+hh+th,r,gg,b);
  pushLine(v,TR.first,TR.second,g.cz+hh+th,TL.first,TL.second,g.cz+hh+th,r,gg,b);
  pushLine(v,TL.first,TL.second,g.cz+hh+th,L.first,L.second,g.cz-hh-th,r,gg,b);
}
static void buildStaticGeometry() {
  std::vector<V> v; gGridVerts=0; buildGroundGrid(v); gGridVerts=(int)v.size();
  gColliderVerts=0;
  for(uint32_t i=0;i<gNumColliders;++i){ const SceneCollider& c=gColliders[i]; float r,gg,b; matColor(c.material_id,&r,&gg,&b);
    if(c.type==kColliderObb) buildObb(v,c,r,gg,b); else if(c.type==kColliderCylinder) buildCylinder(v,c,r,gg,b); else buildSphere(v,c,r,gg,b); }
  gColliderVerts=(int)v.size()-gGridVerts;
  gGateVerts=0; for(uint32_t i=0;i<gNumGates;++i) buildGate(v,gGates[i],0.2f,0.8f,1.0f);
  gGateVerts=(int)v.size()-gGridVerts-gColliderVerts;
  gRibbonVerts=0;
  if(gNumFrames>0){ float vmax=0.0f;
    for(uint32_t i=0;i<gNumFrames;++i){ const FrameRecord& f=gFrames[i];
      float sp=std::sqrt(f.vel_x*f.vel_x+f.vel_y*f.vel_y+f.vel_z*f.vel_z); if(sp>vmax)vmax=sp; }
    if(vmax<0.1f)vmax=1.0f;
    for(uint32_t i=0;i<gNumFrames;++i){ const FrameRecord& f=gFrames[i];
      float sp=std::sqrt(f.vel_x*f.vel_x+f.vel_y*f.vel_y+f.vel_z*f.vel_z); float r,gg,b; speedHeat(sp,vmax,&r,&gg,&b);
      pushVertex(v,f.pos_x,f.pos_y,f.pos_z,r,gg,b); }
    gRibbonVerts=(int)v.size()-gGridVerts-gColliderVerts-gGateVerts; }
  gCrashVerts=0;
  if(gHdr->crash_frame>0 && gHdr->crash_frame<gNumFrames){ const FrameRecord& f=gFrames[gHdr->crash_frame]; const float s=0.7f;
    pushLine(v,f.pos_x-s,f.pos_y-s,f.pos_z-s,f.pos_x+s,f.pos_y+s,f.pos_z+s,1,0,0);
    pushLine(v,f.pos_x+s,f.pos_y-s,f.pos_z+s,f.pos_x-s,f.pos_y+s,f.pos_z-s,1,0,0);
    gCrashVerts=(int)v.size()-gGridVerts-gColliderVerts-gGateVerts-gRibbonVerts; }
  glBindBuffer(GL_ARRAY_BUFFER,gVboStatic); glBufferData(GL_ARRAY_BUFFER,(GLsizeiptr)(v.size()*sizeof(V)),v.data(),GL_STATIC_DRAW);
}
static void buildDroneBody() {
  std::vector<V> v; const float a=0.28f, hz=0.03f; const float gr=0.75f,gg=0.78f,gb=0.82f;
  const float tips[4][2]={{a,a},{a,-a},{-a,a},{-a,-a}};
  for(int i=0;i<4;++i){ pushLine(v,0,0,hz,tips[i][0],tips[i][1],hz,gr,gg,gb);
    pushLine(v,tips[i][0],tips[i][1],hz-0.03f,tips[i][0],tips[i][1],hz+0.04f,0.9f,0.3f,0.2f); }
  pushLine(v,-0.06f,-0.06f,hz,0.06f,-0.06f,hz,gr,gg,gb); pushLine(v,0.06f,-0.06f,hz,0.06f,0.06f,hz,gr,gg,gb);
  pushLine(v,0.06f,0.06f,hz,-0.06f,0.06f,hz,gr,gg,gb); pushLine(v,-0.06f,0.06f,hz,-0.06f,-0.06f,hz,gr,gg,gb);
  pushLine(v,0,0,hz,0.34f,0,hz,1.0f,0.2f,0.2f);
  gDroneVerts=(int)v.size();
  glBindBuffer(GL_ARRAY_BUFFER,gVboDrone); glBufferData(GL_ARRAY_BUFFER,(GLsizeiptr)(v.size()*sizeof(V)),v.data(),GL_STATIC_DRAW);
}
static void reconstructLidar(int frame, std::vector<V>& pts, std::vector<V>* fan) {
  const FrameRecord& f=gFrames[frame]; float R[9]; quatToR(f.quat_w,f.quat_x,f.quat_y,f.quat_z,R);
  const float* mount=&gLidarMeta->mount_x; float mw[3]; mulMatVec3(R,mount,mw);
  const float ox=f.pos_x+mw[0], oy=f.pos_y+mw[1], oz=f.pos_z+mw[2];
  const uint16_t* rng=gRanges+(size_t)frame*gNumBeams; const uint8_t* mat=gMaterials+(size_t)frame*gNumBeams;
  for(uint32_t b=0;b<gNumBeams;++b){ uint16_t ru16=rng[b];
    if(ru16==0xFFFF) continue;  // MISS filter: range sentinel only (never compare uint8 to 0xFFFF)
    float rangeM=(float)ru16*gRangeScale;
    float az=gBeamAz[b], el=gBeamEl[b];
    float dirb[3]={std::cos(el)*std::cos(az), std::cos(el)*std::sin(az), std::sin(el)};
    float dirw[3]; mulMatVec3(R,dirb,dirw);
    float px=ox+dirw[0]*rangeM, py=oy+dirw[1]*rangeM, pz=oz+dirw[2]*rangeM;
    float r,gg,bb; if(gLidarColorMode==0) rangeHeat(rangeM/gMaxRange,&r,&gg,&bb); else matColor((U32)mat[b],&r,&gg,&bb);
    pushVertex(pts,px,py,pz,r,gg,bb);
    if(fan) pushLine(*fan,ox,oy,oz,px,py,pz,r,gg,bb); }
}
static void rebuildTrail(int frame) {
  gTrailPos.clear(); gTrailCol.clear(); if(!gShowTrail) return;
  int n=gTrailFrames<1?1:gTrailFrames; int start=frame-(n-1);
  for(int f=start; f<=frame; ++f){ if(f<0) continue;
    std::vector<V> pts; reconstructLidar(f,pts,nullptr);
    float dim=0.35f+0.65f*(float)(f-start)/(float)n;
    for(auto& p: pts){ gTrailPos.push_back(p.x); gTrailPos.push_back(p.y); gTrailPos.push_back(p.z);
      gTrailCol.push_back(p.r*dim); gTrailCol.push_back(p.g*dim); gTrailCol.push_back(p.b*dim); } }
}
static void computeView(Mat4& view, const FrameRecord* f) {
  float eye[3], center[3]; float up[3]={0,0,1};
  switch(gCamMode){
    case 1: eye[0]=gTarget[0]; eye[1]=gTarget[1]; eye[2]=gTarget[2]+gDist; center[0]=gTarget[0]; center[1]=gTarget[1]; center[2]=0; up[0]=0;up[1]=1;up[2]=0; break;
    case 2: if(f){ eye[0]=f->pos_x; eye[1]=f->pos_y-6.0f; eye[2]=f->pos_z+4.0f; center[0]=f->pos_x; center[1]=f->pos_y; center[2]=f->pos_z; }
            else { eye[0]=gTarget[0]; eye[1]=gTarget[1]-6; eye[2]=gTarget[2]+4; center[0]=gTarget[0]; center[1]=gTarget[1]; center[2]=gTarget[2]; } break;
    case 3: if(f){ float R[9]; quatToR(f->quat_w,f->quat_x,f->quat_y,f->quat_z,R); float fwd[3]={1,0,0},fwdw[3]; mulMatVec3(R,fwd,fwdw);
              eye[0]=f->pos_x; eye[1]=f->pos_y; eye[2]=f->pos_z+0.1f; center[0]=eye[0]+fwdw[0]*5; center[1]=eye[1]+fwdw[1]*5; center[2]=eye[2]+fwdw[2]*5; }
            else { eye[0]=gTarget[0]; eye[1]=gTarget[1]; eye[2]=gTarget[2]; center[0]=gTarget[0]+1; center[1]=gTarget[1]; center[2]=gTarget[2]; } break;
    default: { float cp=std::cos(gPitch), sp=std::sin(gPitch), cy=std::cos(gYaw), sy=std::sin(gYaw);
      eye[0]=gTarget[0]+gDist*cp*cy; eye[1]=gTarget[1]+gDist*cp*sy; eye[2]=gTarget[2]+gDist*sp;
      center[0]=gTarget[0]; center[1]=gTarget[1]; center[2]=gTarget[2]; break; }
  }
  mat4LookAt(view,eye,center,up);
}
}  // namespace

extern "C" {
EMSCRIPTEN_KEEPALIVE int ig_init_gl() {
  if(gGlReady) return 1;
  EmscriptenWebGLContextAttributes attrs; emscripten_webgl_init_context_attributes(&attrs);
  attrs.majorVersion=2; attrs.minorVersion=0; attrs.alpha=false; attrs.depth=true; attrs.stencil=false; attrs.antialias=true; attrs.preserveDrawingBuffer=true;
  attrs.powerPreference=EM_WEBGL_POWER_PREFERENCE_HIGH_PERFORMANCE;
  EMSCRIPTEN_WEBGL_CONTEXT_HANDLE ctx=emscripten_webgl_create_context("#igeekCanvas",&attrs);
  if(ctx<=0){ emscripten_console_log("ig_init_gl: WebGL2 context creation FAILED"); return 0; }
  emscripten_webgl_make_context_current(ctx);
  if(!buildProgram()) return 0;
  glGenVertexArrays(1,&gVaoStatic); glGenBuffers(1,&gVboStatic);
  glGenVertexArrays(1,&gVaoActiveGate); glGenBuffers(1,&gVboActiveGate);
  glGenVertexArrays(1,&gVaoDrone); glGenBuffers(1,&gVboDrone);
  glGenVertexArrays(1,&gVaoLidar); glGenBuffers(1,&gVboLidar);
  glGenVertexArrays(1,&gVaoFan); glGenBuffers(1,&gVboFan);
  auto setupVao=[&](GLuint vao, GLuint vbo){ glBindVertexArray(vao); glBindBuffer(GL_ARRAY_BUFFER,vbo);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,sizeof(V),(void*)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,sizeof(V),(void*)(3*sizeof(float))); };
  setupVao(gVaoStatic,gVboStatic); setupVao(gVaoActiveGate,gVboActiveGate); setupVao(gVaoDrone,gVboDrone);
  setupVao(gVaoLidar,gVboLidar); setupVao(gVaoFan,gVboFan); glBindVertexArray(0);
  glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LESS); glViewport(0,0,gW,gH);
  gGlReady=true; emscripten_console_log("ig_init_gl: WebGL2 context + program ready"); return 1;
}
EMSCRIPTEN_KEEPALIVE int ig_load_trace(const uint8_t* data, int len) {
  if(!data || len<(int)sizeof(TraceHeader)) return 0;
  const TraceHeader* h=reinterpret_cast<const TraceHeader*>(data);
  if(h->magic!=kMagicIGKT){ emscripten_console_log("ig_load_trace: bad magic"); return 0; }
  uint8_t* copy=new uint8_t[len]; std::memcpy(copy,data,len); delete[] gTrace; gTrace=copy; gTraceLen=(size_t)len;
  gHdr=reinterpret_cast<const TraceHeader*>(gTrace);
  gScene=reinterpret_cast<const SceneMeta*>(gTrace+gHdr->off_scene_meta);
  gColliders=reinterpret_cast<const SceneCollider*>(gTrace+gHdr->off_colliders);
  gGates=reinterpret_cast<const SceneGate*>(gTrace+gHdr->off_gates);
  gFrames=reinterpret_cast<const FrameRecord*>(gTrace+gHdr->off_frames);
  gRanges=reinterpret_cast<const uint16_t*>(gTrace+gHdr->off_lidar_ranges);
  gMaterials=reinterpret_cast<const uint8_t*>(gTrace+gHdr->off_lidar_materials);
  gLidarMeta=reinterpret_cast<const LidarMeta*>(gTrace+gHdr->off_lidar_meta);
  gBeamAz=reinterpret_cast<const float*>(gTrace+gHdr->off_lidar_meta+sizeof(LidarMeta));
  gBeamEl=gBeamAz+gHdr->num_lidar_beams;
  gNumFrames=gHdr->num_frames; gNumColliders=gHdr->num_colliders; gNumGates=gHdr->num_gates; gNumBeams=gHdr->num_lidar_beams;
  gRangeScale=gHdr->lidar_range_scale>0?gHdr->lidar_range_scale:0.001f; gMaxRange=gHdr->lidar_max_range_m>0?gHdr->lidar_max_range_m:40.0f;
  gTarget[0]=gScene->arena_x*0.5f; gTarget[1]=gScene->arena_y*0.5f; gTarget[2]=4.0f;
  float extent=gScene->arena_x>gScene->arena_y?gScene->arena_x:gScene->arena_y; gDist=extent>1.0f?extent*1.35f:90.0f;
  if(gGlReady){ buildStaticGeometry(); buildDroneBody(); }
  gActiveGateVerts=0; gLidarVerts=0; gFanVerts=0; return 1;
}
EMSCRIPTEN_KEEPALIVE void ig_set_camera(int mode, float yaw, float pitch, float dist, float tx, float ty, float tz){
  gCamMode=mode; gYaw=yaw; gPitch=pitch; gDist=dist; gTarget[0]=tx; gTarget[1]=ty; gTarget[2]=tz;
}
EMSCRIPTEN_KEEPALIVE void ig_set_overlays(int showLidar, int lidarColorMode, int showFan, int showTrail, int trailFrames){
  gShowLidar=showLidar; gLidarColorMode=lidarColorMode; gShowFan=showFan; gShowTrail=showTrail; gTrailFrames=trailFrames>0?trailFrames:1;
}
EMSCRIPTEN_KEEPALIVE void ig_resize(int w, int h){ if(w<1)w=1; if(h<1)h=1; gW=w; gH=h; glViewport(0,0,w,h); }
EMSCRIPTEN_KEEPALIVE void ig_render_frame(int frame) {
  if(!gGlReady || !gHdr || gNumFrames==0) return;
  if(frame<0) frame=0; if(frame>=(int)gNumFrames) frame=(int)gNumFrames-1;
  const FrameRecord* f=&gFrames[frame];
  glClearColor(0.055f,0.06f,0.085f,1.0f); glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT); glUseProgram(gProg);
  Mat4 proj, view; mat4Perspective(proj,0.9f,(float)gW/(float)gH,0.1f,500.0f); computeView(view,f);
  Mat4 vp; mat4Mul(proj,view,vp);
  Mat4 idm; mat4Identity(idm); Mat4 mvp; mat4Mul(vp,idm,mvp);
  glUniformMatrix4fv(g_uMVP,1,GL_FALSE,mvp.m); glUniform1f(g_uPointSize,1.0f);
  glBindVertexArray(gVaoStatic);
  if(gRibbonVerts>0) glDrawArrays(GL_LINE_STRIP,gGridVerts+gColliderVerts+gGateVerts,gRibbonVerts);
  glDrawArrays(GL_LINES,0,gGridVerts+gColliderVerts+gGateVerts);
  if(gCrashVerts>0) glDrawArrays(GL_LINES,gGridVerts+gColliderVerts+gGateVerts+gRibbonVerts,gCrashVerts);
  if(gNumGates>0){ int gi=f->gate_idx; if(gi>=0 && gi<(int)gNumGates){
    std::vector<V> gv; buildGate(gv,gGates[gi],1.0f,1.0f,0.1f); gActiveGateVerts=(int)gv.size();
    glBindBuffer(GL_ARRAY_BUFFER,gVboActiveGate); glBufferData(GL_ARRAY_BUFFER,(GLsizeiptr)(gv.size()*sizeof(V)),gv.data(),GL_DYNAMIC_DRAW);
    glBindVertexArray(gVaoActiveGate); glDrawArrays(GL_LINES,0,gActiveGateVerts); } }
  Mat4 T,Rm,model; mat4Translate(T,f->pos_x,f->pos_y,f->pos_z); mat4FromQuat(Rm,f->quat_w,f->quat_x,f->quat_y,f->quat_z);
  mat4Mul(T,Rm,model); mat4Mul(vp,model,mvp); glUniformMatrix4fv(g_uMVP,1,GL_FALSE,mvp.m);
  glBindVertexArray(gVaoDrone); glDrawArrays(GL_LINES,0,gDroneVerts);
  { float R[9]; quatToR(f->quat_w,f->quat_x,f->quat_y,f->quat_z,R); float fwd[3]={1,0,0},fwdw[3]; mulMatVec3(R,fwd,fwdw);
    std::vector<V> av; pushLine(av,f->pos_x,f->pos_y,f->pos_z,f->pos_x+fwdw[0]*1.2f,f->pos_y+fwdw[1]*1.2f,f->pos_z+fwdw[2]*1.2f,0.2f,1.0f,0.3f);
    float vs=std::sqrt(f->vel_x*f->vel_x+f->vel_y*f->vel_y+f->vel_z*f->vel_z);
    if(vs>0.05f) pushLine(av,f->pos_x,f->pos_y,f->pos_z,f->pos_x+f->vel_x/vs*1.6f,f->pos_y+f->vel_y/vs*1.6f,f->pos_z+f->vel_z/vs*1.6f,1.0f,0.85f,0.1f);
    mat4Mul(vp,idm,mvp); glUniformMatrix4fv(g_uMVP,1,GL_FALSE,mvp.m);
    glBindBuffer(GL_ARRAY_BUFFER,gVboDrone); glBufferData(GL_ARRAY_BUFFER,(GLsizeiptr)(av.size()*sizeof(V)),av.data(),GL_DYNAMIC_DRAW);
    glBindVertexArray(gVaoDrone); glDrawArrays(GL_LINES,0,(int)av.size()); }
  if(gShowLidar||gShowFan){ std::vector<V> pts; std::vector<V> fan; reconstructLidar(frame,pts,gShowFan?&fan:nullptr);
    if(gShowLidar){ gLidarVerts=(int)pts.size(); glBindBuffer(GL_ARRAY_BUFFER,gVboLidar);
      glBufferData(GL_ARRAY_BUFFER,(GLsizeiptr)(pts.size()*sizeof(V)),pts.data(),GL_DYNAMIC_DRAW);
      glBindVertexArray(gVaoLidar); glUniform1f(g_uPointSize,2.5f); glDrawArrays(GL_POINTS,0,gLidarVerts); }
    if(gShowFan && !fan.empty()){ gFanVerts=(int)fan.size(); glBindBuffer(GL_ARRAY_BUFFER,gVboFan);
      glBufferData(GL_ARRAY_BUFFER,(GLsizeiptr)(fan.size()*sizeof(V)),fan.data(),GL_DYNAMIC_DRAW);
      glBindVertexArray(gVaoFan); glUniform1f(g_uPointSize,1.0f); glDrawArrays(GL_LINES,0,gFanVerts); }
    if(gShowTrail){ rebuildTrail(frame); std::vector<V> tv; size_t n=gTrailPos.size()/3;
      for(size_t i=0;i<n;++i) pushVertex(tv,gTrailPos[i*3],gTrailPos[i*3+1],gTrailPos[i*3+2],gTrailCol[i*3],gTrailCol[i*3+1],gTrailCol[i*3+2]);
      glBindBuffer(GL_ARRAY_BUFFER,gVboLidar); glBufferData(GL_ARRAY_BUFFER,(GLsizeiptr)(tv.size()*sizeof(V)),tv.data(),GL_DYNAMIC_DRAW);
      glBindVertexArray(gVaoLidar); glUniform1f(g_uPointSize,2.0f); glDrawArrays(GL_POINTS,0,(int)tv.size()); } }
  glBindVertexArray(0); glUseProgram(0);
}
}  // extern "C"
