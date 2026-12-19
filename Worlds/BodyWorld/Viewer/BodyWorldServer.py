#!/usr/bin/env python3
"""BodyWorld viewer server: the 2D sagittal page and the 3D humanoid page.

Physics is not here. This only serves data and pages:
  /                   BodyWorld.html        the 9-DoF sagittal trace
  /3d                 BodyWorld3D.html      the 21-hinge wireframe over the §2 schema
  /api/humanoids      the lifecycle document (agents + their frames)
  /api/trace          the 2D trace
The 3D page needs two files: the trace (30 floats per frame) and rig_humanoid21.json,
the body tree the trace does not carry.

stdlib only: flask is not installed on this box, and a dev viewer does not need it.
"""
import json
import os
import subprocess
import sys
from http.server import BaseHTTPRequestHandler, HTTPServer

HERE = os.path.dirname(os.path.abspath(__file__))
IGEEK = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
TRACE_2D = os.path.join(HERE, "bodyworld_trace.json")
TRACE_BIN = os.path.join(IGEEK, "_Seams", "build", "BodyWorldTrace")
HUMANOIDS = os.environ.get(
    "BW_TRACE",
    os.path.join(HERE, "agents_fixture.json"))
# .igkb body-trace replay (BodyWorldInspector render path). Traces live in the
# sibling Traces/ dir; the wasm + glue build into IgeekWebGL/ via
# build_body_webgl.sh. This path is replay-only: it renders poses that were
# recorded elsewhere. The energy model (verifier + CEM) is NOT here.
BODY_TRACES = os.path.abspath(os.environ.get(
    "BODY_TRACES_DIR",
    os.path.join(HERE, "..", "Traces")))
IGEEK_WEBGL = os.path.join(HERE, "IgeekWebGL")
WIDGET_ALLOW = ("igeek_body_webgl.js", "igeek_body_webgl.wasm")
PAGES = {
    "/": ("BodyWorld.html", "text/html; charset=utf-8"),
    "/3d": ("BodyWorld3D.html", "text/html; charset=utf-8"),
    "/inspector": ("BodyWorldInspector.html", "text/html; charset=utf-8"),
    "/BodyWorld3D.js": ("BodyWorld3D.js", "text/javascript; charset=utf-8"),
    "/rig_humanoid21.json": ("rig_humanoid21.json", "application/json"),
    "/agents_fixture.json": ("agents_fixture.json", "application/json"),
    "/agents_slots.json": ("agents_slots.json", "application/json"),
}


class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        sys.stderr.write("%s %s\n" % (self.address_string(), fmt % args))

    def _send(self, body, ctype, code=200, extra=None):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(body)

    @staticmethod
    def _load_json(path):
        if not os.path.isfile(path):
            return None
        try:
            with open(path) as handle:
                return json.load(handle)
        except Exception:
            return None

    def _body_traces(self):
        # The trace dir is the source of truth. Merge index.json (covers every
        # trace) with the per-trace sidecar <name>.igkb.json (richer verifier
        # fields on the waypoint runs), then sort puzzle/attempt/name.
        meta = {}
        idx = self._load_json(os.path.join(BODY_TRACES, "index.json"))
        if idx:
            for t in idx.get("traces", []):
                if isinstance(t, dict) and t.get("name"):
                    meta[t["name"]] = t
        out = []
        if os.path.isdir(BODY_TRACES):
            for fn in sorted(os.listdir(BODY_TRACES)):
                if not fn.endswith(".igkb"):
                    continue
                name = fn[:-5]
                p = os.path.join(BODY_TRACES, fn)
                item = dict(meta.get(name, {}))
                sc = self._load_json(p + ".json")
                if sc:
                    item.update(sc)
                item["name"] = name
                item["bytes"] = os.path.getsize(p)
                item["mtime"] = int(os.path.getmtime(p))
                out.append(item)
        order = {"zero": 0, "early": 1, "mid": 2, "best": 3}
        out.sort(key=lambda t: (t.get("puzzle", "~"),
                                order.get(t.get("attempt"), 9),
                                t.get("name", "")))
        return out

    def do_GET(self):
        path = self.path.split("?")[0]
        if path in PAGES:
            name, ctype = PAGES[path]
            full = os.path.join(HERE, name)
            if not os.path.exists(full):
                return self._send(("missing " + name).encode(), "text/plain", 404)
            with open(full, "rb") as handle:
                return self._send(handle.read(), ctype)
        # ---- .igkb body-trace replay (replay-only; no energy model here) ----
        if path == "/api/bodyWorldInspector/traces":
            return self._send(json.dumps({"traces": self._body_traces()}).encode(),
                              "application/json")
        if path.startswith("/api/bodyWorldInspector/trace/"):
            name = path[len("/api/bodyWorldInspector/trace/"):]
            if not name or "/" in name or ".." in name:
                return self._send(b'{"error":"not found"}', "application/json", 404)
            full = os.path.join(BODY_TRACES, name + ".igkb")
            if not os.path.isfile(full):
                return self._send(b'{"error":"not found"}', "application/json", 404)
            with open(full, "rb") as handle:
                return self._send(handle.read(), "application/octet-stream")
        if path.startswith("/static/"):
            fname = os.path.basename(path[len("/static/"):])
            if fname not in WIDGET_ALLOW:
                return self._send(b'{"error":"not found"}', "application/json", 404)
            full = os.path.join(IGEEK_WEBGL, fname)
            if not os.path.isfile(full):
                return self._send(b'{"error":"widget not built"}', "text/plain", 404)
            ctype = "application/wasm" if fname.endswith(".wasm") else "text/javascript"
            with open(full, "rb") as handle:
                return self._send(handle.read(), ctype)
        # /data/<path>.json -- the deck patrol and any other trace directory. The
        # 3D page addresses every input (?trace= &rig= &slots= &deck=), so a deck run
        # needs its files reachable; this route is JSON-only and confined to HERE.
        if path.startswith("/data/"):
            rel = path[len("/data/"):]
            full = os.path.abspath(os.path.join(HERE, rel))
            if (".." in rel or not rel.endswith(".json") or "\\" in rel or
                    not full.startswith(HERE + os.sep) or not os.path.isfile(full)):
                return self._send(b'{"error":"not found"}', "application/json", 404)
            with open(full, "rb") as handle:
                # the C++ WASM widget is served from :3018 and reads these traces, so
                # /data/* is a deliberate cross-origin read. JSON only, confined to HERE.
                return self._send(handle.read(), "application/json",
                                  extra={"Access-Control-Allow-Origin": "*"})
        # /shots/<name>.png -- stills captured from the 3D page, so a viewer on
        # another machine can look at a frame without driving a browser. PNG only,
        # confined to HERE/shots, same confinement rule as /data/.
        if path.startswith("/shots/"):
            rel = path[len("/shots/"):]
            base = os.path.join(HERE, "shots")
            full = os.path.abspath(os.path.join(base, rel))
            if (not rel.endswith(".png") or ".." in rel or "\\" in rel or
                    not full.startswith(base + os.sep) or not os.path.isfile(full)):
                return self._send(b'{"error":"not found"}', "application/json", 404)
            with open(full, "rb") as handle:
                return self._send(handle.read(), "image/png")
        if path == "/api/humanoids":
            if not os.path.exists(HUMANOIDS):
                return self._send(b'{"error":"no humanoid trace"}', "application/json", 404)
            with open(HUMANOIDS, "rb") as handle:
                return self._send(handle.read(), "application/json")
        if path == "/api/trace":
            if not os.path.exists(TRACE_2D):
                return self._send(b'{"error":"no trace yet"}', "application/json", 404)
            with open(TRACE_2D, "rb") as handle:
                return self._send(handle.read(), "application/json")
        if path == "/api/rerun":
            if not os.path.exists(TRACE_BIN):
                return self._send(b'{"error":"BodyWorldTrace not built"}', "application/json", 500)
            done = subprocess.run([TRACE_BIN, "800", TRACE_2D],
                                  capture_output=True, text=True, timeout=600)
            body = json.dumps({"returncode": done.returncode,
                               "stdout": done.stdout.strip(),
                               "stderr": done.stderr.strip()[-400:]}).encode()
            return self._send(body, "application/json")
        return self._send(b'{"error":"not found"}', "application/json", 404)


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 3011
    print("BodyWorld serving on 0.0.0.0:%d  (humanoids: %s)" % (port, HUMANOIDS))
    HTTPServer(("0.0.0.0", port), Handler).serve_forever()
