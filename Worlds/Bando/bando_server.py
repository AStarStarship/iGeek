# Copyright AStarship <https://astarship.net>.
"""Serve the BandoWorld viewer (WebGL cockpit + fixed-step plant API).

Watch the drone world on the LAN, behind the one shared single-user password
loaded from the environment or ``~/igeek.env`` (``SINGLE_USER_PASSWORD`` --
the same credential every other world viewer uses). This is development
tooling in the named carve-out (`Worlds/<World>/<world>_server.py`): it is
not part of the simulation core, no gym or world code may depend on it, and
it is ported to the native stack before being treated as product.

Run:

    cd Worlds/Bando && python3 bando_server.py
    # PORT=6017 python3 bando_server.py

Port 6017 -- next in the 6000+ alphabetical world order, appended after the
contiguous 6000..6016 block because Bando joined later. Bind ``0.0.0.0``.
"""
import os
import sys

from flask import Flask

Directory = os.path.dirname(os.path.abspath(__file__))
Parent = os.path.dirname(Directory)  # Worlds/

for path in (Directory, Parent):
  if path not in sys.path:
    sys.path.insert(0, path)

from _viewer import LoadSingleUserPassword, PasswordGate  # noqa: E402
from BandoWorldApi import register_bando_routes  # noqa: E402

DEFAULT_PORT = 6017


def CreateApp():
  app = Flask(__name__)
  # Fails closed: with no configured password the gate rejects every request.
  # Shared username: "astarcale".
  PasswordGate(app, LoadSingleUserPassword(), username="astarcale")
  # auth=None: the global HTTP Basic gate above covers every route, so the
  # per-route wrapper is not needed. sim_dir = this directory, where
  # DroneWorldSim / quad_physics / BandoSceneGen live.
  register_bando_routes(app, None, Directory)
  return app


def main():
  app = CreateApp()
  port = int(os.environ.get("PORT", DEFAULT_PORT))
  app.run(host="0.0.0.0", port=port, debug=False, threaded=True)


if __name__ == "__main__":
  main()
