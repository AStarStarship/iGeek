#!/usr/bin/env bash
# _Seams/falsify.sh — automated falsification probes for the iGeek gym seams.
#
# Automates design §12.1: for each gym seam, mutate ONE live assertion, rebuild
# the iGeek rollup, assert it exits non-zero (the check is really live in the
# full suite), restore, rebuild, and assert exit 0 again.
#
# Usage:  _Seams/falsify.sh [build-dir]
#   build-dir  a cmake tree built from _Seams (default: _Seams/build).
set -u
cd "$(dirname "$0")/.." || exit 2
BUILD=${1:-_Seams/build}
[ -f "$BUILD/CMakeCache.txt" ] || { echo "no cmake tree at $BUILD (run cmake -S _Seams -B $BUILD first)"; exit 2; }
TMP=$(mktemp -d "${TMPDIR:-/tmp}/igfalsify.XXXXXX")
CUR=""; RESTORE=""
trap 'if [ -n "$RESTORE" ] && [ -f "$TMP/$CUR.bak" ]; then cp "$TMP/$CUR.bak" "$RESTORE"; fi; rm -rf "$TMP"' EXIT

# id | test file | exact old | exact new | expected-fail marker
PROBES=(
"CardsWorld_PPO@@_Seams/CardsWorld/05.PPO.hxx@@PpoGaeOneStep(2.0f, 5.0f, 7.0f, 11.0f, true, false, 0.9f, &adv, &tgt);@@PpoGaeOneStep(2.0f, 5.0f, 7.0f, 11.0f, false, false, 0.9f, &adv, &tgt);@@cards_world_ppo_test_failure"
"PacWorld_train@@_Seams/PacWorld/01.Core.hxx@@const BOL learned = (after > before) && (before < 5.0f);@@const BOL learned = false;@@VERIFY_TRAIN_FAILED"
"DroneWorld2D_train@@_Seams/DroneWorld2D/02.Release.hxx@@const ISC HORIZON = 256, EPOCHS = 4, TRAIN_STEPS = 1500;@@const ISC HORIZON = 256, EPOCHS = 4, TRAIN_STEPS = 0;@@training improves mean reward"
)

PASS=0; FAIL=0
for entry in "${PROBES[@]}"; do
  id=${entry%%@@*}; rest=${entry#*@@}
  file=${rest%%@@*}; rest=${rest#*@@}
  old=${rest%%@@*}; rest=${rest#*@@}
  new=${rest%%@@*}; marker=${rest#*@@}
  CUR=$id; RESTORE=$file
  cp "$file" "$TMP/$id.bak"
  if ! python3 - "$file" "$old" "$new" <<'PY'
import sys
p, old, new = sys.argv[1], sys.argv[2], sys.argv[3]
s = open(p, encoding="utf-8").read()
n = s.count(old)
if n != 1:
    sys.exit(f"marker appears {n} times (need 1): {old!r}")
open(p, "w", encoding="utf-8").write(s.replace(old, new, 1))
PY
  then
    cp "$TMP/$id.bak" "$file"; echo "FAIL  $id: marker not unique/found"; FAIL=$((FAIL+1)); continue
  fi
  cmake --build "$BUILD" --target iGeek -j8 > "$TMP/${id}.mbuild" 2>&1 || true
  "$BUILD/iGeek" > "$TMP/${id}.mrun" 2>&1; mrc=$?
  caught=$(grep -c "$marker" "$TMP/${id}.mrun" 2>/dev/null || echo 0)
  cp "$TMP/$id.bak" "$file"
  cmake --build "$BUILD" --target iGeek -j8 > "$TMP/${id}.rbuild" 2>&1 || true
  "$BUILD/iGeek" > "$TMP/${id}.rrun" 2>&1; rrc=$?
  rpass=$(grep -c '^PASS ' "$TMP/${id}.rrun" 2>/dev/null || echo 0)
  if [ "$mrc" -ne 0 ] && [ "$rrc" -eq 0 ] && [ "$caught" -ge 1 ]; then
    echo "PASS  $id: mutant exit=$mrc (marker '$marker') -> restored exit=0, $rpass PASS"; PASS=$((PASS+1))
  else
    echo "FAIL  $id: mutant exit=$mrc markerhits=$caught / restored exit=$rrc"; FAIL=$((FAIL+1))
  fi
done
echo "---- $PASS probed green, $FAIL failed ----"
[ "$FAIL" -eq 0 ]
