// IgeekHumanoidWebGL.cpp — pure-C++ WebGL2 body-trace (.igkb) renderer.
// Depends ONLY on <GLES3/gl3.h> + <emscripten/html5.h> + IgeekBodyTrace.hpp.
// Draws the geom primitive set the header describes: ZERO forward kinematics.
#include <GLES3/gl3.h>
#include <emscripten/html5.h>
#include <emscripten/emscripten.h>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <vector>
#include "IgeekBodyTrace.hpp"
using namespace iGeek::IgeekBodyTrace;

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
static GLuint gVaoBody=0, gVboBody=0;
static int gW=800, gH=600; static bool gGlReady=false;
static float gYaw=-0.6f, gPitch=0.35f, gDist=4.0f, gTarget[3]={0,0,0.5f};
static uint8_t* gTrace=nullptr; static size_t gTraceLen=0;
static const BodyTraceHeader* gHdr=nullptr;
static const GeomDesc* gGeoms=nullptr;
static const FrameMeta* gFrameMeta=nullptr;
static const GeomPose* gPoses=nullptr;
static uint32_t gNumFrames=0, gNumGeoms=0;
static std::vector<int> gGeomStart, gGeomCount;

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

// --- local-space wireframe builders (capsule/cylinder axis along +Z) ---
static void buildBoxWire(std::vector<V>& v, float hx, float hy, float hz, float r, float g, float b) {
  float p[8][3]; int k=0;
  for(int i=0;i<2;++i) for(int j=0;j<2;++j) for(int l=0;l<2;++l)
    { p[k][0]=(i?hx:-hx); p[k][1]=(j?hy:-hy); p[k][2]=(l?hz:-hz); ++k; }
  const int E[12][2]={{0,1},{2,3},{4,5},{6,7},{0,2},{1,3},{4,6},{5,7},{0,4},{1,5},{2,6},{3,7}};
  for(int e=0;e<12;++e) pushLine(v,p[E[e][0]][0],p[E[e][0]][1],p[E[e][0]][2],p[E[e][1]][0],p[E[e][1]][1],p[E[e][1]][2],r,g,b);
}
static void ring(std::vector<V>& v, float rad, float z, float r, float g, float b, int N) {
  float prev[2]={rad,0.0f};
  for(int i=1;i<=N;++i){ float a=2.0f*3.14159265f*(float)i/(float)N;
    float nx=rad*std::cos(a), ny=rad*std::sin(a);
    pushLine(v,prev[0],prev[1],z,nx,ny,z,r,g,b); prev[0]=nx; prev[1]=ny; }
}
static void buildSphereWire(std::vector<V>& v, float rad, float r, float g, float b) {
  const int N=24;
  for(int plane=0;plane<3;++plane){ float prev[3]={rad,0,0};
    for(int i=1;i<=N;++i){ float a=2.0f*3.14159265f*(float)i/(float)N; float ca=std::cos(a), sa=std::sin(a); float p[3];
      if(plane==0){p[0]=rad*ca;p[1]=rad*sa;p[2]=0;}
      else if(plane==1){p[0]=rad*ca;p[1]=0;p[2]=rad*sa;}
      else {p[0]=0;p[1]=rad*ca;p[2]=rad*sa;}
      pushLine(v,prev[0],prev[1],prev[2],p[0],p[1],p[2],r,g,b); prev[0]=p[0];prev[1]=p[1];prev[2]=p[2]; } }
}
static void buildCylinderWire(std::vector<V>& v, float rad, float half, float r, float g, float b) {
  ring(v, rad, -half, r,g,b, 16); ring(v, rad, half, r,g,b, 16);
  for(int i=0;i<4;++i){ float a=2.0f*3.14159265f*(float)i/4.0f;
    pushLine(v,rad*std::cos(a),rad*std::sin(a),-half,rad*std::cos(a),rad*std::sin(a),half,r,g,b); }
}
static void buildCapsuleWire(std::vector<V>& v, float rad, float half, float r, float g, float b) {
  buildCylinderWire(v, rad, half, r,g,b);
  const int N=12;
  for(int plane=0;plane<2;++plane){ float p0[2]={0,0};
    for(int i=0;i<=N;++i){ float a=3.14159265f*(float)i/(float)N; // 0..pi
      float u=rad*std::cos(a), z=half+rad*std::sin(a); // arc from ring to pole
      float x = (plane==0)? u : 0.0f; float y = (plane==0)? 0.0f : u;
      if(i==0){ p0[0]=x; p0[1]=y; continue; }
      // bottom cap (-z) and top cap (+z)
      pushLine(v,p0[0],p0[1],-z,x,y,-z,r,g,b);
      pushLine(v,p0[0],p0[1], z,x,y, z,r,g,b);
      p0[0]=x; p0[1]=y; } }
}
static void buildPlaneWire(std::vector<V>& v, float hx, float hy, float r, float g, float b) {
  if(hx<=0) hx=2.0f; if(hy<=0) hy=2.0f;
  const int N=16;
  for(int i=0;i<=N;++i){ float c=-hx+2.0f*hx*(float)i/(float)N;
    pushLine(v,c,-hy,0,c,hy,0,r,g,b); pushLine(v,-hx,c,0,hx,c,0,r,g,b); }
}

static void buildBodyGeometry() {
  std::vector<V> v; v.reserve((size_t)gNumGeoms*64);
  gGeomStart.assign(gNumGeoms,0); gGeomCount.assign(gNumGeoms,0);
  for(uint32_t i=0;i<gNumGeoms;++i){
    const GeomDesc& d=gGeoms[i];
    float r=d.rgba_r, g=d.rgba_g, b=d.rgba_b;
    gGeomStart[i]=(int)v.size();
    switch(d.geom_type){
      case kGeomPlane:    buildPlaneWire(v, d.size0, d.size1, r,g,b); break;
      case kGeomSphere:   buildSphereWire(v, d.size0, r,g,b); break;
      case kGeomCapsule:  buildCapsuleWire(v, d.size0, d.size1, r,g,b); break;
      case kGeomBox:      buildBoxWire(v, d.size0, d.size1, d.size2, r,g,b); break;
      case kGeomCylinder: buildCylinderWire(v, d.size0, d.size1, r,g,b); break;
      default: break;
    }
    gGeomCount[i]=(int)v.size()-gGeomStart[i];
  }
  glBindBuffer(GL_ARRAY_BUFFER,gVboBody);
  glBufferData(GL_ARRAY_BUFFER,(GLsizeiptr)(v.size()*sizeof(V)),v.empty()?nullptr:v.data(),GL_STATIC_DRAW);
  emscripten_console_log(("buildBodyGeometry: geoms="+std::to_string(gNumGeoms)+" verts="+std::to_string(v.size())).c_str());
}

static void computeBounds(float* cx, float* cy, float* cz, float* diag) {
  float mn[3]={1e9f,1e9f,1e9f}, mx[3]={-1e9f,-1e9f,-1e9f};
  if(gNumGeoms>0 && gNumFrames>0){
    for(uint32_t i=0;i<gNumGeoms;++i){ const GeomPose& p=gPoses[i];
      if(p.pos_x<mn[0])mn[0]=p.pos_x; if(p.pos_y<mn[1])mn[1]=p.pos_y; if(p.pos_z<mn[2])mn[2]=p.pos_z;
      if(p.pos_x>mx[0])mx[0]=p.pos_x; if(p.pos_y>mx[1])mx[1]=p.pos_y; if(p.pos_z>mx[2])mx[2]=p.pos_z; }
  }
  *cx=(mn[0]+mx[0])*0.5f; *cy=(mn[1]+mx[1])*0.5f; *cz=(mn[2]+mx[2])*0.5f;
  float dx=mx[0]-mn[0], dy=mx[1]-mn[1], dz=mx[2]-mn[2];
  *diag=std::sqrt(dx*dx+dy*dy+dz*dz); if(*diag<1e-3f)*diag=2.0f;
}
}  // namespace

extern "C" {
EMSCRIPTEN_KEEPALIVE int igb_init_gl() {
  if(gGlReady) return 1;
  EmscriptenWebGLContextAttributes attrs; emscripten_webgl_init_context_attributes(&attrs);
  attrs.majorVersion=2; attrs.minorVersion=0; attrs.alpha=false; attrs.depth=true; attrs.stencil=false; attrs.antialias=true; attrs.preserveDrawingBuffer=true;
  attrs.powerPreference=EM_WEBGL_POWER_PREFERENCE_HIGH_PERFORMANCE;
  EMSCRIPTEN_WEBGL_CONTEXT_HANDLE ctx=emscripten_webgl_create_context("#igeekCanvas",&attrs);
  if(ctx<=0){ emscripten_console_log("igb_init_gl: WebGL2 context creation FAILED"); return 0; }
  emscripten_webgl_make_context_current(ctx);
  if(!buildProgram()) return 0;
  glGenVertexArrays(1,&gVaoBody); glGenBuffers(1,&gVboBody);
  glBindVertexArray(gVaoBody); glBindBuffer(GL_ARRAY_BUFFER,gVboBody);
  glEnableVertexAttribArray(0); glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,sizeof(V),(void*)0);
  glEnableVertexAttribArray(1); glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,sizeof(V),(void*)(3*sizeof(float)));
  glBindVertexArray(0);
  glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LESS); glViewport(0,0,gW,gH);
  gGlReady=true; emscripten_console_log("igb_init_gl: WebGL2 context + program ready"); return 1;
}
EMSCRIPTEN_KEEPALIVE int igb_load(const uint8_t* data, int len) {
  if(!data || len<(int)sizeof(BodyTraceHeader)) return 0;
  const BodyTraceHeader* h=reinterpret_cast<const BodyTraceHeader*>(data);
  if(h->magic!=kMagicIGKB){ emscripten_console_log("igb_load: bad magic"); return 0; }
  uint8_t* copy=new uint8_t[len]; std::memcpy(copy,data,len); delete[] gTrace; gTrace=copy; gTraceLen=(size_t)len;
  gHdr=reinterpret_cast<const BodyTraceHeader*>(gTrace);
  gGeoms=reinterpret_cast<const GeomDesc*>(gTrace+gHdr->off_geom_desc);
  gFrameMeta=reinterpret_cast<const FrameMeta*>(gTrace+gHdr->off_frame_meta);
  gPoses=reinterpret_cast<const GeomPose*>(gTrace+gHdr->off_geom_pose);
  gNumFrames=gHdr->num_frames; gNumGeoms=gHdr->num_geoms;
  float cx,cy,cz,diag; computeBounds(&cx,&cy,&cz,&diag);
  gTarget[0]=cx; gTarget[1]=cy; gTarget[2]=cz; gDist=diag*1.4f;
  if(gGlReady) buildBodyGeometry();
  emscripten_console_log(("igb_load: frames="+std::to_string(gNumFrames)+" geoms="+std::to_string(gNumGeoms)+" dist="+std::to_string(gDist)).c_str());
  return 1;
}
EMSCRIPTEN_KEEPALIVE void igb_set_camera(float yaw, float pitch, float dist, float tx, float ty, float tz){
  gYaw=yaw; gPitch=pitch; gDist=dist; gTarget[0]=tx; gTarget[1]=ty; gTarget[2]=tz;
}
EMSCRIPTEN_KEEPALIVE void igb_resize(int w, int h){ if(w<1)w=1; if(h<1)h=1; gW=w; gH=h; glViewport(0,0,w,h); }
EMSCRIPTEN_KEEPALIVE void igb_render_frame(int frame) {
  if(!gGlReady || !gHdr || gNumFrames==0) return;
  if(frame<0) frame=0; if(frame>=(int)gNumFrames) frame=(int)gNumFrames-1;
  glClearColor(0.055f,0.06f,0.085f,1.0f); glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT); glUseProgram(gProg);
  Mat4 proj, view; mat4Perspective(proj,0.9f,(float)gW/(float)gH,0.01f,500.0f);
  float cp=std::cos(gPitch), sp=std::sin(gPitch), cy=std::cos(gYaw), sy=std::sin(gYaw);
  float eye[3]={gTarget[0]+gDist*cp*cy, gTarget[1]+gDist*cp*sy, gTarget[2]+gDist*sp};
  float up[3]={0,0,1};
  mat4LookAt(view,eye,gTarget,up);
  Mat4 vp; mat4Mul(proj,view,vp);
  glUniform1f(g_uPointSize,1.0f);
  glBindVertexArray(gVaoBody);
  const GeomPose* block=gPoses+(size_t)frame*gNumGeoms;
  for(uint32_t i=0;i<gNumGeoms;++i){
    if(gGeomCount[i]<=0) continue;
    const GeomPose& p=block[i];
    Mat4 T,Rm,model,mvp; mat4Translate(T,p.pos_x,p.pos_y,p.pos_z); mat4FromQuat(Rm,p.quat_w,p.quat_x,p.quat_y,p.quat_z);
    mat4Mul(T,Rm,model); mat4Mul(vp,model,mvp);
    glUniformMatrix4fv(g_uMVP,1,GL_FALSE,mvp.m);
    glDrawArrays(GL_LINES,gGeomStart[i],gGeomCount[i]);
  }
  glBindVertexArray(0); glUseProgram(0);
}
EMSCRIPTEN_KEEPALIVE void igb_get_camera(float* out) {
  out[0]=gYaw; out[1]=gPitch; out[2]=gDist; out[3]=gTarget[0]; out[4]=gTarget[1]; out[5]=gTarget[2];
}
}  // extern "C"
