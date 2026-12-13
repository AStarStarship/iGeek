#!/usr/bin/env python3
"""BodyWorld viewer: serves the sagittal biped trace produced by the C++ world.

The physics is iGeek's BodyWorld (Worlds/BodyWorld/BodyWorld.hxx), stepped by
_Seams/build/BodyWorldTrace. This server only reads the JSON track and draws it.
"""
import json
import os
import subprocess
import sys

from flask import Flask, jsonify, request, send_from_directory

HERE = os.path.dirname(os.path.abspath(__file__))
IGEEK = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
TRACE = os.path.join(HERE, "bodyworld_trace.json")
TRACE_BIN = os.path.join(IGEEK, "_Seams", "build", "BodyWorldTrace")

app = Flask(__name__)


@app.route("/")
def index():
    return send_from_directory(HERE, "BodyWorld.html")


@app.route("/api/trace")
def api_trace():
    if not os.path.exists(TRACE):
        return jsonify({"error": "no trace yet"}), 404
    with open(TRACE, "r", encoding="utf-8") as handle:
        return app.response_class(handle.read(), mimetype="application/json")


@app.route("/api/rerun")
def api_rerun():
    frames = min(max(int(request.args.get("frames", 800)), 10), 20000)
    if not os.path.exists(TRACE_BIN):
        return jsonify({"error": "BodyWorldTrace not built"}), 500
    done = subprocess.run([TRACE_BIN, str(frames), TRACE],
                          capture_output=True, text=True, timeout=600)
    return jsonify({"returncode": done.returncode,
                    "stdout": done.stdout.strip(),
                    "stderr": done.stderr.strip()[-400:]})


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 3011
    app.run(host="0.0.0.0", port=port, debug=False)
