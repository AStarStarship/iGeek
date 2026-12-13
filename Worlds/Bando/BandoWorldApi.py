"""BandoWorld — iGeek viewer, shared fixed-step plant and HITL episodes.

Mounted by Website/App.py (port 3006, behind site auth). The authoritative
BandoWorldSim / quad_physics / BandoSceneGen files remain read-only. This module
only transports their state and persists validated human demonstrations.

Routes:
  GET  /bandoWorld                       cockpit page
  GET  /bandoWorld/static/<filename>     allowlisted local CSS/ES modules
  GET  /api/bandoWorld/scene             scene + state + analytic colliders
  POST /api/bandoWorld/reset             {seed, models?, archetype?}
  POST /api/bandoWorld/step              {throttle,roll,pitch,yaw,mode,
                                          steps?=1..8,record?=bool}
  GET  /api/bandoWorld/hitl/schema       igeek.bando.hitl.v1 JSONL contract
  GET  /api/bandoWorld/hitl/stats        saved episode/frame counts + recent
  POST /api/bandoWorld/hitl/save         {manifest,frames} -> atomic JSONL

Every simulation step is still exactly BandoWorldSim.DT (10 ms). Batching only
reduces HTTP overhead. record=true returns every intermediate state so the HITL
recorder never duplicates or drops ticks. One shared sim is lock-protected.
"""
import json
import math
import os
import re
import sys
import tempfile
import threading
import time
from datetime import datetime

from flask import jsonify, render_template, request, send_from_directory

_HERE = os.path.dirname(os.path.abspath(__file__))

_MODULE_FILES = {
    "BandoWorld.css", "BandoMath.js", "BandoTextures.js", "BandoAssets.js",
    "BandoRenderer.js", "BandoCamera.js", "BandoHitl.js", "BandoHud.js",
    "BandoWorld.js",
}
_ID_RE = re.compile(r"^[A-Za-z0-9_-]{1,96}$")
_OUTCOMES = {"completed", "crashed", "aborted"}
_CONTROL_MODES = {"human", "autopilot", "intervention"}
_SESSION_MODES = {"manual", "autopilot", "assist"}
_FLIGHT_MODES = {"Acro", "Angle", "AltHold"}
_MAX_FRAMES = 36000
_MAX_BODY_BYTES = 64 * 1024 * 1024

HITL_SCHEMA = {
    "schema": "igeek.bando.hitl.v1",
    "format": "jsonl",
    "description": "Line 1 is a manifest; every following line is one synchronized 10 ms frame.",
    "action_layout": ["thr", "yaw", "roll", "pitch"],
    "state_layout": {
        "pos": "xyz_m", "quat": "wxyz_body_to_world", "vel": "xyz_mps",
        "ang_vel": "body_xyz_radps", "rotors": "four_radps",
    },
    "manifest_required": [
        "record_type", "schema", "episode_id", "created_at", "scene_id", "seed",
        "archetype", "dt_s", "action_layout", "state_layout", "initial_mode",
        "frame_count", "intervention_count", "outcome",
    ],
    "frame_required": [
        "record_type", "episode_id", "tick", "timestamp", "sim_time", "dt_s",
        "scene_id", "seed", "pos", "quat", "vel", "ang_vel", "rotors",
        "control_mode", "session_mode", "flight_mode", "human_action",
        "autopilot_action", "applied_action", "intervention", "clearance_m",
        "gate_next", "gate_total", "gates_passed", "crashed", "episode_outcome",
    ],
    "control_mode_enum": sorted(_CONTROL_MODES),
    "session_mode_enum": sorted(_SESSION_MODES),
    "flight_mode_enum": sorted(_FLIGHT_MODES),
    "outcome_enum": sorted(_OUTCOMES),
    "numeric_units": {
        "timestamp": "Unix seconds", "sim_time": "seconds", "dt_s": "seconds",
        "clearance_m": "metres or null", "step_ms": "server batch milliseconds or null",
    },
}


def _models_arg(value):
    """'A,B' or ['A','B'] -> ['A','B']; absent/empty -> None."""
    if value is None:
        return None
    items = value if isinstance(value, (list, tuple)) else str(value).split(",")
    out = [str(x).strip() for x in items if str(x).strip()]
    return out or None


def _arch_arg(value):
    if not value:
        return None
    s = str(value).strip().lower()
    if s in ("chimney", "bando_chimney"):
        return "bando_chimney"
    if s in ("mixed", "bando_mixed"):
        return "bando_mixed"
    return s


def _json_safe(value):
    """Convert numpy scalars/arrays without importing numpy into the web layer."""
    if isinstance(value, dict):
        return {str(k): _json_safe(v) for k, v in value.items()}
    if isinstance(value, (list, tuple)):
        return [_json_safe(v) for v in value]
    if hasattr(value, "tolist"):
        return _json_safe(value.tolist())
    if hasattr(value, "item"):
        return _json_safe(value.item())
    return value


def _finite_array(value, length, name):
    if not isinstance(value, (list, tuple)) or len(value) != length:
        raise ValueError("%s must contain %d numbers" % (name, length))
    out = []
    for item in value:
        if isinstance(item, bool):
            raise ValueError("%s must contain finite numbers" % name)
        try:
            number = float(item)
        except (TypeError, ValueError):
            raise ValueError("%s must contain finite numbers" % name)
        if not math.isfinite(number):
            raise ValueError("%s must contain finite numbers" % name)
        out.append(number)
    return out


def _validate_episode(manifest, frames):
    if not isinstance(manifest, dict) or not isinstance(frames, list):
        raise ValueError("expected {manifest: object, frames: array}")
    if manifest.get("schema") != HITL_SCHEMA["schema"]:
        raise ValueError("manifest.schema must be igeek.bando.hitl.v1")
    if manifest.get("record_type") != "manifest":
        raise ValueError("manifest.record_type must be manifest")
    episode_id = manifest.get("episode_id")
    if not isinstance(episode_id, str) or not _ID_RE.fullmatch(episode_id):
        raise ValueError("episode_id must match [A-Za-z0-9_-]{1,96}")
    if not isinstance(manifest.get("scene_id"), str) or not manifest["scene_id"]:
        raise ValueError("manifest.scene_id is required")
    if not isinstance(manifest.get("seed"), int) or isinstance(manifest.get("seed"), bool):
        raise ValueError("manifest.seed must be an integer")
    if abs(float(manifest.get("dt_s", 0)) - 0.01) > 1e-9:
        raise ValueError("manifest.dt_s must be 0.01")
    if manifest.get("action_layout") != HITL_SCHEMA["action_layout"]:
        raise ValueError("unsupported action_layout")
    if manifest.get("initial_mode") not in _SESSION_MODES:
        raise ValueError("invalid initial_mode")
    if manifest.get("outcome") not in _OUTCOMES:
        raise ValueError("outcome must be completed, crashed or aborted")
    if not frames or len(frames) > _MAX_FRAMES:
        raise ValueError("frames must contain 1..%d records" % _MAX_FRAMES)
    created = manifest.get("created_at")
    try:
        datetime.fromisoformat(str(created).replace("Z", "+00:00"))
    except ValueError:
        raise ValueError("created_at must be an ISO-8601 timestamp")
    previous_time = -1.0
    interventions = 0
    was_intervention = False
    for index, frame in enumerate(frames):
        if not isinstance(frame, dict) or frame.get("record_type") != "frame":
            raise ValueError("frame %d record_type must be frame" % index)
        if frame.get("episode_id") != episode_id or frame.get("tick") != index:
            raise ValueError("frame %d has a non-contiguous tick/episode_id" % index)
        if frame.get("scene_id") != manifest["scene_id"] or frame.get("seed") != manifest["seed"]:
            raise ValueError("frame %d scene identity differs from manifest" % index)
        for name, length in (("pos", 3), ("quat", 4), ("vel", 3),
                             ("ang_vel", 3), ("rotors", 4)):
            _finite_array(frame.get(name), length, "frame %d %s" % (index, name))
        for name in ("human_action", "autopilot_action", "applied_action"):
            action = _finite_array(frame.get(name), 4, "frame %d %s" % (index, name))
            if not 0.0 <= action[0] <= 1.0 or any(abs(v) > 1.0 for v in action[1:]):
                raise ValueError("frame %d %s is outside stick limits" % (index, name))
        if frame.get("control_mode") not in _CONTROL_MODES:
            raise ValueError("frame %d has invalid control_mode" % index)
        if frame.get("session_mode") not in _SESSION_MODES:
            raise ValueError("frame %d has invalid session_mode" % index)
        if frame.get("flight_mode") not in _FLIGHT_MODES:
            raise ValueError("frame %d has invalid flight_mode" % index)
        if not isinstance(frame.get("intervention"), bool) or not isinstance(frame.get("crashed"), bool):
            raise ValueError("frame %d intervention/crashed must be boolean" % index)
        sim_time = float(frame.get("sim_time", -1))
        timestamp = float(frame.get("timestamp", 0))
        if not math.isfinite(sim_time) or sim_time < previous_time or not math.isfinite(timestamp):
            raise ValueError("frame %d timestamps must be finite and monotonic" % index)
        previous_time = sim_time
        if abs(float(frame.get("dt_s", 0)) - 0.01) > 1e-9:
            raise ValueError("frame %d dt_s must be 0.01" % index)
        clearance = frame.get("clearance_m")
        if clearance is not None and not math.isfinite(float(clearance)):
            raise ValueError("frame %d clearance_m must be finite or null" % index)
        intervention = frame["intervention"]
        if intervention and not was_intervention:
            interventions += 1
        was_intervention = intervention
    manifest = dict(manifest)
    manifest["frame_count"] = len(frames)
    manifest["duration_s"] = round(len(frames) * 0.01, 3)
    manifest["intervention_count"] = interventions
    manifest["gates_passed"] = int(frames[-1].get("gates_passed", 0))
    clearances = [float(f["clearance_m"]) for f in frames if f.get("clearance_m") is not None]
    manifest["min_clearance_m"] = min(clearances) if clearances else None
    return manifest, episode_id


def register_bando_routes(app, auth, sim_dir):
    """Mount BandoWorld. auth is require_login or None in isolated tests."""
    sim_dir = os.path.abspath(sim_dir)
    if sim_dir not in sys.path:
        sys.path.insert(0, sim_dir)
    import DroneWorldSim as bws  # noqa: E402  (Worlds/Bando/DroneWorldSim.py)

    lock = threading.Lock()
    holder = {"sim": None}
    hitl_dir = os.path.abspath(os.environ.get(
        "BANDO_HITL_DIR", os.path.join(_HERE, "Demos", "Hitl")))
    module_dir = os.path.join(_HERE, "Web", "Static")

    def route(rule, **kw):
        def deco(fn):
            if auth is not None:
                fn = auth(fn)
            return app.route(rule, **kw)(fn)
        return deco

    def sim_or_new():
        sim = holder["sim"]
        if sim is None:
            sim = bws.DroneWorldSim()
            holder["sim"] = sim
        return sim

    def state_public(state, sim):
        out = dict(state)
        out["ang_vel"] = list(state.get("omega", [0.0, 0.0, 0.0]))
        out["frame"] = int(state.get("steps", 0))
        out["crash_reason"] = state.get("crash")
        out["scene_id"] = "%s:%d" % (sim.map_id, sim.scene_version)
        return out

    def scene_public(sim):
        scene = sim.scene_public()
        scene["colliders"] = _json_safe(sim.scene.get("colliders", []))
        scene["ground_reference"] = _json_safe(sim.scene.get("ground_reference", []))
        for key in ("gates", "track", "track_bank", "sensor"):
            if key in sim.scene:
                scene[key] = _json_safe(sim.scene[key])
        gates = scene.get("gates") or (scene.get("track") or {}).get("gates") or \
            (scene.get("track_bank") or {}).get("gates")
        scene["course_visual_only"] = not bool(gates)
        scene["state"] = state_public(sim.state(), sim)
        return scene

    def scene_matches(sim, seed, models, arch):
        if sim.scene is None or int(seed) != int(sim.seed):
            return False
        if arch is not None and arch != sim.archetype:
            return False
        if models is not None and sorted(models) != sorted(sim.model_ids):
            return False
        return True

    def ensure_scene(seed, models, arch):
        sim = sim_or_new()
        if not scene_matches(sim, seed, models, arch):
            sim.reset(int(seed), model_ids=models, archetype=arch)
        return sim

    def seed_arg(value):
        try:
            return int(value)
        except (TypeError, ValueError):
            raise ValueError("seed must be an integer")

    @route("/bandoWorld")
    def bando_world_page():
        return send_from_directory(os.path.join(_HERE, "Web"), "BandoWorld.html", max_age=0)

    @route("/bandoWorld/static/<path:filename>")
    def bando_world_module(filename):
        if filename not in _MODULE_FILES:
            return jsonify({"error": "unknown BandoWorld module"}), 404
        return send_from_directory(module_dir, filename, max_age=0)

    @route("/api/bandoWorld/scene")
    def api_bando_scene():
        try:
            seed = seed_arg(request.args.get("seed", 91001))
        except ValueError as e:
            return jsonify({"error": str(e)}), 400
        models = _models_arg(request.args.get("models"))
        arch = _arch_arg(request.args.get("archetype"))
        with lock:
            try:
                sim = ensure_scene(seed, models, arch)
                scene = scene_public(sim)
            except ValueError as e:
                return jsonify({"error": str(e)}), 400
            except Exception as e:
                return jsonify({"error": "scene build failed: %s" % e}), 400
        return jsonify(scene)

    @route("/api/bandoWorld/reset", methods=["POST"])
    def api_bando_reset():
        data = request.get_json(force=True, silent=True) or {}
        if not isinstance(data, dict):
            data = {}
        try:
            seed = seed_arg(data.get("seed", 91001))
        except ValueError as e:
            return jsonify({"error": str(e)}), 400
        models = _models_arg(data.get("models"))
        arch = _arch_arg(data.get("archetype"))
        with lock:
            try:
                sim = sim_or_new()
                sim.reset(int(seed), model_ids=models, archetype=arch)
                scene = scene_public(sim)
            except ValueError as e:
                return jsonify({"error": str(e)}), 400
            except Exception as e:
                return jsonify({"error": "scene build failed: %s" % e}), 400
        return jsonify(scene)

    @route("/api/bandoWorld/step", methods=["POST"])
    def api_bando_step():
        data = request.get_json(force=True, silent=True) or {}
        if not isinstance(data, dict):
            return jsonify({"error": "expected a JSON object"}), 400
        try:
            raw_steps = data.get("steps", 1)
            steps = int(raw_steps)
            if isinstance(raw_steps, bool) or float(raw_steps) != steps or not 1 <= steps <= 8:
                raise ValueError
        except (TypeError, ValueError, OverflowError):
            return jsonify({"error": "steps must be an integer in 1..8"}), 400
        record = data.get("record", False)
        if not isinstance(record, bool):
            return jsonify({"error": "record must be boolean"}), 400
        sticks = {k: data[k] for k in ("throttle", "roll", "pitch", "yaw", "mode") if k in data}
        for k in ("throttle", "roll", "pitch", "yaw"):
            if k in sticks and sticks[k] is not None:
                try:
                    sticks[k] = float(sticks[k])
                except (TypeError, ValueError):
                    return jsonify({"error": "%s must be a number" % k}), 400
        with lock:
            sim = sim_or_new()
            if sim.scene is None:
                try:
                    sim.reset(91001)
                except Exception as e:
                    return jsonify({"error": "scene build failed: %s" % e}), 500
            t0 = time.perf_counter()
            history = []
            try:
                for _ in range(steps):
                    st = sim.step(sticks)  # no dt argument: authoritative fixed DT
                    if record:
                        history.append(state_public(st, sim))
                    if st.get("crashed"):
                        break
            except ValueError as e:
                return jsonify({"error": str(e)}), 400
            except Exception as e:
                return jsonify({"error": "step failed: %s" % e}), 500
            step_ms = (time.perf_counter() - t0) * 1000.0
            st = state_public(st, sim)
        st["step_ms"] = round(step_ms, 3)
        st["steps_executed"] = len(history) if record else (1 if st["crashed"] else steps)
        if record:
            st["history"] = history
        return jsonify(st)

    @route("/api/bandoWorld/hitl/schema")
    def api_bando_hitl_schema():
        return jsonify(HITL_SCHEMA)

    @route("/api/bandoWorld/hitl/save", methods=["POST"])
    def api_bando_hitl_save():
        if request.content_length and request.content_length > _MAX_BODY_BYTES:
            return jsonify({"error": "episode exceeds 64 MiB limit"}), 413
        data = request.get_json(force=True, silent=True)
        try:
            manifest, episode_id = _validate_episode(
                (data or {}).get("manifest"), (data or {}).get("frames"))
        except (TypeError, ValueError) as e:
            return jsonify({"error": str(e)}), 400
        os.makedirs(hitl_dir, exist_ok=True)
        filename = episode_id + ".jsonl"
        destination = os.path.join(hitl_dir, filename)
        if os.path.exists(destination):
            return jsonify({"error": "episode already exists", "file": filename}), 409
        temp_path = None
        try:
            with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=hitl_dir,
                                             prefix=".hitl_", suffix=".tmp", delete=False) as temp:
                temp_path = temp.name
                temp.write(json.dumps(manifest, separators=(",", ":"), allow_nan=False) + "\n")
                for frame in data["frames"]:
                    temp.write(json.dumps(frame, separators=(",", ":"), allow_nan=False) + "\n")
                temp.flush()
                os.fsync(temp.fileno())
            os.replace(temp_path, destination)
            temp_path = None
        finally:
            if temp_path and os.path.exists(temp_path):
                os.unlink(temp_path)
        return jsonify({"ok": True, "file": filename, "path": destination,
                        "frames": len(data["frames"]), "bytes": os.path.getsize(destination),
                        "schema": manifest["schema"], "outcome": manifest["outcome"]})

    @route("/api/bandoWorld/hitl/stats")
    def api_bando_hitl_stats():
        episodes = []
        if os.path.isdir(hitl_dir):
            for filename in os.listdir(hitl_dir):
                if not filename.endswith(".jsonl"):
                    continue
                path = os.path.join(hitl_dir, filename)
                try:
                    with open(path, encoding="utf-8") as stream:
                        manifest = json.loads(stream.readline())
                    if manifest.get("schema") != HITL_SCHEMA["schema"]:
                        continue
                    stat = os.stat(path)
                    episodes.append({
                        "episode_id": manifest.get("episode_id"), "file": filename,
                        "frames": int(manifest.get("frame_count", 0)),
                        "interventions": int(manifest.get("intervention_count", 0)),
                        "outcome": manifest.get("outcome"), "created_at": manifest.get("created_at"),
                        "bytes": stat.st_size, "mtime": stat.st_mtime,
                    })
                except (OSError, ValueError, TypeError, json.JSONDecodeError):
                    continue
        episodes.sort(key=lambda e: e["mtime"], reverse=True)
        return jsonify({"directory": hitl_dir, "episodes": len(episodes),
                        "frames": sum(e["frames"] for e in episodes),
                        "interventions": sum(e["interventions"] for e in episodes),
                        "recent": [{k: v for k, v in e.items() if k != "mtime"} for e in episodes[:5]]})
