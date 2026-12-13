# Copyright AStarship <https://astarship.net>.
import unittest


def RunUntilDone(bike, mode='pilot', frames=5, limit=1000, **control):
  for _ in range(limit):
    if bike.State()['done']:
      break
    bike.Step(mode, frames, **control)
  return bike.State()


class BikeDemoTests(unittest.TestCase):
  def test_native_episode(self):
    from bike_demo import ABikeDemo
    with ABikeDemo('straight', 7) as bike:
      first = bike.State()
      self.assertEqual(first['status'], 'running')
      self.assertEqual(len(first['observation']), 21)
      state = RunUntilDone(bike)
      self.assertEqual(state['status'], 'goal')
      self.assertLess(state['forward'], .15)
      self.assertLess(state['goal_distance'], 1.2)
      self.assertGreater(state['time'], 0)

  def test_all_scenarios_reach_goal(self):
    from bike_demo import ABikeDemo
    for scenario in ('straight', 'curves', 'obstacle', 'gravel', 'ice',
                     'uphill', 'downhill', 'launch'):
      with ABikeDemo(scenario, 41) as bike:
        state = RunUntilDone(bike)
        self.assertEqual(state['status'], 'goal', scenario)
        self.assertLess(state['forward'], .15, scenario)

  def test_unassisted_falls(self):
    # Negative control: raw throttle with no steering cannot balance the
    # unstable single-track roll; the bike falls in ~1.6 s (README).
    from bike_demo import ABikeDemo
    with ABikeDemo('straight', 7) as bike:
      state = RunUntilDone(bike, mode='manual', throttle=1.0, foot_down=1, limit=300)
      self.assertEqual(state['status'], 'fallen')
      self.assertGreaterEqual(abs(state['roll']), 0.7)

  def test_manual_accelerates(self):
    from bike_demo import ABikeDemo
    with ABikeDemo('straight', 7) as bike:
      initial = bike.State()['forward']
      for _ in range(8):
        bike.Step('manual', 5, throttle=1.0, foot_down=1)
      self.assertGreater(bike.State()['forward'], initial + 0.2)

  def test_foot_down_supports_launch(self):
    # Foot down stands the bike at low speed; pedalling launches it.
    from bike_demo import ABikeDemo
    with ABikeDemo('launch', 7) as bike:
      self.assertAlmostEqual(bike.State()['forward'], 0, places=3)
      for _ in range(5):
        bike.Step('manual', 5, throttle=0.0, foot_down=1)
      self.assertTrue(bike.State()['supported'], 'foot down should stand the bike')
      for _ in range(40):
        bike.Step('manual', 5, throttle=1.0, foot_down=1)
      self.assertGreater(bike.State()['forward'], 2.0, 'pedalling should launch from rest')

  def test_invalid_input_rejected_without_mutation(self):
    from bike_demo import ABikeDemo
    with ABikeDemo('straight', 7) as bike:
      before = bike.State()
      for bad in (dict(steer=2.0), dict(throttle=5), dict(brake=-1), dict(steer=float('nan')),
                  dict(foot_down=0.5), dict(foot_down=True), dict(frames=0), dict(frames=99),
                  dict(throttle='fast')):
        with self.assertRaises(ValueError, msg=bad):
          bike.Step('manual', **{'frames': 5, **bad})
        for invalid_mode in ('autopilot', '', 'MANUAL'):
          with self.assertRaises(ValueError):
            bike.Step(invalid_mode)
        self.assertEqual(bike.State(), before)

  def test_barrier_stops_driver(self):
    from bike_demo import ABikeDemo
    with ABikeDemo('straight', 7) as bike:
      bike.Barrier()
      state = RunUntilDone(bike)
      self.assertIn(state['status'], ('blocked', 'collision'))
      self.assertLessEqual(state['x'], 50, 'driver must not pass through the barrier wall')

  def test_obstacle_pilot_routes(self):
    from bike_demo import ABikeDemo
    with ABikeDemo('obstacle', 7) as bike:
      state = RunUntilDone(bike)
      self.assertEqual(state['status'], 'goal')
      self.assertGreater(state['x'], 100, 'pilot should route around the obstacle')

  def test_map_and_route(self):
    from bike_demo import ABikeDemo
    with ABikeDemo('obstacle', 7) as bike:
      world = bike.Map()
      self.assertEqual((world['width'], world['height']), (120, 64))
      self.assertEqual(len(world['tiles']), 120 * 64)
      self.assertAlmostEqual(world['route'][0][0], 8.5, places=1)
      self.assertAlmostEqual(world['route'][-1][0], 108.5, places=1)
      self.assertAlmostEqual(world['route'][-1][1], 32.5, places=1)
      self.assertIn(106, world['tiles'])
      wall_cells = world['tiles']
      for x in range(50, 59):
        for y in range(25, 41):
          self.assertEqual(wall_cells[y * 120 + x], 106)

  def test_seed_determinism(self):
    from bike_demo import ABikeDemo
    traces = []
    for _ in range(2):
      with ABikeDemo('curves', 99) as bike:
        trace = []
        for _ in range(40):
          bike.Step('pilot', 5)
          state = bike.State()
          trace.append((round(state['x'], 9), round(state['y'], 9), state['status']))
        traces.append(trace)
    self.assertEqual(traces[0], traces[1])
    self.assertGreater(len(traces[0]), 0)


if __name__ == '__main__':
  unittest.main()
