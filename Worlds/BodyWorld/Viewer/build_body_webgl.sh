#!/usr/bin/env bash
# Build the pure-C++ WebGL2 body-trace (.igkb) widget (IgeekHumanoidWebGL.cpp)
# into BodyWorld's own Viewer, so the render path is self-contained under
# Worlds/BodyWorld/. Depends only on <GLES3/gl3.h>/<emscripten/html5.h> +
# iGeek/IgeekBodyTrace.hpp. No Three.js, no third-party graphics.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"        # Viewer/
IGEEK="$(cd "$HERE/../../.." && pwd)"                        # iGeek root
OUT="$HERE/IgeekWebGL"
mkdir -p "$OUT"

source "${EMSDK_ENV:-$HOME/3P/emsdk/emsdk_env.sh}" >/dev/null 2>&1

em++ -std=c++23 -O3 \
  -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2 \
  -sMODULARIZE=1 -sEXPORT_ES6=1 -sENVIRONMENT=web \
  -sALLOW_MEMORY_GROWTH=1 \
  -sEXPORTED_FUNCTIONS='["_malloc","_free","_igb_init_gl","_igb_load","_igb_set_camera","_igb_resize","_igb_render_frame","_igb_get_camera"]' \
  -sEXPORTED_RUNTIME_METHODS='["HEAPU8"]' \
  -I"$IGEEK" \
  "$IGEEK/WebGL/IgeekHumanoidWebGL.cpp" \
  -o "$OUT/igeek_body_webgl.js"

ls -la "$OUT/igeek_body_webgl.js" "$OUT/igeek_body_webgl.wasm"
