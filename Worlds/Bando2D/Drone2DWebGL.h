// Copyright AStarship <https://astarship.net>.
// Drone 2D WebGL renderer for iGeek simulator.
//
// Chimera+: immutable → CamelCase, mutable → lower_snake_case.

#ifndef _iGeekDrone2DWebGLH
#define _iGeekDrone2DWebGLH
#if _Seam >= _iGeekDroneWorld2DCore
#include "DroneWorld2D.h"
#include "../../CrabsTK/Exo/Canvas.h"
#include "../../CrabsTK/Exo/Window.h"

namespace iGeek {

/* Drone 2D WebGL presentation.
   Owns the window, the texture, the drone world and the canvas that draws inside the world's Room.
   Follows the same pattern as Arm2DWebGL but for drone visualization. */
class Drone2DWebGL {
 public:
  Drone2DWebGL();
  /* Open the window + GL context and bind a canvas to the environment Room.
     @return false on failure (the window is closed again). */
  BOL Open(ISN width = 1024, ISN height = 768,
           const CHA* title = "Drone2D  //  Quadrotor visualization");
  /* Run until the window closes. Resets the episode when it ends and
     auto_reset is set. */
  void Run(BOL auto_reset = true);
  /* One frame: step the sim, rasterize the figure, upload, present. Public so
     an application can drive its own loop (and so a headless video driver can
     exercise the real window path). */
  void Frame();
  void Close();

  /* The Room-backed canvas the figure is rasterized into. */
  CTK::Exo::AVCanvas& Canvas() { return canvas_; }

 private:
  CTK::Exo::AWindow window_;
  CTK::Exo::ATexture texture_;
  DroneWorld demo_;             //< owns the one Room that canvas_ draws in.
  CTK::Exo::AVCanvas canvas_;   //< after demo_: destroyed before its Room.
  ISN figure_w_ = ISN(Arm2DFigWidth);  //< reuse arm fig dims constant, or define drone fig width
  ISN figure_h_ = ISN(Arm2DFigHeight);
  BOL running_ = false;
};

} //< namespace iGeek
#endif
#endif
