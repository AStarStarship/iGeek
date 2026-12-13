#!/usr/bin/env bash
# Builds the BodyWorld standalone checks. Run from anywhere.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
IGEEK="$(cd "$HERE/../.." && pwd)"      # iGeek
ASTAR="$(cd "$IGEEK/.." && pwd)"           # AStarStarship
g++ -O3 -DNDEBUG -std=gnu++23 \
  -I"$ASTAR" -I"$IGEEK" -I"$IGEEK/_Seams" \
  -I"$ASTAR/ASCIICrabs" -I"$ASTAR/ASCIICrabs/_Seams" \
  -I"$ASTAR/CrabsTK" -I"$ASTAR/CrabsTK/Exo" \
  "$HERE/BodyWorldChecks.cpp" -o "$IGEEK/_Seams/build/BodyWorldChecks" \
  -lm -pthread
echo "built $IGEEK/_Seams/build/BodyWorldChecks"
