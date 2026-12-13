# Copyright AStarship <https://astarship.net>.
"""TileWorld browser viewer: re-serves the _Seams TileWorld Flask sim behind the
shared single-user password on the standard port."""
import sys
from pathlib import Path

Directory = Path(__file__).resolve().parent
_SeamsDir = Directory.parent.parent / "_Seams" / "TileWorld"
sys.path.insert(0, str(_SeamsDir))
sys.path.insert(0, str(Directory.parent))

from _viewer import LoadSingleUserPassword, PasswordGate  # noqa: E402
from tileworld_flask import app, socketio  # noqa: E402

PORT = 6015

PasswordGate(app, LoadSingleUserPassword())

if __name__ == "__main__":
  socketio.run(app, host="0.0.0.0", port=PORT, debug=False,
               use_reloader=False, allow_unsafe_werkzeug=True)
