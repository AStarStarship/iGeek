# iGeek

Headless contiguous data-driven RL Interactive Gym Environment and Educational Kit built using the Chinese Room Abstract Stack Toolkit (CrabsTK) and ASCIICrabs C++ API; no C++ Standard Library used.

## Viewing a world in your browser (Flask LAN server)

Every `Worlds/<World>/` ships a small Flask server that serves that world's
simulation to a browser over the LAN. All servers share one password, so one
sign-in opens any world.

### One-time setup

1. Store the shared password. The server reads it automatically from
   `~/igeek.env` (a `SINGLE_USER_PASSWORD=...` line), or from the process
   environment:

       echo 'SINGLE_USER_PASSWORD=your-password' > ~/igeek.env

2. Install the Python dependencies:

       pip install flask flask-socketio

   `flask-socketio` is only needed by the three SocketIO-backed viewers
   (Arm2D, Pac, Tile); the rest need only `flask`.

### Start a world

    cd Worlds/<World>
    python3 <world>_server.py

### Open it

    http://<host-ip>:<port>/

Sign in with username `astar` and the password from `~/igeek.env`. Servers bind
`0.0.0.0`, so any machine on the LAN can reach them.

### Ports

Each viewer server binds a fixed port:

| World | Port | Server |
| --- | --- | --- |
| Arm | 6000 | `Worlds/Arm/ArmWorldServer.py` |
| Arm2D | 6001 | `Worlds/Arm2D/armworld2d_server.py` |
| Bike | 6002 | `Worlds/Bike/bike_server.py` |
| Boat | 6003 | `Worlds/Boat/boatworld_server.py` |
| Car2D | 6004 | `Worlds/Car2D/car_server.py` |
| Cards | 6006 | `Worlds/Cards/cards_server.py` |
| ExoArena | 6007 | `Worlds/ExoArena/exoarena_server.py` |
| Maze2D | 6008 | `Worlds/Maze2D/maze_server.py` |
| Pac | 6009 | `Worlds/Pac/pac_server.py` |
| Polygon | 6010 | `Worlds/Polygon/polygon_server.py` |
| Prisoner | 6011 | `Worlds/Prisoner/prisoner_server.py` |
| Space | 6012 | `Worlds/Space/space_server.py` |
| Sudoku | 6013 | `Worlds/Sudoku/sudoku_server.py` |
| Terminal | 6014 | `Worlds/Terminal/terminal_server.py` |
| Tile | 6015 | `Worlds/Tile/tile_server.py` |
| Typing | 6016 | `Worlds/Typing/typing_server.py` |

Port 6005 is unused in this repository.

## Writing an agent

Every iGeek agent runs one loop, regardless of world: reset the batch, observe,
write one action per parallel environment, step, read rewards/terminals, repeat
until done.

```cpp
gym.ResetBatch();
while (!done) {
  // read gym.Observations() and gym.ActionMask()
  gym.Actions()[env] = ...;   // one action per env
  gym.StepBatch();
  // read gym.Rewards() and gym.Terminals()
}
```

Two ways to build an agent:

- **Baseline / heuristic** — drive a `Gym` directly. The minimal example is
  `RandomPolicyAgent.h` / `.hxx`: it samples a uniform legal action every step.
  Copy it and replace the sampling with your own policy.
- **Trainable (PPO)** — implement the `Policy` interface (`Policy.h`):
  `Forward()`, `SampleActions()`, `Backward()`. The working reference net is
  `TLinearPolicy` (`LinearPolicy.hxx`); `PPO.h` / `.hxx` is the training loop
  (GAE + clipped PPO).

The environment contract (observation/action sizes, reward range, determinism)
is the `EnvironmentManifest` (`EnvironmentManifest.h`), read via
`Gym::Manifest()`.

The example is verified in the seam suite (`_Seams/Gym/05.RandomPolicyAgent.hxx`):
the loop, action-mask respect, and seed determinism are all checked.

## License

Copyright [AStarship](https://astarship.net)™; most rights reserved,
third-party commercialization prohibited without license, mandatory improvement donations,
licensed under the AStartup Strong Source-available License that YOU MUST
CONSENT TO at <https://github.com/AStarStarship/iGeek>.

### Legal Agreement

This source form is source-available content, the Writings and Discoveries,
written by and containing intellectual property belonging to the IP Owner.
The Writings and Discoveries consist of the documents, files, source code,
technology design files, art, trademarks, and other content contained in
this file, folder, and the GitHub repository, the Repo, located at
<https://github.com/AStarStarship/iGeek>. The Writings and Discoveries are
published under the AStartup Strong Source-available License, the License,
which is a non-commercial open-source license and is for educational and
demonstration purposes only. To use the Writings and Discoveries for
commercial purposes, you must download and purchase a license for
commercial use of the Writings and Discoveries from
<https://astarship.net>, and you will be bound by the license agreed upon
before downloading the Writings and Discoveries. You may use, reproduce,
publicly display, and modify the Writings and Discoveries so long as you
submit and donate fixes and derived intellectual property, the Donated
Ideas, to the Repo as an Issue ticket to become part of the Writings and
Discoveries. You may not sell the Writings and Discoveries or otherwise
profit from derivative works created from the Writings and Discoveries,
referred to as Third-party commercialization, without the expressed written
permission of the copyright holder. Unless required by applicable law or
agreed to in writing, the Writings and Discoveries distributed under the
License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS
OF ANY KIND, either express or implied.
