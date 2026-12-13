# Copyright AStarship <https://astarship.net>.
"""Shared single-user password gate for iGeek world viewers.

Every Worlds/<World>/<world>_server.py loads the one shared password from
~/igeek.env (SINGLE_USER_PASSWORD) and gates all routes behind HTTP Basic auth,
so one credential opens every world. Run a viewer with:

    cd Worlds/<World> && python3 <world>_server.py

Ports are per-world and documented in AGENTS.md
(contiguous from 6000, alphabetical).
"""
import os
from pathlib import Path

from flask import Response, request

HOME = Path.home()
ENV_PATH = HOME / "igeek.env"


def LoadSingleUserPassword():
  """Return SINGLE_USER_PASSWORD from the environment or ~/igeek.env.

  The process environment wins; otherwise the value is read from ~/igeek.env
  so a server started with a plain `python3 <world>_server.py` still picks up
  the shared credential. Returns '' when neither source has one.
  """
  password = os.environ.get("SINGLE_USER_PASSWORD", "")
  if password:
    return password
  if ENV_PATH.exists():
    for line in ENV_PATH.read_text().splitlines():
      line = line.strip()
      if line.startswith("SINGLE_USER_PASSWORD="):
        password = line.split("=", 1)[1].strip().strip("\"'")
        if password:
          return password
  return ""


def PasswordGate(app, password, username="astar"):
  """Require HTTP Basic auth (shared username + password) on every route.

  Fails closed: when the password is empty, every request is rejected rather
  than served unauthenticated.
  """
  def _require_password():
    if not password:
      return Response(
          "iGeek world viewer: no shared password configured",
          503,
          {"WWW-Authenticate": 'Basic realm="iGeek world viewer"'},
      )
    auth = request.authorization
    if (auth is None or auth.username != username or
        auth.password != password):
      return Response(
          "iGeek world viewer: sign-in required",
          401,
          {"WWW-Authenticate": 'Basic realm="iGeek world viewer"'},
      )
  app.before_request(_require_password)
  return app
