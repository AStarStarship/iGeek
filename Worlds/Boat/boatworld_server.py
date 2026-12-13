# Copyright AStarship <https://astarship.net>.
"""BoatWorld browser viewer behind the shared single-user password."""
import sys
from pathlib import Path

from flask import Flask, jsonify, send_from_directory

Directory = Path(__file__).resolve().parent
sys.path.insert(0, str(Directory.parent))
from _viewer import LoadSingleUserPassword, PasswordGate  # noqa: E402

WORLD_NAME = "BoatWorld"
PORT = 6003
HTML = Directory / "boatworld.html"


def CreateApp():
  app = Flask(__name__, static_folder=None)
  app.config["MAX_CONTENT_LENGTH"] = 4096

  @app.after_request
  def Headers(response):
    response.headers["Cache-Control"] = "no-store"
    response.headers["X-Content-Type-Options"] = "nosniff"
    return response

  @app.get("/")
  def Index():
    if HTML.exists():
      return send_from_directory(Directory, HTML.name)
    return ("<!doctype html><html><head><meta charset=\"utf-8\">"
            "<title>" + WORLD_NAME + "</title></head>"
            "<body style=\"font-family:sans-serif;margin:2rem\">"
            "<h1>" + WORLD_NAME + "</h1>"
            "<p>World viewer placeholder &mdash; the browser page for this "
            "world is not wired yet. See <code>/api/manifest</code>.</p>"
            "</body></html>")

  @app.get("/api/manifest")
  def Manifest():
    return jsonify({"name": WORLD_NAME, "port": PORT,
                    "html": HTML.name if HTML.exists() else None})

  return app


app = CreateApp()
PasswordGate(app, LoadSingleUserPassword())

if __name__ == "__main__":
  app.run(host="0.0.0.0", port=PORT, debug=False, threaded=True)
