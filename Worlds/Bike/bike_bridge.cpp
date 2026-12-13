// Copyright AStarship <https://astarship.net>.
// The generated build TU includes the real project headers before this adapter.
namespace iGeek {
struct ABikeBrowser
{
  TileMap map;
  TVehicleRoute route;
  TBikeState initial;
  ABikeEnv* env = _NilP;
  ABikeBrowser() : map(1.0f, 120, 64) {}
  ~ABikeBrowser() { delete env; }
};
}
extern "C" {
void* BikeBrowserCreate(ISC scenario, IUD seed) {
  if (scenario < 0 || scenario >= iGeek::BikeScenarioCount) return _NilP;
  auto* bike = new iGeek::ABikeBrowser;
  auto* planner = new iGeek::AVehiclePlanner;
  BOL ok = iGeek::TBikeScenarioBuild(bike->map, scenario, *planner, bike->route, bike->initial);
  delete planner;
  if (!ok) { delete bike; return _NilP; }
  bike->env = new iGeek::ABikeEnv(bike->map, bike->route, bike->initial, seed);
  return bike;
}
void BikeBrowserDestroy(void* handle) { delete static_cast<iGeek::ABikeBrowser*>(handle); }
FPD BikeBrowserStep(void* handle, ISC mode, ISC frames, FPD steer, FPD throttle, FPD brake, FPD foot_down) {
  auto& env = *static_cast<iGeek::ABikeBrowser*>(handle)->env;
  FPD reward = 0;
  iGeek::TBikeControl control;
  control.steer = steer; control.throttle = throttle; control.brake = brake;
  control.foot_down = foot_down > 0.5;
  for (ISC i = 0; i < frames && !env.Done(); ++i)
    reward += mode == 0 ? env.Step(iGeek::BikeCruise) :
              mode == 2 ? env.Step(iGeek::BikeStop) : env.StepControl(control);
  return reward;
}
void BikeBrowserBarrier(void* handle) {
  auto& bike = *static_cast<iGeek::ABikeBrowser*>(handle);
  for (ISC y = 0; y < 64; ++y)
    bike.map.AddTile(45, y, iGeek::TIntRect(), true, iGeek::VehicleWall);
}
void BikeBrowserState(void* handle, FPD* output, FPC* observation) {
  auto& env = *static_cast<iGeek::ABikeBrowser*>(handle)->env;
  auto& state = env.State();
  FPD values[] = {state.x, state.y, state.heading, state.forward, state.lateral,
    state.yaw_rate, state.roll, state.roll_rate, state.steer, state.time, state.distance,
    state.lateral_accel, state.utilization, FPD(env.Status()), env.GoalDistance(),
    FPD(env.Metrics().frames), FPD(state.fallen ? 1 : 0), FPD(state.supported ? 1 : 0)};
  for (ISC i = 0; i < 18; ++i) output[i] = values[i];
  for (ISC i = 0; i < 21; ++i) observation[i] = env.Observation()[i];
}
ISC BikeBrowserMap(void* handle, ISC* tiles, FPD* route) {
  auto& bike = *static_cast<iGeek::ABikeBrowser*>(handle);
  for (ISC y = 0; y < 64; ++y) for (ISC x = 0; x < 120; ++x) {
    auto* tile = bike.map.TileAt(x, y);
    tiles[y * 120 + x] = bike.map.CellBlocked(x, y) ? 106 : tile ? tile->GetType() : 100;
  }
  for (ISC i = 0; i < bike.route.count; ++i) {
    route[2*i] = bike.route.points[i].x; route[2*i+1] = bike.route.points[i].y;
  }
  return bike.route.count;
}
}
