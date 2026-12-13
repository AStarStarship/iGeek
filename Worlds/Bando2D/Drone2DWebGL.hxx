// Copyright AStarship <https://astarship.net>.
// Drone 2D WebGL renderer implementation.
//
// Chimera+: immutable → CamelCase, mutable → lower_snake_case.

#include "Drone2DWebGL.h"
#include "DroneWorld2D.hxx"
#include "../../CrabsTK/Exo/Canvas.hxx"
#include "../../CrabsTK/Exo/Window.hxx"
#include "../../CrabsTK/Plot/Plot.hxx"
#if _Seam >= _iGeekDroneWorld2DCore
namespace iGeek {
using namespace CTK;

Drone2DWebGL::Drone2DWebGL() = default;

BOL Drone2DWebGL::Open(ISN width, ISN height, const CHA* title) {
  if (!window_.Init(width, height, title)) return false;
  /* The canvas draws inside the environment's Room — the only Room in the
     process. On-screen pixels and the sim's state are the same allocation,
     so nothing is copied between a "sim world" and a "render world". */
  if (!canvas_.Init(*demo_.Environment().Room(), figure_w_, figure_h_, Exo::IWhite)) {
    window_.Close();
    return false;
  }
  running_ = true;
  return true;
}

void Drone2DWebGL::Close() {
  running_ = false;
  /* Detach the Wall from the Room before the GL context goes away, and before
     the sim (which owns the Room) is destroyed. */
  canvas_.Release();
  texture_.Release();
  window_.Close();
}

void Drone2DWebGL::Frame() {
  /* 1. Sim: advance one control frame under the policy. */
  if (!demo_.Done()) demo_.Step();

  /* 2. Rasterize into the Room canvas. The Figure borrows those pixels, so
     there is no second image allocation anywhere in the frame. */
  Exo::CImage& img = canvas_.Image();
  Plot::Figure fig(img);
  /* Add axes showing workspace and drone state.
     We use two axes similar to the arm demo but adapted for drone: */
  /* Workspace axis: position x/y in left portion */
  fig.AddAxis(0.05, 0.40, 0.55, 0.95);
  /* State axis: orientation/height in right portion */
  fig.AddAxis(0.58, 0.40, 0.97, 0.95);

  fig.SetCurrentAxis(0);
  Exo::Fill(img, Exo::IWhite);
  Plot::RenderFrame(fig);    //< frame, grid, ticks

  /* Render drone state on top: */
  // Draw position as a circle at (x, y) normalized
  // Draw orientation as an arrow from position in direction of roll/pitch/yaw
  // Draw altitude as color (blue=low, red=high)
  demo_.RenderFigure(fig);   //< series on top (we'll add this method conceptually)

  /* 3. Upload the same pixels and blit them into the window. */
  texture_.Upload(img);
  window_.BeginFrame();
  if (!window_.Poll()) {
    running_ = false;
    return;
  }
  window_.EndFrame(18, 18, 22, 255);
  texture_.Draw(window_.Width(), window_.Height(), 0, 0, img.width, img.height);
  window_.Swap();
}

void Drone2DWebGL::Run(BOL auto_reset) {
  while (running_) {
    Frame();
    if (running_ && demo_.Done() && auto_reset) demo_.Reset();
  }
}

} //< namespace iGeek
#endif
